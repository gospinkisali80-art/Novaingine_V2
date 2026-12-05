#include <jni.h>
#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <thread>
#include <atomic>
#include <unordered_map>
#include <vector>
#include <utility>
#include <cstdio>
#include <thread>

#include "../Camera/Camera.h"
#include "../Animation/GLBAnimation.h"
#include <array>
#include "../Scene/Scene.h"
#include "../Scene/SceneFactory.h"
#include "../Renderer/Renderer.h"
#include "../Physics/PhysicsWorld.h"
#include "../Geometry/Mesh.h"
#include "../Geometry/PrimitiveBuilder.h"
#include "../Geometry/MeshSculptor.h"
#include "../Geometry/MeshModeling.h"
#include "../Geometry/SculptMesh.h"
#include <memory>
#include "../VisualScripting/VisualScriptRuntime.h"
#include "../Core/Engine.h"
#include "../Core/NativeTypeRegistration.h"
#include "../Renderer/RendererSubsystem.h"
#include "../Scene/SceneCompatibilitySubsystem.h"
#define CGLTF_IMPLEMENTATION
#include "../ThirdParty/cgltf.h"

#define NOVA_LOG_TAG "NovaEngine"
#define NOVA_LOG(...) __android_log_print(ANDROID_LOG_INFO, NOVA_LOG_TAG, __VA_ARGS__)

namespace {

std::mutex engineMutex;

Renderer gRenderer;
nova::Scene gScene;
nova::Scene gRenderScene;
std::unordered_map<uint32_t, nova::Mesh> gCustomMeshes;
nova::Camera gCamera;
nova::core::SceneCompatibilityAdapter gSceneAdapter;
nova::core::Engine gCoreEngine;
bool gRendererSubsystemRegistered = false;
bool gSceneCompatibilityRegistered = false;

void synchronizeCoreScene() {
    if (gCoreEngine.running()) {
        gSceneAdapter.synchronize(gScene, gCustomMeshes, gCamera, gCoreEngine.world());
    }
}

nova::Transform* selectedTransformForEdit() {
    nova::SceneObject* legacyObject = gScene.selected();
    if (!legacyObject) return nullptr;
    if (gCoreEngine.running()) {
        const nova::core::Entity entity = gSceneAdapter.entityForLegacyId(legacyObject->id);
        if (auto* component = gCoreEngine.world().get<nova::core::TransformComponent>(entity)) {
            return &component->value;
        }
    }
    return &legacyObject->transform;
}

nova::Mat4 worldMatrixForObject(const nova::SceneObject& object) {
    if (gCoreEngine.running()) {
        const auto* worldTransform =
            gSceneAdapter.worldTransformForLegacyId(gCoreEngine.world(), object.id);
        if (worldTransform) return worldTransform->matrix;
    }
    return nova::core::makeLocalTransformMatrix(object.transform);
}

nova::Vec3 worldPositionForObject(const nova::SceneObject& object) {
    return nova::core::transformPoint(worldMatrixForObject(object), nova::Vec3());
}

nova::Vec3 worldScaleForObject(const nova::SceneObject& object) {
    return nova::core::transformAxisScale(worldMatrixForObject(object));
}

bool initializeCoreEngine() {
    try {
        nova::core::registerNovaEngineTypes(gCoreEngine.reflection());
        if (!gRendererSubsystemRegistered) {
            if (!gCoreEngine.registerSubsystem(
                    std::make_unique<nova::core::RendererSubsystem>(gRenderer))) {
                NOVA_LOG("Could not register Renderer subsystem");
                return false;
            }
            gRendererSubsystemRegistered = true;
        }
        if (!gSceneCompatibilityRegistered) {
            if (!gCoreEngine.registerSubsystem(
                    std::make_unique<nova::core::SceneCompatibilitySubsystem>(gScene, gCustomMeshes, gCamera, gSceneAdapter))) {
                NOVA_LOG("Could not register legacy Scene compatibility subsystem");
                return false;
            }
            gSceneCompatibilityRegistered = true;
        }
        return gCoreEngine.initialize(2);
    } catch (const std::exception& error) {
        NOVA_LOG("Core engine initialization exception: %s", error.what());
        return false;
    } catch (...) {
        NOVA_LOG("Core engine initialization failed with an unknown exception");
        return false;
    }
}
std::unordered_map<uint32_t, std::vector<float>> gSculptMasks;
std::unique_ptr<nova::SculptMesh> gSculptMesh;
uint32_t gSculptMeshId = 0;
bool gSculptMode = false;
bool gManualSculptWorkspaceActive = false;
bool gSculptWorkspacePreviousShowGrid = false;
bool gSculptWorkspacePreviousShowBounds = false;
bool gSculptWorkspacePreviousShowSky = true;
bool gSculptWorkspacePreviousShowShadows = true;
std::vector<std::pair<uint32_t, bool>> gSculptWorkspaceVisibility;
bool gSculptStrokeActive = false;
bool gHasPreviousSculptHit = false;
bool gDynamicTopologyEnabled = false;
float gDynamicTopologyDetail = 0.20f;
bool gFaceSetPaintMode = false;
uint32_t gActiveFaceSet = 1;
nova::Vec3 gPreviousSculptHit;
nova::Vec3 gPreviousSculptNormal;
nova::VisualScript gVisualScript;
nova::VisualScriptRuntime gVisualScriptRuntime;
bool gVisualScriptStarted = false;


struct SculptDabJob {
    nova::Vec3 center, normal, delta;
    nova::SculptMesh::Brush brush;
    bool begin=false;
    bool end=false;
};
std::mutex gSculptDataMutex;
std::mutex gSculptQueueMutex;
std::condition_variable gSculptQueueCv;
std::condition_variable gSculptQueueSpaceCv;
std::mutex gSculptDrainMutex;
std::condition_variable gSculptJobsDrainedCv;
std::deque<SculptDabJob> gSculptQueue;
constexpr size_t MAX_SCULPT_QUEUE_JOBS = 8192;
std::thread gSculptWorker;
std::atomic<bool> gSculptWorkerStarted{false};
std::atomic<bool> gSculptMeshDirty{false};
std::atomic<bool> gSculptMaskDirty{false};
std::atomic<uint32_t> gSculptJobsPending{0};

void completeSculptJobs(uint32_t count = 1) {
    if (count == 0) return;
    const uint32_t previous = gSculptJobsPending.fetch_sub(count, std::memory_order_acq_rel);
    if (previous == count) {
        std::lock_guard<std::mutex> lock(gSculptDrainMutex);
        gSculptJobsDrainedCv.notify_all();
    }
}

void waitForSculptJobs() {
    std::unique_lock<std::mutex> lock(gSculptDrainMutex);
    gSculptJobsDrainedCv.wait(lock, []() {
        return gSculptJobsPending.load(std::memory_order_acquire) == 0;
    });
}

std::vector<nova::glb::Asset> gGLBAssets;





// CPU GLB pose evaluation keeps the renderer independent of glTF-specific vertex formats.
// The original mesh, influences, inverse-bind matrices and morph deltas remain on the CPU;
// only the resulting position/normal stream is uploaded to the dynamic vertex buffer.
int glbNodeIndex(const cgltf_data* data, const cgltf_node* node) {
    if (!data || !node || !data->nodes || node < data->nodes ||
        node >= data->nodes + data->nodes_count) return -1;
    return static_cast<int>(node - data->nodes);
}

nova::Mat4 glbMat4(const cgltf_float* values) {
    nova::Mat4 result;
    if (values) for (int i=0;i<16;++i) result.m[i]=values[i];
    return result;
}

void glbDecomposeTRS(const nova::Mat4& m, nova::Vec3& t,
                     std::array<float,4>& q, nova::Vec3& s) {
    t=nova::Vec3(m.m[12],m.m[13],m.m[14]);
    nova::Vec3 x(m.m[0],m.m[1],m.m[2]);
    nova::Vec3 y(m.m[4],m.m[5],m.m[6]);
    nova::Vec3 z(m.m[8],m.m[9],m.m[10]);
    s=nova::Vec3(nova::length(x),nova::length(y),nova::length(z));
    if (s.x<1e-8f || s.y<1e-8f || s.z<1e-8f) {
        q={{0,0,0,1}};
        s=nova::Vec3(std::max(s.x,1e-8f),std::max(s.y,1e-8f),std::max(s.z,1e-8f));
        return;
    }
    if (nova::dot(x,nova::cross(y,z))<0.0f) { s.x=-s.x; x=x*-1.0f; }
    const float r00=x.x/s.x, r10=x.y/s.x, r20=x.z/s.x;
    const float r01=y.x/s.y, r11=y.y/s.y, r21=y.z/s.y;
    const float r02=z.x/s.z, r12=z.y/s.z, r22=z.z/s.z;
    const float trace=r00+r11+r22;
    if (trace>0.0f) {
        const float k=std::sqrt(trace+1.0f)*2.0f;
        q[3]=0.25f*k; q[0]=(r21-r12)/k; q[1]=(r02-r20)/k; q[2]=(r10-r01)/k;
    } else if (r00>r11 && r00>r22) {
        const float k=std::sqrt(std::max(0.0f,1.0f+r00-r11-r22))*2.0f;
        if(k<1e-8f){q={{0,0,0,1}};return;}
        q[3]=(r21-r12)/k; q[0]=0.25f*k; q[1]=(r01+r10)/k; q[2]=(r02+r20)/k;
    } else if (r11>r22) {
        const float k=std::sqrt(std::max(0.0f,1.0f+r11-r00-r22))*2.0f;
        if(k<1e-8f){q={{0,0,0,1}};return;}
        q[3]=(r02-r20)/k; q[0]=(r01+r10)/k; q[1]=0.25f*k; q[2]=(r12+r21)/k;
    } else {
        const float k=std::sqrt(std::max(0.0f,1.0f+r22-r00-r11))*2.0f;
        if(k<1e-8f){q={{0,0,0,1}};return;}
        q[3]=(r10-r01)/k; q[0]=(r02+r20)/k; q[1]=(r12+r21)/k; q[2]=0.25f*k;
    }
    nova::glb::normalizeQuaternion(q);
}

bool glbReadVec3Accessor(const cgltf_accessor* accessor, size_t vertexCount,
                         std::vector<nova::Vec3>& output) {
    output.assign(vertexCount,nova::Vec3());
    if (!accessor) return true;
    if (accessor->count<vertexCount) return false;
    std::vector<float> values(vertexCount*3);
    if (cgltf_accessor_unpack_floats(accessor,values.data(),values.size())!=values.size()) return false;
    for(size_t i=0;i<vertexCount;++i)
        output[i]=nova::Vec3(values[i*3],values[i*3+1],values[i*3+2]);
    return true;
}

void updateGLBAssets(float deltaTime, bool advanceTime) {
    for (nova::glb::Asset& asset : gGLBAssets) {
        if (asset.nodes.empty() || asset.meshes.empty()) continue;
        const nova::glb::AnimationClip* clip=nullptr;
        if (asset.activeClip>=0 && static_cast<size_t>(asset.activeClip)<asset.clips.size())
            clip=&asset.clips[static_cast<size_t>(asset.activeClip)];
        if (advanceTime && (!clip || !asset.playing || clip->duration<=1e-6f)) continue;
        if (advanceTime && asset.playing && clip && clip->duration>1e-6f) {
            asset.time=std::fmod(std::max(0.0f,asset.time+deltaTime),clip->duration);
        }
        std::vector<nova::glb::NodePose> pose=asset.nodes;
        if (clip) {
            for (const nova::glb::AnimationTrack& track : clip->tracks) {
                if (track.node>=pose.size()) continue;
                std::vector<float> v=nova::glb::sampleTrack(track,asset.time);
                if (v.empty()) continue;
                nova::glb::NodePose& node=pose[track.node];
                if (track.path==1 && v.size()>=3) node.translation=nova::Vec3(v[0],v[1],v[2]);
                else if (track.path==2 && v.size()>=4) {
                    node.rotation = track.interpolation==0
                        ? nova::glb::sampleQuaternionLinear(track,asset.time)
                        : std::array<float,4>{{v[0],v[1],v[2],v[3]}};
                    nova::glb::normalizeQuaternion(node.rotation);
                    node.matrixMode=false;
                } else if (track.path==3 && v.size()>=3) {
                    node.scale=nova::Vec3(v[0],v[1],v[2]);
                    node.matrixMode=false;
                } else if (track.path==4) {
                    node.morphWeights=v;
                }
                if (track.path==1) node.matrixMode=false;
            }
        }
        std::vector<nova::Mat4> world;
        nova::glb::computeWorldMatrices(pose,world);
        for (nova::glb::MeshBinding& binding : asset.meshes) {
            if (binding.objectId==0 || binding.node>=world.size()) continue;
            auto original=binding.baseMesh.getVertices();
            if (original.empty()) continue;
            const nova::Mat4& meshWorld=world[binding.node];
            std::vector<nova::Mat4> jointMatrices;
            std::vector<nova::Mat4> jointNormalMatrices;
            jointMatrices.reserve(binding.jointNodes.size());
            jointNormalMatrices.reserve(binding.jointNodes.size());
            for(size_t j=0;j<binding.jointNodes.size();++j) {
                const int jointNode=binding.jointNodes[j];
                if(jointNode<0 || static_cast<size_t>(jointNode)>=world.size() ||
                   j>=binding.inverseBindMatrices.size()) jointMatrices.emplace_back();
                else jointMatrices.push_back(nova::glb::multiply(
                    world[static_cast<size_t>(jointNode)],binding.inverseBindMatrices[j]));
                jointNormalMatrices.push_back(nova::glb::inverseTranspose(jointMatrices.back()));
            }
            const nova::Mat4 meshNormalMatrix=nova::glb::inverseTranspose(meshWorld);
            const std::vector<float>& morphWeights=pose[binding.node].morphWeights;
            for(size_t vi=0;vi<original.size();++vi) {
                nova::Vec3 p=original[vi].position;
                nova::Vec3 n=original[vi].normal;
                for(size_t mi=0;mi<binding.morphTargets.size() && mi<morphWeights.size();++mi) {
                    const float w=morphWeights[mi];
                    if(std::fabs(w)<1e-8f) continue;
                    const auto& target=binding.morphTargets[mi];
                    if(vi<target.positions.size()) p=p+target.positions[vi]*w;
                    if(vi<target.normals.size()) n=n+target.normals[vi]*w;
                }
                bool skinned=false;
                if(vi<binding.influences.size() && !jointMatrices.empty()) {
                    const nova::glb::VertexInfluence& influence=binding.influences[vi];
                    nova::Vec3 sp, sn;
                    float sum=0.0f;
                    for(size_t k=0;k<8;++k) {
                        const float w=influence.weights[k];
                        const uint32_t ji=influence.joints[k];
                        if(w<=1e-8f || ji>=jointMatrices.size()) continue;
                        sp=sp+nova::glb::transformPoint(jointMatrices[ji],p)*w;
                        sn=sn+nova::glb::transformVector(jointNormalMatrices[ji],n)*w;
                        sum+=w;
                    }
                    if(sum>1e-6f) {
                        p=sp/sum;
                        n=nova::normalize(sn/sum);
                        skinned=true;
                    }
                }
                if(!skinned) {
                    p=nova::glb::transformPoint(meshWorld,p);
                    n=nova::normalize(nova::glb::transformVector(meshNormalMatrix,n));
                } else {
                    n=nova::normalize(n);
                }
                original[vi].position=p;
                original[vi].normal=n;
            }
            nova::Mesh deformed;
            deformed.setData(std::move(original),binding.baseMesh.getIndices());
            if (!deformed.isValid()) continue;
            gCustomMeshes[binding.objectId]=std::move(deformed);
            gRenderer.updateMesh(binding.objectId,gCustomMeshes[binding.objectId]);
        }
    }
}

nova::glb::Asset buildGLBAsset(const cgltf_data* data, const std::string& path) {
    nova::glb::Asset asset;
    asset.name=path;
    asset.nodes.resize(data->nodes_count);
    for(cgltf_size i=0;i<data->nodes_count;++i) {
        const cgltf_node& src=data->nodes[i];
        nova::glb::NodePose& node=asset.nodes[i];
        node.name=src.name?src.name:("Node "+std::to_string(i));
        node.parent=glbNodeIndex(data,src.parent);
        float local[16]{};
        cgltf_node_transform_local(&src,local);
        node.localMatrix=glbMat4(local);
        node.matrixMode=src.has_matrix!=0;
        if(src.has_translation) node.translation=nova::Vec3(src.translation[0],src.translation[1],src.translation[2]);
        if(src.has_scale) node.scale=nova::Vec3(src.scale[0],src.scale[1],src.scale[2]);
        if(src.has_rotation) node.rotation={{src.rotation[0],src.rotation[1],src.rotation[2],src.rotation[3]}};
        if(src.has_matrix) glbDecomposeTRS(node.localMatrix,node.translation,node.rotation,node.scale);
        if(src.mesh && src.mesh->primitives_count) {
            size_t targetCount=static_cast<size_t>(src.mesh->primitives[0].targets_count);
            targetCount=std::min<size_t>(targetCount,32);
            node.morphWeights.assign(targetCount,0.0f);
            const cgltf_float* weights=src.weights_count?src.weights:src.mesh->weights;
            const cgltf_size weightCount=src.weights_count?src.weights_count:src.mesh->weights_count;
            if(weights) for(size_t w=0;w<targetCount && w<weightCount;++w)
                node.morphWeights[w]=std::clamp(static_cast<float>(weights[w]),-4.0f,4.0f);
        }
    }
    for(cgltf_size ai=0;ai<data->animations_count;++ai) {
        const cgltf_animation& source=data->animations[ai];
        nova::glb::AnimationClip clip;
        clip.name=source.name?source.name:("Animation "+std::to_string(ai+1));
        for(cgltf_size ci=0;ci<source.channels_count;++ci) {
            const cgltf_animation_channel& channel=source.channels[ci];
            if(!channel.sampler || !channel.sampler->input || !channel.sampler->output) continue;
            const int ni=glbNodeIndex(data,channel.target_node);
            if(ni<0) continue;
            int pathType=0;
            size_t components=0;
            switch(channel.target_path) {
                case cgltf_animation_path_type_translation: pathType=1; components=3; break;
                case cgltf_animation_path_type_rotation: pathType=2; components=4; break;
                case cgltf_animation_path_type_scale: pathType=3; components=3; break;
                case cgltf_animation_path_type_weights:
                    pathType=4;
                    if(channel.target_node->mesh && channel.target_node->mesh->primitives_count) {
                        const size_t targetCount=static_cast<size_t>(channel.target_node->mesh->primitives[0].targets_count);
                        if(targetCount<=32) components=targetCount;
                    }
                    break;
                default: break;
            }
            if(pathType==0 || components==0) continue;
            const cgltf_animation_sampler& sampler=*channel.sampler;
            nova::glb::AnimationTrack track;
            track.node=static_cast<size_t>(ni);
            track.path=pathType;
            track.interpolation=static_cast<int>(sampler.interpolation);
            track.components=components;
            track.times.resize(sampler.input->count);
            if(track.times.empty() ||
               cgltf_accessor_unpack_floats(sampler.input,track.times.data(),track.times.size())!=track.times.size()) continue;
            const size_t multiplier=track.interpolation==2?3:1;
            const size_t expected=track.times.size()*components*multiplier;
            const size_t available=cgltf_accessor_unpack_floats(sampler.output,nullptr,0);
            if(available<expected || expected>12000000) continue;
            track.values.resize(available);
            if(cgltf_accessor_unpack_floats(sampler.output,track.values.data(),track.values.size())!=track.values.size()) continue;
            bool valid=true;
            for(float t:track.times) if(!std::isfinite(t) || t<0.0f) valid=false;
            for(float v:track.values) if(!std::isfinite(v)) valid=false;
            if(!valid) continue;
            clip.duration=std::max(clip.duration,track.times.back());
            clip.tracks.push_back(std::move(track));
        }
        if(!clip.tracks.empty()) asset.clips.push_back(std::move(clip));
    }
    return asset;
}


void writeGLBAssets(std::ostream& file) {
    file << gGLBAssets.size() << "\n";
    for(const nova::glb::Asset& asset:gGLBAssets) {
        file << std::quoted(asset.name) << " " << asset.activeClip << " " << asset.time << " "
             << asset.playing << " " << asset.nodes.size() << " " << asset.clips.size()
             << " " << asset.meshes.size() << "\n";
        for(const auto& node:asset.nodes) {
            file << std::quoted(node.name) << " " << node.parent << " " << node.matrixMode << " "
                 << node.translation.x << " " << node.translation.y << " " << node.translation.z << " "
                 << node.scale.x << " " << node.scale.y << " " << node.scale.z << " "
                 << node.rotation[0] << " " << node.rotation[1] << " "
                 << node.rotation[2] << " " << node.rotation[3] << " ";
            for(float v:node.localMatrix.m) file << v << " ";
            file << node.morphWeights.size();
            for(float v:node.morphWeights) file << " " << v;
            file << "\n";
        }
        for(const auto& clip:asset.clips) {
            file << std::quoted(clip.name) << " " << clip.duration << " " << clip.tracks.size() << "\n";
            for(const auto& track:clip.tracks) {
                file << track.node << " " << track.path << " " << track.interpolation << " "
                     << track.components << " " << track.times.size() << " "
                     << track.values.size() << "\n";
                for(float v:track.times) file << v << " ";
                file << "\n";
                for(float v:track.values) file << v << " ";
                file << "\n";
            }
        }
        for(const auto& binding:asset.meshes) {
            const auto& vertices=binding.baseMesh.getVertices();
            const auto& indices=binding.baseMesh.getIndices();
            file << binding.objectId << " " << binding.node << " " << vertices.size() << " "
                 << indices.size() << " " << binding.jointNodes.size() << " "
                 << binding.influences.size() << " " << binding.morphTargets.size() << "\n";
            for(const auto& v:vertices)
                file << v.position.x << " " << v.position.y << " " << v.position.z << " "
                     << v.normal.x << " " << v.normal.y << " " << v.normal.z << " "
                     << v.u << " " << v.v << "\n";
            for(uint32_t index:indices) file << index << " ";
            file << "\n";
            for(size_t j=0;j<binding.jointNodes.size();++j) {
                file << binding.jointNodes[j] << " ";
                const nova::Mat4 matrix=j<binding.inverseBindMatrices.size()
                    ?binding.inverseBindMatrices[j]:nova::Mat4{};
                for(float v:matrix.m) file << v << " ";
                file << "\n";
            }
            for(const auto& influence:binding.influences) {
                for(uint32_t j:influence.joints) file << j << " ";
                for(float w:influence.weights) file << w << " ";
                file << "\n";
            }
            for(const auto& target:binding.morphTargets) {
                file << std::quoted(target.name) << " " << target.positions.size()
                     << " " << target.normals.size() << "\n";
                for(const auto& v:target.positions) file << v.x << " " << v.y << " " << v.z << " ";
                file << "\n";
                for(const auto& v:target.normals) file << v.x << " " << v.y << " " << v.z << " ";
                file << "\n";
            }
        }
    }
}

bool readGLBAssets(std::istream& file, std::vector<nova::glb::Asset>& assets, bool hasNodeNames) {
    size_t assetCount=0;
    if(!(file>>assetCount) || assetCount>100) return false;
    assets.clear();
    assets.reserve(assetCount);
    auto readFinite=[&](float& value)->bool {
        return static_cast<bool>(file>>value) && std::isfinite(value);
    };
    for(size_t ai=0;ai<assetCount;++ai) {
        nova::glb::Asset asset;
        size_t nodeCount=0,clipCount=0,meshCount=0;
        if(!(file>>std::quoted(asset.name)>>asset.activeClip>>asset.time>>asset.playing
             >>nodeCount>>clipCount>>meshCount) ||
           nodeCount>10000 || clipCount>100 || meshCount>2000 ||
           !std::isfinite(asset.time)) return false;
        if(nodeCount==0 && meshCount>0) return false;
        asset.nodes.resize(nodeCount);
        for(auto& node:asset.nodes) {
            if(hasNodeNames && !(file>>std::quoted(node.name))) return false;
            if(!(file>>node.parent>>node.matrixMode) ||
               node.parent<-1 || (node.parent>=0 && static_cast<size_t>(node.parent)>=nodeCount))
                return false;
            if(!readFinite(node.translation.x)||!readFinite(node.translation.y)||!readFinite(node.translation.z)||
               !readFinite(node.scale.x)||!readFinite(node.scale.y)||!readFinite(node.scale.z)) return false;
            for(float& v:node.rotation) if(!readFinite(v)) return false;
            for(float& v:node.localMatrix.m) if(!readFinite(v)) return false;
            size_t weights=0;
            if(!(file>>weights)||weights>32) return false;
            node.morphWeights.resize(weights);
            for(float& v:node.morphWeights) if(!readFinite(v)) return false;
            nova::glb::normalizeQuaternion(node.rotation);
        }
        asset.clips.reserve(clipCount);
        for(size_t ci=0;ci<clipCount;++ci) {
            nova::glb::AnimationClip clip;
            size_t trackCount=0;
            if(!(file>>std::quoted(clip.name)>>clip.duration>>trackCount) ||
               !std::isfinite(clip.duration)||clip.duration<0.0f||trackCount>8192) return false;
            clip.tracks.reserve(trackCount);
            for(size_t ti=0;ti<trackCount;++ti) {
                nova::glb::AnimationTrack track;
                size_t timeCount=0,valueCount=0;
                if(!(file>>track.node>>track.path>>track.interpolation>>track.components>>timeCount>>valueCount) ||
                   track.node>=nodeCount || track.path<1 || track.path>4 ||
                   track.interpolation<0 || track.interpolation>2 ||
                   track.components==0 || track.components>32 ||
                   timeCount==0 || timeCount>200000 || valueCount==0 || valueCount>12000000)
                    return false;
                const size_t expected=timeCount*track.components*(track.interpolation==2?3:1);
                if(valueCount<expected) return false;
                track.times.resize(timeCount);
                track.values.resize(valueCount);
                float previous=-1.0f;
                for(float& v:track.times) {
                    if(!readFinite(v)||v<0.0f||v<previous) return false;
                    previous=v;
                }
                for(float& v:track.values) if(!readFinite(v)) return false;
                clip.tracks.push_back(std::move(track));
            }
            asset.clips.push_back(std::move(clip));
        }
        if(asset.clips.empty()) asset.activeClip=0;
        else if(asset.activeClip<0 || static_cast<size_t>(asset.activeClip)>=asset.clips.size()) return false;
        asset.meshes.reserve(meshCount);
        for(size_t mi=0;mi<meshCount;++mi) {
            nova::glb::MeshBinding binding;
            size_t vertexCount=0,indexCount=0,jointCount=0,influenceCount=0,morphCount=0;
            if(!(file>>binding.objectId>>binding.node>>vertexCount>>indexCount
                 >>jointCount>>influenceCount>>morphCount) ||
               binding.objectId==0 || binding.node>=nodeCount ||
               vertexCount<3 || vertexCount>250000 || indexCount<3 ||
               indexCount>750000 || indexCount%3!=0 || jointCount>256 ||
               (influenceCount!=0 && influenceCount!=vertexCount) || morphCount>32)
                return false;
            std::vector<nova::Vertex> vertices;
            vertices.reserve(vertexCount);
            for(size_t vi=0;vi<vertexCount;++vi) {
                nova::Vertex v;
                if(!readFinite(v.position.x)||!readFinite(v.position.y)||!readFinite(v.position.z)||
                   !readFinite(v.normal.x)||!readFinite(v.normal.y)||!readFinite(v.normal.z)||
                   !readFinite(v.u)||!readFinite(v.v)) return false;
                vertices.push_back(v);
            }
            std::vector<uint32_t> indices(indexCount);
            for(uint32_t& index:indices) if(!(file>>index)||index>=vertexCount) return false;
            binding.baseMesh.setData(std::move(vertices),std::move(indices));
            if(!binding.baseMesh.isValid()) return false;
            binding.jointNodes.resize(jointCount);
            binding.inverseBindMatrices.resize(jointCount);
            for(size_t j=0;j<jointCount;++j) {
                if(!(file>>binding.jointNodes[j]) || binding.jointNodes[j]<0 ||
                   static_cast<size_t>(binding.jointNodes[j])>=nodeCount) return false;
                for(float& v:binding.inverseBindMatrices[j].m) if(!readFinite(v)) return false;
            }
            binding.influences.resize(influenceCount);
            for(auto& influence:binding.influences) {
                for(uint32_t& j:influence.joints) {
                    if(!(file>>j) || (jointCount && j>=jointCount)) return false;
                }
                float sum=0.0f;
                for(float& w:influence.weights) {
                    if(!readFinite(w)||w<0.0f||w>1.001f) return false;
                    sum+=w;
                }
                if(sum>1e-8f) for(float& w:influence.weights) w/=sum;
            }
            binding.morphTargets.reserve(morphCount);
            for(size_t mt=0;mt<morphCount;++mt) {
                nova::glb::MorphTarget target;
                size_t positionCount=0,normalCount=0;
                if(!(file>>std::quoted(target.name)>>positionCount>>normalCount) ||
                   (positionCount!=0 && positionCount!=vertexCount) ||
                   (normalCount!=0 && normalCount!=vertexCount)) return false;
                target.positions.resize(positionCount);
                target.normals.resize(normalCount);
                for(auto& v:target.positions)
                    if(!readFinite(v.x)||!readFinite(v.y)||!readFinite(v.z)) return false;
                for(auto& v:target.normals)
                    if(!readFinite(v.x)||!readFinite(v.y)||!readFinite(v.z)) return false;
                binding.morphTargets.push_back(std::move(target));
            }
            asset.meshes.push_back(std::move(binding));
        }
        assets.push_back(std::move(asset));
    }
    return true;
}

void startSculptWorker() {
    bool expected=false;
    if(!gSculptWorkerStarted.compare_exchange_strong(expected,true))return;
    std::thread([](){
        for(;;) {
            SculptDabJob job;
            {
                std::unique_lock<std::mutex> lock(gSculptQueueMutex);
                gSculptQueueCv.wait(lock,[](){return !gSculptQueue.empty();});
                job=std::move(gSculptQueue.front());
                gSculptQueue.pop_front();
            }
            gSculptQueueSpaceCv.notify_one();
            std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
            if(!gSculptMesh) { completeSculptJobs(); continue; }
            if(job.begin){gSculptMesh->beginStroke();completeSculptJobs();continue;}
            if(job.end){
                gSculptMesh->endStroke();
                if(gSculptMesh->runQueuedDynamicTopology()){
                    gSculptMeshDirty.store(true,std::memory_order_release);
                    gSculptMaskDirty.store(true,std::memory_order_release);
                }
                completeSculptJobs();continue;
            }
            if(gSculptMesh->applyDab(job.center,job.normal,job.delta,job.brush)) {
                if(job.brush.type==7||job.brush.type==11) {
                    gSculptMaskDirty.store(true,std::memory_order_release);
                    // Mask values are visualized through per-vertex tint in the normal mesh pass.
                    gSculptMeshDirty.store(true,std::memory_order_release);
                } else gSculptMeshDirty.store(true,std::memory_order_release);
            }
            completeSculptJobs();
        }
    }).detach();
}
void enqueueSculptJob(const SculptDabJob& job) {
    {
        std::unique_lock<std::mutex> lock(gSculptQueueMutex);
        // Apply back-pressure rather than dropping old dabs. Dropping the first
        // dab or a stroke boundary can corrupt Grab state and leave a partial stroke.
        gSculptQueueSpaceCv.wait(lock, []() {
            return gSculptQueue.size() < MAX_SCULPT_QUEUE_JOBS;
        });
        gSculptJobsPending.fetch_add(1, std::memory_order_acq_rel);
        gSculptQueue.push_back(job);
    }
    gSculptQueueCv.notify_one();
}

void clearQueuedSculptJobs() {
    uint32_t dropped = 0;
    {
        std::lock_guard<std::mutex> lock(gSculptQueueMutex);
        dropped = static_cast<uint32_t>(gSculptQueue.size());
        gSculptQueue.clear();
    }
    if (dropped != 0) {
        // Pending also includes a job already being processed, so subtract only
        // the jobs that were actually removed while holding the queue mutex.
        completeSculptJobs(dropped);
    }
    gSculptQueueSpaceCv.notify_all();
    // Any job already removed from the queue may still be executing. Do not
    // replace or restore the SculptMesh until that in-flight job has finished.
    waitForSculptJobs();
}

bool syncSculptMeshToScene(uint32_t objectId) {
    if (objectId == 0 || !gSculptMesh || objectId != gSculptMeshId) return false;
    std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
    if (!gSculptMesh || objectId != gSculptMeshId) return false;
    nova::Mesh synchronized;
    if (!gSculptMesh->toMesh(synchronized) || !synchronized.isValid()) return false;
    if (!gRenderer.updateMesh(objectId, synchronized)) return false;
    gCustomMeshes[objectId] = std::move(synchronized);
    gSculptMasks[objectId] = gSculptMesh->mask;
    gSculptMeshDirty.store(false, std::memory_order_release);
    gSculptMaskDirty.store(false, std::memory_order_release);
    return true;
}





bool gInitialized = false;
bool gPaused = false;
bool gWorldSpace = true;
bool gSnapEnabled = true;
bool gPhysicsEnabled = false;
bool gPhysicsGrounded = false;
bool gJumpWasPressed = false;
float gVerticalVelocity = 0.0f;

int gTransformMode = 0;

float gGridSnap = 10.0f;
float gRotationSnap = 10.0f;
float gScaleSnap = 0.25f;
float gCameraSpeed = 3.0f;

struct SceneSnapshot {
    std::vector<nova::SceneObject> objects;
    std::vector<std::pair<uint32_t, uint32_t>> hierarchyParents;
    std::unordered_map<uint32_t, nova::Mesh> customMeshes;
    std::unordered_map<uint32_t, std::vector<float>> sculptMasks;
    std::vector<nova::glb::Asset> glbAssets;
    std::vector<uint32_t> sculptFaceSetIds;
    std::vector<nova::SculptMesh::MultiresLevel> sculptMultiresLevels;
    uint32_t activeFaceSet = 1;
    int activeMultiresLevel = 0;
    bool showFaceSets = true;
    bool includesCustomMeshes = false;
    uint32_t selectedId = 0;
};

std::vector<SceneSnapshot> gUndoStack;
std::vector<SceneSnapshot> gRedoStack;
constexpr size_t MAX_UNDO_STEPS = 64;
// Full custom-mesh snapshots are much heavier than ordinary scene snapshots.
// Keep sculpt/model undo bounded for mobile memory while retaining a larger
// lightweight history for transform and scene-only operations.
constexpr size_t MAX_CUSTOM_MESH_UNDO_STEPS = 12;

SceneSnapshot captureScene(bool includeCustomMeshes = false) {
    SceneSnapshot snapshot;
    snapshot.objects = gScene.getObjects();
    if (gCoreEngine.running()) {
        snapshot.hierarchyParents = gSceneAdapter.serializeHierarchy(gCoreEngine.world());
    }
    snapshot.includesCustomMeshes = includeCustomMeshes;
    if (includeCustomMeshes) {
        snapshot.customMeshes = gCustomMeshes;
        snapshot.sculptMasks = gSculptMasks;
        snapshot.glbAssets = gGLBAssets;
        if(gSculptMesh){
            snapshot.sculptFaceSetIds=gSculptMesh->faceSetIds;
            snapshot.sculptMultiresLevels=gSculptMesh->multiresLevels;
            snapshot.activeFaceSet=gSculptMesh->activeFaceSet;
            snapshot.activeMultiresLevel=gSculptMesh->activeMultiresLevel;
            snapshot.showFaceSets=gSculptMesh->showFaceSets;
            if(snapshot.activeMultiresLevel>=0&&
               static_cast<size_t>(snapshot.activeMultiresLevel)<snapshot.sculptMultiresLevels.size()){
                auto& active=snapshot.sculptMultiresLevels[static_cast<size_t>(snapshot.activeMultiresLevel)];
                active.positions=gSculptMesh->positions;active.indices=gSculptMesh->indices;
                active.mask=gSculptMesh->mask;active.faceSets=gSculptMesh->faceSetIds;
            }
        }
    }
    snapshot.selectedId = gScene.selectedId();
    return snapshot;
}

void recordUndo(bool includeCustomMeshes = false) {
    synchronizeCoreScene();
    if(includeCustomMeshes)waitForSculptJobs();
    gUndoStack.push_back(captureScene(includeCustomMeshes));
    const size_t limit = includeCustomMeshes
            ? MAX_CUSTOM_MESH_UNDO_STEPS
            : MAX_UNDO_STEPS;
    while (gUndoStack.size() > limit) {
        gUndoStack.erase(gUndoStack.begin());
    }
    gRedoStack.clear();
}

void restoreScene(const SceneSnapshot& snapshot) {
    gScene.clear();
    if (snapshot.includesCustomMeshes) { gCustomMeshes = snapshot.customMeshes; gSculptMasks = snapshot.sculptMasks; gGLBAssets = snapshot.glbAssets; }
    for (const nova::SceneObject& object : snapshot.objects) {
        gScene.addObject(object);
    }
    if (snapshot.selectedId != 0) {
        gScene.select(snapshot.selectedId);
    }
    gRenderer.releaseAllMeshes();
    for (const auto& entry : gCustomMeshes) gRenderer.uploadMesh(entry.first, entry.second);
    updateGLBAssets(0.0f, false);
    clearQueuedSculptJobs();
    {
        std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
        auto restored=gCustomMeshes.find(gSculptMeshId);
        if(restored!=gCustomMeshes.end()&&gSculptMode) {
            gSculptMesh.reset(new nova::SculptMesh());
            const auto& verts=restored->second.getVertices();
            gSculptMesh->positions.reserve(verts.size());
            gSculptMesh->normals.reserve(verts.size());
            for(const auto& v:verts){gSculptMesh->positions.push_back(v.position);gSculptMesh->normals.push_back(v.normal);}
            gSculptMesh->indices=restored->second.getIndices();
            gSculptMesh->mask=gSculptMasks[gSculptMeshId];
            if(snapshot.sculptFaceSetIds.size()==gSculptMesh->indices.size()/3)
                gSculptMesh->faceSetIds=snapshot.sculptFaceSetIds;
            else gSculptMesh->faceSetIds.assign(gSculptMesh->indices.size()/3,1u);
            gSculptMesh->multiresLevels=snapshot.sculptMultiresLevels;
            gSculptMesh->activeMultiresLevel=snapshot.activeMultiresLevel;
            gSculptMesh->activeFaceSet=snapshot.activeFaceSet;
            gActiveFaceSet=snapshot.activeFaceSet;
            gSculptMesh->showFaceSets=snapshot.showFaceSets;
            gSculptMesh->buildAdjacency();gSculptMesh->buildChunks();gSculptMesh->buildBVH();
        } else if(gSculptMode) { gSculptMesh.reset();gSculptMeshId=0; }
        gSculptMeshDirty.store(false,std::memory_order_release);
    gSculptMaskDirty.store(false,std::memory_order_release);
    }
    gVerticalVelocity = 0.0f;
    gPhysicsGrounded = false;
    gJumpWasPressed = false;
    synchronizeCoreScene();
    if (gCoreEngine.running() &&
        !gSceneAdapter.restoreHierarchy(gCoreEngine.world(), snapshot.hierarchyParents)) {
        NOVA_LOG("Failed to restore hierarchy from undo snapshot");
    }
}

bool applyUndo(bool undo) {
    synchronizeCoreScene();
    std::vector<SceneSnapshot>& source = undo ? gUndoStack : gRedoStack;
    std::vector<SceneSnapshot>& destination = undo ? gRedoStack : gUndoStack;
    if (source.empty()) return false;

    const bool includesCustomMeshes = source.back().includesCustomMeshes;
    destination.push_back(captureScene(includesCustomMeshes));
    const size_t historyLimit = includesCustomMeshes
            ? MAX_CUSTOM_MESH_UNDO_STEPS
            : MAX_UNDO_STEPS;
    while (destination.size() > historyLimit) {
        destination.erase(destination.begin());
    }

    SceneSnapshot target = source.back();
    source.pop_back();
    restoreScene(target);
    return true;
}

int gViewportWidth = 1;
int gViewportHeight = 1;

constexpr float PI = 3.14159265358979323846f;
constexpr float RAD_TO_DEG = 57.29577951308232f;

float radians(float degrees) {
    return degrees / RAD_TO_DEG;
}

float snapValue(float value, float step) {
    if (step <= 0.0001f) {
        return value;
    }

    return std::round(value / step) * step;
}

void applyShowFlags(int flags) {
    RendererSettings settings = gRenderer.getSettings();

    settings.showGrid = (flags & 1) != 0;
    settings.showShadows = (flags & 2) != 0;
    settings.showSky = (flags & 4) != 0;
    settings.showCharacters = (flags & 8) != 0;
    settings.showStatistics = (flags & 16) != 0;
    settings.showBounds = (flags & 32) != 0;

    settings.showSelectionOutline = true;

    gRenderer.setSettings(settings);
}

void setCameraDirection(const nova::Vec3& direction) {
    nova::Vec3 dir = nova::normalize(direction);

    if (nova::length(dir) < 0.0001f) {
        return;
    }

    gCamera.yaw = std::atan2(dir.z, dir.x) * RAD_TO_DEG;
    gCamera.pitch = std::asin(
        std::clamp(dir.y, -1.0f, 1.0f)
    ) * RAD_TO_DEG;

    gCamera.pitch = std::clamp(
        gCamera.pitch,
        -89.0f,
        89.0f
    );
}

nova::Mat4 multiplyMat4(const nova::Mat4& a, const nova::Mat4& b) {
    nova::Mat4 out;
    for (int col=0;col<4;col++) for(int row=0;row<4;row++) {
        out.m[col*4+row]=0.0f;
        for(int k=0;k<4;k++) out.m[col*4+row]+=a.m[k*4+row]*b.m[col*4+k];
    }
    return out;
}

bool invertMat4(const nova::Mat4& input, nova::Mat4& output) {
    float a[4][8]{};
    for(int r=0;r<4;r++){for(int col=0;col<4;col++)a[r][col]=input.m[col*4+r];a[r][r+4]=1.0f;}
    for(int col=0;col<4;col++){
        int pivot=col;for(int r=col+1;r<4;r++)if(std::fabs(a[r][col])>std::fabs(a[pivot][col]))pivot=r;
        if(std::fabs(a[pivot][col])<1e-9f)return false;
        if(pivot!=col)for(int k=0;k<8;k++)std::swap(a[pivot][k],a[col][k]);
        float d=a[col][col];for(int k=0;k<8;k++)a[col][k]/=d;
        for(int r=0;r<4;r++)if(r!=col){float q=a[r][col];for(int k=0;k<8;k++)a[r][k]-=q*a[col][k];}
    }
    for(int r=0;r<4;r++)for(int col=0;col<4;col++)output.m[col*4+r]=a[r][col+4];
    return true;
}

nova::Vec3 unprojectPoint(const nova::Mat4& inverse, float x, float y, float z, bool& ok) {
    float v[4]={x,y,z,1.0f},o[4]={0,0,0,0};
    for(int row=0;row<4;row++)for(int col=0;col<4;col++)o[row]+=inverse.m[col*4+row]*v[col];
    if(std::fabs(o[3])<1e-8f){ok=false;return nova::Vec3();}
    ok=true;return nova::Vec3(o[0]/o[3],o[1]/o[3],o[2]/o[3]);
}

bool makeScreenRay(float screenX, float screenY, nova::Vec3& ray) {
    if(gViewportWidth<=0||gViewportHeight<=0)return false;
    float nx=(2.0f*screenX/gViewportWidth)-1.0f;
    float ny=1.0f-(2.0f*screenY/gViewportHeight);
    nova::Mat4 vp=multiplyMat4(gCamera.projectionMatrix((float)gViewportWidth/(float)gViewportHeight),gCamera.viewMatrix());
    nova::Mat4 inverse;
    if(!invertMat4(vp,inverse))return false;
    bool nearOk=false,farOk=false;
    nova::Vec3 nearPoint=unprojectPoint(inverse,nx,ny,-1.0f,nearOk);
    nova::Vec3 farPoint=unprojectPoint(inverse,nx,ny,1.0f,farOk);
    if(!nearOk||!farOk)return false;
    ray=nova::normalize(farPoint-nearPoint);
    return nova::length(ray)>0.0001f;
}
// Transform helpers use the same Rz * Ry * Rx order as Renderer::makeModelMatrix.
nova::Vec3 rotateByObject(const nova::Vec3& v, const nova::Vec3& degrees) {
    const float k=3.14159265358979323846f/180.0f;
    const float x=degrees.x*k,y=degrees.y*k,z=degrees.z*k;
    const float cx=std::cos(x),sx=std::sin(x),cy=std::cos(y),sy=std::sin(y),cz=std::cos(z),sz=std::sin(z);
    const nova::Vec3 rx(v.x, v.y*cx-v.z*sx, v.y*sx+v.z*cx);
    const nova::Vec3 ry(rx.x*cy+rx.z*sy, rx.y, -rx.x*sy+rx.z*cy);
    return nova::Vec3(ry.x*cz-ry.y*sz, ry.x*sz+ry.y*cz, ry.z);
}
nova::Vec3 inverseRotateByObject(const nova::Vec3& v, const nova::Vec3& degrees) {
    const float k=3.14159265358979323846f/180.0f;
    const float x=-degrees.x*k,y=-degrees.y*k,z=-degrees.z*k;
    const float cx=std::cos(x),sx=std::sin(x),cy=std::cos(y),sy=std::sin(y),cz=std::cos(z),sz=std::sin(z);
    const nova::Vec3 rz(v.x*cz-v.y*sz, v.x*sz+v.y*cz, v.z);
    const nova::Vec3 ry(rz.x*cy+rz.z*sy, rz.y, -rz.x*sy+rz.z*cy);
    return nova::Vec3(ry.x, ry.y*cx-ry.z*sx, ry.y*sx+ry.z*cx);
}
nova::Vec3 worldToSculptLocalPoint(const nova::Vec3& world, const nova::Transform& t) {
    nova::Vec3 p=inverseRotateByObject(world-t.position,t.rotation);
    return nova::Vec3(p.x/std::max(0.01f,std::fabs(t.scale.x)),
                      p.y/std::max(0.01f,std::fabs(t.scale.y)),
                      p.z/std::max(0.01f,std::fabs(t.scale.z)));
}
nova::Vec3 worldToSculptLocalVector(const nova::Vec3& world, const nova::Transform& t) {
    nova::Vec3 p=inverseRotateByObject(world,t.rotation);
    return nova::Vec3(p.x/std::max(0.01f,std::fabs(t.scale.x)),
                      p.y/std::max(0.01f,std::fabs(t.scale.y)),
                      p.z/std::max(0.01f,std::fabs(t.scale.z)));
}
nova::Vec3 sculptLocalToWorldPoint(const nova::Vec3& local, const nova::Transform& t) {
    return t.position+rotateByObject(nova::Vec3(local.x*t.scale.x,local.y*t.scale.y,local.z*t.scale.z),t.rotation);
}
nova::Vec3 sculptLocalToWorldNormal(const nova::Vec3& local, const nova::Transform& t) {
    return nova::normalize(rotateByObject(nova::Vec3(local.x/std::max(0.01f,std::fabs(t.scale.x)),
        local.y/std::max(0.01f,std::fabs(t.scale.y)),local.z/std::max(0.01f,std::fabs(t.scale.z))),t.rotation));
}
float sculptLocalRadius(float worldRadius, const nova::Transform& t) {
    const float sx=std::max(0.01f,std::fabs(t.scale.x));
    const float sy=std::max(0.01f,std::fabs(t.scale.y));
    const float sz=std::max(0.01f,std::fabs(t.scale.z));
    return worldRadius/std::cbrt(sx*sy*sz);
}

bool selectObjectAt(float screenX, float screenY) {
    nova::Vec3 ray;

    if (!makeScreenRay(screenX, screenY, ray)) {
        return false;
    }

    float closestDistance = 1000000.0f;
    uint32_t closestId = 0;

    const nova::Vec3 origin = gCamera.position;

    for (const nova::SceneObject& object : gScene.getObjects()) {
        if (!object.visible) {
            continue;
        }

        const nova::Vec3 objectPosition = worldPositionForObject(object);
        nova::Vec3 toObject = objectPosition - origin;

        float distanceAlongRay = nova::dot(toObject, ray);

        if (distanceAlongRay <= 0.0f) {
            continue;
        }

        nova::Vec3 closestPoint =
            origin + ray * distanceAlongRay;

        nova::Vec3 difference = objectPosition - closestPoint;
        const nova::Vec3 worldScale = worldScaleForObject(object);

        float radius = std::max({
            std::fabs(worldScale.x),
            std::fabs(worldScale.y),
            std::fabs(worldScale.z)
        });

        radius = std::max(radius * 0.9f, 0.15f);

        if (nova::length(difference) <= radius &&
            distanceAlongRay < closestDistance) {
            closestDistance = distanceAlongRay;
            closestId = object.id;
        }
    }

    if (closestId != 0) {
        const bool selected = gScene.select(closestId);
        synchronizeCoreScene();
        return selected;
    }

    gScene.deselect();
    synchronizeCoreScene();
    return false;
}

void focusSelectedObject() {
    nova::SceneObject* object = gScene.selected();

    if (object == nullptr) {
        return;
    }

    nova::Vec3 target = worldPositionForObject(*object);
    const nova::Vec3 worldScale = worldScaleForObject(*object);

    float objectSize = std::max({
        std::fabs(worldScale.x),
        std::fabs(worldScale.y),
        std::fabs(worldScale.z)
    });

    float distance = std::max(objectSize * 3.5f, 4.0f);

    gCamera.position = target + nova::Vec3(
        distance * 0.55f,
        distance * 0.45f,
        distance
    );

    setCameraDirection(target - gCamera.position);
}

void setCameraPreset(int view) {
    const float distance = 32.0f;

    switch (view) {
        case 0:
            gCamera.reset();
            break;

        case 1:
            gCamera.position = nova::Vec3(0.0f, distance, 0.0f);
            gCamera.yaw = -90.0f;
            gCamera.pitch = -89.0f;
            break;

        case 2:
            gCamera.position = nova::Vec3(0.0f, -distance, 0.0f);
            gCamera.yaw = -90.0f;
            gCamera.pitch = 89.0f;
            break;

        case 3:
            gCamera.position = nova::Vec3(-distance, 0.0f, 0.0f);
            gCamera.yaw = 0.0f;
            gCamera.pitch = 0.0f;
            break;

        case 4:
            gCamera.position = nova::Vec3(distance, 0.0f, 0.0f);
            gCamera.yaw = 180.0f;
            gCamera.pitch = 0.0f;
            break;

        case 5:
            gCamera.position = nova::Vec3(0.0f, 0.0f, distance);
            gCamera.yaw = -90.0f;
            gCamera.pitch = 0.0f;
            break;

        case 6:
            gCamera.position = nova::Vec3(0.0f, 0.0f, -distance);
            gCamera.yaw = 90.0f;
            gCamera.pitch = 0.0f;
            break;

        default:
            gCamera.reset();
            break;
    }
}

void moveSelected(
    float deltaX,
    float deltaY,
    float deltaZ
) {
    synchronizeCoreScene();
    nova::Transform* selected = selectedTransformForEdit();
    if (!selected) return;
    nova::Transform& transform = *selected;

    if (gTransformMode == 3) {
        transform.scale.x += deltaX;
        transform.scale.y += deltaY;
        transform.scale.z += deltaZ;

        if (gSnapEnabled) {
            transform.scale.x = std::max(
                0.01f,
                snapValue(transform.scale.x, gScaleSnap)
            );

            transform.scale.y = std::max(
                0.01f,
                snapValue(transform.scale.y, gScaleSnap)
            );

            transform.scale.z = std::max(
                0.01f,
                snapValue(transform.scale.z, gScaleSnap)
            );
        }

        synchronizeCoreScene();
        return;
    }

    if (gTransformMode == 2) {
        transform.rotation.x += deltaX;
        transform.rotation.y += deltaY;
        transform.rotation.z += deltaZ;

        if (gSnapEnabled) {
            transform.rotation.x =
                snapValue(transform.rotation.x, gRotationSnap);

            transform.rotation.y =
                snapValue(transform.rotation.y, gRotationSnap);

            transform.rotation.z =
                snapValue(transform.rotation.z, gRotationSnap);
        }

        synchronizeCoreScene();
        return;
    }

    nova::Vec3 movement(deltaX, deltaY, deltaZ);

    if (gWorldSpace && gCoreEngine.running()) {
        const nova::core::Entity entity =
            gSceneAdapter.entityForLegacyId(gScene.selectedId());
        const auto* hierarchy = gCoreEngine.world().get<nova::core::HierarchyComponent>(entity);
        if (hierarchy && hierarchy->parent) {
            const auto* parentWorld =
                gCoreEngine.world().get<nova::core::WorldTransformComponent>(hierarchy->parent);
            nova::Vec3 localMovement;
            if (!parentWorld ||
                !nova::core::inverseTransformVector(parentWorld->matrix, movement, localMovement)) {
                NOVA_LOG("Cannot apply world-space translation under a singular parent transform");
                return;
            }
            movement = localMovement;
        }
    }

    if (!gWorldSpace) {
        float angle = radians(gCamera.yaw);

        float localX =
            movement.x * std::cos(angle) -
            movement.z * std::sin(angle);

        float localZ =
            movement.x * std::sin(angle) +
            movement.z * std::cos(angle);

        movement.x = localX;
        movement.z = localZ;
    }

    transform.position = transform.position + movement;

    if (gSnapEnabled) {
        transform.position.x =
            snapValue(transform.position.x, gGridSnap);

        transform.position.y =
            snapValue(transform.position.y, gGridSnap);

        transform.position.z =
            snapValue(transform.position.z, gGridSnap);
    }
    synchronizeCoreScene();
}

} // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeInit(
    JNIEnv*,
    jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (gInitialized) {
        return;
    }

    NOVA_LOG("Initializing Novaingine V2");

    gCamera.reset();

    nova::SceneFactory::buildDefaultScene(gScene);

    if (!initializeCoreEngine()) {
        NOVA_LOG("Core engine or renderer subsystem initialization failed");
        gInitialized = false;
        return;
    }

    gRenderer.setClearColor(
        0.12f,
        0.22f,
        0.38f,
        1.0f
    );

    gRenderer.setViewportEnabled(true);
    gRenderer.setViewMode(0);

    applyShowFlags(31);

    gInitialized = true;
    startSculptWorker();

    NOVA_LOG(
        "Novaingine initialized. Scene objects: %zu",
        gScene.objectCount()
    );
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeResize(
    JNIEnv*,
    jclass,
    jint width,
    jint height
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    gViewportWidth = std::max(1, static_cast<int>(width));
    gViewportHeight = std::max(1, static_cast<int>(height));

    if (gInitialized) {
        gRenderer.resize(gViewportWidth, gViewportHeight);
    }
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeRender(
    JNIEnv*,
    jclass,
    jfloat deltaTime
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) {
        return;
    }

    float dt = std::clamp(
        static_cast<float>(deltaTime),
        0.0f,
        0.1f
    );

    if (!gPaused) {
        updateGLBAssets(dt, true);
        if (gVisualScript.enabled) {
            if (!gVisualScriptStarted) {
                gVisualScriptRuntime.execute(gVisualScript, gScene, true, dt);
                gVisualScriptStarted = true;
            }
            gVisualScriptRuntime.execute(gVisualScript, gScene, false, dt);
        }
    }

    if(gSculptMaskDirty.load(std::memory_order_acquire)) {
        std::unique_lock<std::mutex> dataLock(gSculptDataMutex,std::try_to_lock);
        if(dataLock.owns_lock()&&gSculptMesh&&gSculptMeshId!=0) {
            gSculptMasks[gSculptMeshId]=gSculptMesh->mask;
            gSculptMaskDirty.store(false,std::memory_order_release);
        }
    }
    if(gSculptMeshDirty.load(std::memory_order_acquire)) {
        std::unique_lock<std::mutex> dataLock(gSculptDataMutex,std::try_to_lock);
        if(dataLock.owns_lock()&&gSculptMesh&&gSculptMeshId!=0) {
            nova::Mesh updated;
            if(gSculptMesh->toMesh(updated)) {
                gSculptMesh->uploadChunks();
                gCustomMeshes[gSculptMeshId]=std::move(updated);
                gSculptMasks[gSculptMeshId]=gSculptMesh->mask;
                gRenderer.updateMesh(gSculptMeshId,gCustomMeshes[gSculptMeshId]);
                gSculptMeshDirty.store(false,std::memory_order_release);
            }
        }
    }

    // Synchronize the legacy editor scene into the engine-owned ECS and
    // update registered subsystems before the existing renderer consumes it.
    if (!gCoreEngine.update(dt)) {
        NOVA_LOG("Core engine subsystem update failed");
        return;
    }

    if (!gSceneAdapter.buildRenderScene(gCoreEngine.world(), gCustomMeshes, gRenderScene)) {
        NOVA_LOG("ECS render-scene snapshot failed; skipping this frame to avoid rendering stale or legacy-only data");
        return;
    }

    gRenderer.beginFrame();
    gRenderer.render(gRenderScene, gCamera);
    gRenderer.endFrame();
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeTouch(
    JNIEnv*,
    jclass,
    jfloat deltaX,
    jfloat deltaY
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized || gPaused) {
        return;
    }

    gCamera.rotate(
        static_cast<float>(deltaX),
        static_cast<float>(deltaY)
    );
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeOrbitSelected(
    JNIEnv*, jclass, jfloat deltaX, jfloat deltaY
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized || gPaused) return;

    nova::SceneObject* selected = gScene.selected();
    if (selected == nullptr) return;

    const nova::Vec3 target = worldPositionForObject(*selected);
    nova::Vec3 offset = gCamera.position - target;
    float distance = nova::length(offset);
    if (distance < 0.25f) distance = 4.0f;

    float yaw = std::atan2(offset.z, offset.x);
    float pitch = std::asin(std::clamp(offset.y / distance, -1.0f, 1.0f));
    yaw += static_cast<float>(deltaX) * 0.008f;
    pitch -= static_cast<float>(deltaY) * 0.008f;
    pitch = std::clamp(pitch, -1.48f, 1.48f);

    const float horizontal = distance * std::cos(pitch);
    gCamera.position = target + nova::Vec3(
        horizontal * std::cos(yaw),
        distance * std::sin(pitch),
        horizontal * std::sin(yaw)
    );
    setCameraDirection(target - gCamera.position);
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeZoom(
    JNIEnv*,
    jclass,
    jfloat scale
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) {
        return;
    }

    gCamera.zoom(static_cast<float>(scale));
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativePan(
    JNIEnv*,
    jclass,
    jfloat deltaX,
    jfloat deltaY
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized || gPaused) {
        return;
    }

    float scale = std::max(gCamera.fieldOfView, 20.0f) * 0.0025f;

    gCamera.pan(
        -static_cast<float>(deltaX) * scale,
        static_cast<float>(deltaY) * scale
    );
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeFly(
    JNIEnv*,
    jclass,
    jfloat forward,
    jfloat right,
    jfloat vertical,
    jfloat deltaTime
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized || gPaused) {
        return;
    }

    gCamera.movementSpeed = gCameraSpeed;

    const float dt = std::clamp(
        static_cast<float>(deltaTime), 0.0f, 0.05f
    );

    if (gPhysicsEnabled) {
        // nativeFly runs before nativeRender on Android. Refresh ECS hierarchy
        // first so Play-mode collision uses the same propagated transforms as
        // the renderer, even when a parent moved earlier in this frame.
        if (!gCoreEngine.update(0.0f) ||
            !gSceneAdapter.buildRenderScene(gCoreEngine.world(), gCustomMeshes, gRenderScene)) {
            NOVA_LOG("Could not refresh ECS collision scene for Play mode");
            return;
        }
        nova::PhysicsWorld::step(
            gRenderScene,
            gCamera,
            static_cast<float>(forward),
            static_cast<float>(right),
            static_cast<float>(vertical),
            dt,
            gCameraSpeed,
            gVerticalVelocity,
            gPhysicsGrounded,
            gJumpWasPressed
        );
    } else {
        gCamera.move(
            static_cast<float>(forward),
            static_cast<float>(right),
            static_cast<float>(vertical),
            dt
        );
    }
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeFocus(
    JNIEnv*,
    jclass,
    jfloat screenX,
    jfloat screenY
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) {
        return;
    }

    if (screenX >= 0.0f && screenY >= 0.0f) {
        selectObjectAt(
            static_cast<float>(screenX),
            static_cast<float>(screenY)
        );
    }

    focusSelectedObject();
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSelect(
    JNIEnv*,
    jclass,
    jfloat screenX,
    jfloat screenY
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) {
        return;
    }

    selectObjectAt(
        static_cast<float>(screenX),
        static_cast<float>(screenY)
    );
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetViewMode(
    JNIEnv*,
    jclass,
    jint mode
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) {
        return;
    }

    int safeMode = std::clamp(
        static_cast<int>(mode),
        0,
        7
    );

    gRenderer.setViewMode(safeMode);
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetCameraView(
    JNIEnv*,
    jclass,
    jint view
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) {
        return;
    }

    setCameraPreset(static_cast<int>(view));
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetShowFlags(
    JNIEnv*,
    jclass,
    jint flags
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) {
        return;
    }

    applyShowFlags(static_cast<int>(flags));
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetTransformMode(
    JNIEnv*,
    jclass,
    jint mode
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    gTransformMode = std::clamp(
        static_cast<int>(mode),
        0,
        3
    );
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetWorldSpace(
    JNIEnv*,
    jclass,
    jboolean worldSpace
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    gWorldSpace = worldSpace == JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetSnap(
    JNIEnv*,
    jclass,
    jboolean enabled,
    jfloat grid,
    jfloat rotation,
    jfloat scale
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    gSnapEnabled = enabled == JNI_TRUE;

    gGridSnap = std::max(0.001f, static_cast<float>(grid));
    gRotationSnap = std::max(0.001f, static_cast<float>(rotation));
    gScaleSnap = std::max(0.001f, static_cast<float>(scale));
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeMoveSelected(
    JNIEnv*,
    jclass,
    jfloat deltaX,
    jfloat deltaY,
    jfloat deltaZ
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) {
        return;
    }

    if (gScene.selected() != nullptr) recordUndo();
    moveSelected(
        static_cast<float>(deltaX),
        static_cast<float>(deltaY),
        static_cast<float>(deltaZ)
    );
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetCameraSpeed(
    JNIEnv*,
    jclass,
    jfloat speed
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    gCameraSpeed = std::clamp(
        static_cast<float>(speed),
        0.1f,
        50.0f
    );

    gCamera.movementSpeed = gCameraSpeed;
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetExposure(
    JNIEnv*,
    jclass,
    jfloat exposure
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) return;

    RendererSettings settings = gRenderer.getSettings();
    settings.exposure = std::clamp(
        static_cast<float>(exposure), 0.25f, 4.0f
    );
    gRenderer.setSettings(settings);
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetPhysicsEnabled(
    JNIEnv*,
    jclass,
    jboolean enabled
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    gPhysicsEnabled = enabled == JNI_TRUE;
    gVerticalVelocity = 0.0f;
    gPhysicsGrounded = false;
    gJumpWasPressed = false;

    if (gPhysicsEnabled) {
        gCamera.position.y = std::max(
            gCamera.position.y,
            nova::PhysicsWorld::PLAYER_HEIGHT + 0.05f
        );
        gCamera.target = gCamera.position + gCamera.forward() * 10.0f;
    }

    NOVA_LOG("Character physics %s",
        gPhysicsEnabled ? "enabled" : "disabled");
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetPaused(
    JNIEnv*,
    jclass,
    jboolean paused
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    gPaused = paused == JNI_TRUE;
}



JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSaveScene(
    JNIEnv* env, jclass, jstring pathValue
) {
    if (!pathValue) return JNI_FALSE;
    const char* rawPath = env->GetStringUTFChars(pathValue, nullptr);
    if (!rawPath) return JNI_FALSE;
    const std::string path(rawPath);
    env->ReleaseStringUTFChars(pathValue, rawPath);

    std::lock_guard<std::mutex> lock(engineMutex);
    waitForSculptJobs();
    std::lock_guard<std::mutex> sculptLock(gSculptDataMutex);
    synchronizeCoreScene();

    const std::string temporaryPath = path + ".tmp";
    std::ofstream file(temporaryPath, std::ios::out | std::ios::trunc);
    if (!file) return JNI_FALSE;
    file << std::setprecision(9);
    file << "NOVA_PROJECT 6\n";
    file << gScene.objectCount() << " " << gScene.selectedId() << " "
         << gSculptMeshId << "\n";
    file << gCamera.position.x << " " << gCamera.position.y << " " << gCamera.position.z << " "
         << gCamera.target.x << " " << gCamera.target.y << " " << gCamera.target.z << " "
         << gCamera.yaw << " " << gCamera.pitch << " " << gCamera.fieldOfView << " "
         << gCamera.nearPlane << " " << gCamera.farPlane << " " << gCamera.movementSpeed << "\n";

    for (const nova::SceneObject& o : gScene.getObjects()) {
        file << o.id << " " << static_cast<int>(o.primitive) << " "
             << std::quoted(o.name) << " "
             << o.transform.position.x << " " << o.transform.position.y << " " << o.transform.position.z << " "
             << o.transform.rotation.x << " " << o.transform.rotation.y << " " << o.transform.rotation.z << " "
             << o.transform.scale.x << " " << o.transform.scale.y << " " << o.transform.scale.z << " "
             << o.color.r << " " << o.color.g << " " << o.color.b << " " << o.color.a << " "
             << o.material.baseColor.x << " " << o.material.baseColor.y << " " << o.material.baseColor.z << " "
             << o.material.roughness << " " << o.material.metallic << " "
             << o.visible << " " << o.castsShadow << " " << o.isStatic << "\n";
    }

    const auto hierarchyLinks = gCoreEngine.running()
        ? gSceneAdapter.serializeHierarchy(gCoreEngine.world())
        : std::vector<std::pair<uint32_t, uint32_t>>{};
    file << hierarchyLinks.size() << "\n";
    for (const auto& link : hierarchyLinks) {
        file << link.first << " " << link.second << "\n";
    }

    file << gCustomMeshes.size() << "\n";
    for (const auto& entry : gCustomMeshes) {
        const auto& vertices = entry.second.getVertices();
        const auto& indices = entry.second.getIndices();
        file << entry.first << " " << vertices.size() << " " << indices.size() << "\n";
        for (const auto& v : vertices) {
            file << v.position.x << " " << v.position.y << " " << v.position.z << " "
                 << v.normal.x << " " << v.normal.y << " " << v.normal.z << " "
                 << v.u << " " << v.v << "\n";
        }
        for (uint32_t index : indices) file << index << " ";
        file << "\n";
        auto maskIt = gSculptMasks.find(entry.first);
        const size_t maskCount = maskIt == gSculptMasks.end() ? 0 : maskIt->second.size();
        file << maskCount << "\n";
        if (maskIt != gSculptMasks.end()) {
            for (float value : maskIt->second) file << value << " ";
            file << "\n";
        }
    }

    file << (gSculptMesh ? 1 : 0) << "\n";
    if (gSculptMesh) {
        file << gSculptMesh->positions.size() << " " << gSculptMesh->indices.size() << "\n";
        for (size_t i = 0; i < gSculptMesh->positions.size(); ++i) {
            const auto& p = gSculptMesh->positions[i];
            const nova::Vec3 n = i < gSculptMesh->normals.size()
                ? gSculptMesh->normals[i] : nova::Vec3(0, 1, 0);
            const float mask = i < gSculptMesh->mask.size() ? gSculptMesh->mask[i] : 0.0f;
            file << p.x << " " << p.y << " " << p.z << " "
                 << n.x << " " << n.y << " " << n.z << " " << mask << "\n";
        }
        for (uint32_t index : gSculptMesh->indices) file << index << " ";
        file << "\n";
        if(!gSculptMesh->multiresLevels.empty()&&gSculptMesh->activeMultiresLevel>=0&&
           static_cast<size_t>(gSculptMesh->activeMultiresLevel)<gSculptMesh->multiresLevels.size()){
            auto& active=gSculptMesh->multiresLevels[static_cast<size_t>(gSculptMesh->activeMultiresLevel)];
            active.positions=gSculptMesh->positions;active.indices=gSculptMesh->indices;
            active.mask=gSculptMesh->mask;active.faceSets=gSculptMesh->faceSetIds;
        }
        file << gSculptMesh->faceSetIds.size() << " " << gSculptMesh->activeFaceSet << " "
             << (gSculptMesh->showFaceSets?1:0) << " " << gSculptMesh->activeMultiresLevel << " "
             << gSculptMesh->multiresLevels.size() << "\n";
        for(uint32_t setId:gSculptMesh->faceSetIds)file << setId << " ";
        file << "\n";
        for(const auto& level:gSculptMesh->multiresLevels){
            file << level.positions.size() << " " << level.indices.size() << " "
                 << level.mask.size() << " " << level.faceSets.size() << " "
                 << level.parentA.size() << " " << level.parentB.size() << " "
                 << level.detail.size() << " " << level.maskDetail.size() << "\n";
            for(const auto& p:level.positions)file << p.x << " " << p.y << " " << p.z << " ";
            file << "\n";
            for(uint32_t index:level.indices)file << index << " ";
            file << "\n";
            for(float value:level.mask)file << value << " ";
            file << "\n";
            for(uint32_t setId:level.faceSets)file << setId << " ";
            file << "\n";
            for(uint32_t index:level.parentA)file << index << " ";
            file << "\n";
            for(uint32_t index:level.parentB)file << index << " ";
            file << "\n";
            for(const auto& value:level.detail)file << value.x << " " << value.y << " " << value.z << " ";
            file << "\n";
            for(float value:level.maskDetail)file << value << " ";
            file << "\n";
        }
    }

    file << gVisualScript.enabled << " " << gVisualScript.runOnBeginPlay << " "
         << gVisualScript.runOnTick << " " << std::quoted(gVisualScript.name) << " "
         << gVisualScript.nodes.size() << "\n";
    for (const auto& node : gVisualScript.nodes) {
        file << node.id << " " << static_cast<int>(node.type) << " "
             << node.next << " " << node.trueNext << " " << node.falseNext << " "
             << node.objectId << " "
             << node.vectorValue.x << " " << node.vectorValue.y << " " << node.vectorValue.z << " "
             << node.value << " " << node.compareValue << " " << node.condition << "\n";
    }
    writeGLBAssets(file);

    file.flush();
    const bool written = file.good();
    file.close();
    if (!written) {
        std::remove(temporaryPath.c_str());
        return JNI_FALSE;
    }
    if (std::rename(temporaryPath.c_str(), path.c_str()) != 0) {
        std::remove(temporaryPath.c_str());
        return JNI_FALSE;
    }
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeLoadScene(
    JNIEnv* env, jclass, jstring pathValue
) {
    if (!pathValue) return JNI_FALSE;
    const char* rawPath = env->GetStringUTFChars(pathValue, nullptr);
    if (!rawPath) return JNI_FALSE;
    const std::string path(rawPath);
    env->ReleaseStringUTFChars(pathValue, rawPath);
    std::ifstream file(path);
    if (!file) return JNI_FALSE;

    std::string magic;
    int version = 0;
    size_t objectCount = 0;
    uint32_t selectedId = 0, sculptMeshId = 0;
    if (!(file >> magic >> version)) return JNI_FALSE;
    const bool legacy = magic == "NOVA_SCENE" && version == 1;
    const bool current = magic == "NOVA_PROJECT" && (version >= 2 && version <= 6);
    const bool projectHasGLB = magic == "NOVA_PROJECT" && (version >= 3 && version <= 6);
    const bool projectV4 = magic == "NOVA_PROJECT" && (version == 4 || version == 5 || version == 6);
    const bool projectV5 = magic == "NOVA_PROJECT" && (version == 5 || version == 6);
    const bool projectV6 = magic == "NOVA_PROJECT" && version == 6;
    if (!legacy && !current) return JNI_FALSE;
    if (!(file >> objectCount) || objectCount > 10000) return JNI_FALSE;
    if (current && !(file >> selectedId >> sculptMeshId)) return JNI_FALSE;

    nova::Camera loadedCamera;
    if (current) {
        if (!(file >> loadedCamera.position.x >> loadedCamera.position.y >> loadedCamera.position.z
              >> loadedCamera.target.x >> loadedCamera.target.y >> loadedCamera.target.z
              >> loadedCamera.yaw >> loadedCamera.pitch >> loadedCamera.fieldOfView
              >> loadedCamera.nearPlane >> loadedCamera.farPlane >> loadedCamera.movementSpeed))
            return JNI_FALSE;
    }

    nova::Scene loadedScene;
    for (size_t i = 0; i < objectCount; ++i) {
        nova::SceneObject o;
        int primitive = 0;
        if (!(file >> o.id >> primitive >> std::quoted(o.name)
              >> o.transform.position.x >> o.transform.position.y >> o.transform.position.z
              >> o.transform.rotation.x >> o.transform.rotation.y >> o.transform.rotation.z
              >> o.transform.scale.x >> o.transform.scale.y >> o.transform.scale.z
              >> o.color.r >> o.color.g >> o.color.b >> o.color.a))
            return JNI_FALSE;
        if (current) {
            if (!(file >> o.material.baseColor.x >> o.material.baseColor.y >> o.material.baseColor.z
                  >> o.material.roughness >> o.material.metallic
                  >> o.visible >> o.castsShadow >> o.isStatic)) return JNI_FALSE;
        } else {
            if (!(file >> o.material.roughness >> o.material.metallic
                  >> o.visible >> o.castsShadow >> o.isStatic)) return JNI_FALSE;
            o.material.baseColor = nova::Vec3(o.color.r, o.color.g, o.color.b);
        }
        if (o.id == 0 || primitive < 0 || primitive > 7 ||
            !std::isfinite(o.transform.position.x) || !std::isfinite(o.transform.position.y) ||
            !std::isfinite(o.transform.position.z) || !std::isfinite(o.transform.scale.x) ||
            !std::isfinite(o.transform.scale.y) || !std::isfinite(o.transform.scale.z))
            return JNI_FALSE;
        o.primitive = static_cast<nova::PrimitiveType>(primitive);
        if (!loadedScene.addObject(o)) return JNI_FALSE;
    }

    std::vector<std::pair<uint32_t, uint32_t>> loadedHierarchy;
    if (projectV6) {
        size_t hierarchyCount = 0;
        if (!(file >> hierarchyCount) || hierarchyCount > objectCount) return JNI_FALSE;
        std::unordered_set<uint32_t> children;
        std::unordered_map<uint32_t, uint32_t> parents;
        loadedHierarchy.reserve(hierarchyCount);
        for (size_t i = 0; i < hierarchyCount; ++i) {
            uint32_t childId = 0, parentId = 0;
            if (!(file >> childId >> parentId) || childId == 0 || parentId == 0 ||
                childId == parentId || loadedScene.find(childId) == nullptr ||
                loadedScene.find(parentId) == nullptr || !children.insert(childId).second) {
                return JNI_FALSE;
            }
            parents.emplace(childId, parentId);
            loadedHierarchy.emplace_back(childId, parentId);
        }
        for (const auto& relation : parents) {
            std::unordered_set<uint32_t> visited;
            uint32_t cursor = relation.first;
            while (parents.find(cursor) != parents.end()) {
                if (!visited.insert(cursor).second) return JNI_FALSE;
                cursor = parents.at(cursor);
            }
        }
    }

    std::unordered_map<uint32_t, nova::Mesh> loadedMeshes;
    std::unordered_map<uint32_t, std::vector<float>> loadedMasks;
    std::unique_ptr<nova::SculptMesh> loadedSculpt;
    nova::VisualScript loadedScript;

    if (current) {
        size_t meshCount = 0;
        if (!(file >> meshCount) || meshCount > 10000) return JNI_FALSE;
        for (size_t m = 0; m < meshCount; ++m) {
            uint32_t id = 0;
            size_t vertexCount = 0, indexCount = 0;
            if (!(file >> id >> vertexCount >> indexCount) ||
                id == 0 || vertexCount == 0 || vertexCount > 5000000 ||
                indexCount == 0 || indexCount > 30000000 || indexCount % 3 != 0)
                return JNI_FALSE;
            std::vector<nova::Vertex> vertices;
            vertices.reserve(vertexCount);
            for (size_t v = 0; v < vertexCount; ++v) {
                nova::Vertex vertex;
                if (!(file >> vertex.position.x >> vertex.position.y >> vertex.position.z
                      >> vertex.normal.x >> vertex.normal.y >> vertex.normal.z
                      >> vertex.u >> vertex.v)) return JNI_FALSE;
                if (!std::isfinite(vertex.position.x) || !std::isfinite(vertex.position.y) ||
                    !std::isfinite(vertex.position.z) || !std::isfinite(vertex.normal.x) ||
                    !std::isfinite(vertex.normal.y) || !std::isfinite(vertex.normal.z) ||
                    !std::isfinite(vertex.u) || !std::isfinite(vertex.v)) return JNI_FALSE;
                vertices.push_back(vertex);
            }
            std::vector<uint32_t> indices(indexCount);
            for (uint32_t& index : indices) {
                if (!(file >> index) || index >= vertexCount) return JNI_FALSE;
            }
            nova::Mesh mesh;
            mesh.setData(std::move(vertices), std::move(indices));
            if (!mesh.isValid() || !loadedMeshes.emplace(id, std::move(mesh)).second)
                return JNI_FALSE;
            size_t maskCount = 0;
            if (!(file >> maskCount) || (maskCount != 0 && maskCount != vertexCount))
                return JNI_FALSE;
            std::vector<float> mask(maskCount);
            for (float& value : mask) {
                if (!(file >> value) || !std::isfinite(value)) return JNI_FALSE;
                value = std::clamp(value, 0.0f, 1.0f);
            }
            loadedMasks.emplace(id, std::move(mask));
        }

        int hasSculpt = 0;
        if (!(file >> hasSculpt) || (hasSculpt != 0 && hasSculpt != 1)) return JNI_FALSE;
        if (hasSculpt) {
            size_t vertexCount = 0, indexCount = 0;
            if (!(file >> vertexCount >> indexCount) ||
                vertexCount == 0 || vertexCount > 5000000 ||
                indexCount == 0 || indexCount > 30000000 || indexCount % 3 != 0)
                return JNI_FALSE;
            loadedSculpt.reset(new nova::SculptMesh());
            loadedSculpt->positions.resize(vertexCount);
            loadedSculpt->normals.resize(vertexCount);
            loadedSculpt->mask.resize(vertexCount);
            for (size_t i = 0; i < vertexCount; ++i) {
                auto& p = loadedSculpt->positions[i];
                auto& n = loadedSculpt->normals[i];
                float& mask = loadedSculpt->mask[i];
                if (!(file >> p.x >> p.y >> p.z >> n.x >> n.y >> n.z >> mask))
                    return JNI_FALSE;
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) ||
                    !std::isfinite(n.x) || !std::isfinite(n.y) || !std::isfinite(n.z) ||
                    !std::isfinite(mask)) return JNI_FALSE;
                mask = std::clamp(mask, 0.0f, 1.0f);
            }
            loadedSculpt->indices.resize(indexCount);
            for (uint32_t& index : loadedSculpt->indices) {
                if (!(file >> index) || index >= vertexCount) return JNI_FALSE;
            }
            loadedSculpt->faceSetIds.assign(indexCount/3,1u);
            if(projectV5){
                size_t faceSetCount=0,levelCount=0;
                int showFaceSets=1,activeLevel=0;
                if(!(file>>faceSetCount>>loadedSculpt->activeFaceSet>>showFaceSets
                        >>activeLevel>>levelCount)||
                   faceSetCount!=indexCount/3||levelCount>5||
                   showFaceSets<0||showFaceSets>1||
                   (levelCount==0&&activeLevel!=0)||
                   (levelCount>0&&(activeLevel<0||static_cast<size_t>(activeLevel)>=levelCount)))
                    return JNI_FALSE;
                for(uint32_t& id:loadedSculpt->faceSetIds){
                    if(!(file>>id)||id>1000000u)return JNI_FALSE;
                }
                loadedSculpt->showFaceSets=showFaceSets==1;
                loadedSculpt->activeMultiresLevel=activeLevel;
                size_t totalLevelVertices=0;
                for(size_t levelIndex=0;levelIndex<levelCount;++levelIndex){
                    nova::SculptMesh::MultiresLevel level;
                    size_t pCount=0,iCount=0,mCount=0,fCount=0,aCount=0,bCount=0,dCount=0,mdCount=0;
                    if(!(file>>pCount>>iCount>>mCount>>fCount>>aCount>>bCount>>dCount>>mdCount)||
                       pCount==0||pCount>180000||iCount==0||iCount>660000||iCount%3!=0||
                       mCount!=pCount||fCount!=iCount/3||
                       (levelIndex==0&&(aCount!=0||bCount!=0||dCount!=0||mdCount!=0))||
                       (levelIndex>0&&(aCount!=pCount||bCount!=pCount||dCount!=pCount||mdCount!=pCount)))
                        return JNI_FALSE;
                    totalLevelVertices+=pCount;
                    if(totalLevelVertices>500000)return JNI_FALSE;
                    level.positions.resize(pCount);level.indices.resize(iCount);
                    level.mask.resize(mCount);level.faceSets.resize(fCount);
                    level.parentA.resize(aCount);level.parentB.resize(bCount);
                    level.detail.resize(dCount);level.maskDetail.resize(mdCount);
                    for(auto& p:level.positions){
                        if(!(file>>p.x>>p.y>>p.z)||!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z))
                            return JNI_FALSE;
                    }
                    for(uint32_t& index:level.indices)
                        if(!(file>>index)||index>=pCount)return JNI_FALSE;
                    for(float& value:level.mask){
                        if(!(file>>value)||!std::isfinite(value))return JNI_FALSE;
                        value=std::clamp(value,0.0f,1.0f);
                    }
                    for(uint32_t& setId:level.faceSets)
                        if(!(file>>setId)||setId>1000000u)return JNI_FALSE;
                    for(uint32_t& index:level.parentA)if(!(file>>index))return JNI_FALSE;
                    for(uint32_t& index:level.parentB)if(!(file>>index))return JNI_FALSE;
                    for(size_t q=0;q<level.detail.size();++q){
                        auto& v=level.detail[q];
                        if(!(file>>v.x>>v.y>>v.z)||!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z))
                            return JNI_FALSE;
                    }
                    for(float& value:level.maskDetail)
                        if(!(file>>value)||!std::isfinite(value))return JNI_FALSE;
                    if(levelIndex>0){
                        const size_t parentCount=loadedSculpt->multiresLevels.back().positions.size();
                        for(size_t q=0;q<pCount;++q)
                            if(level.parentA[q]>=parentCount||level.parentB[q]>=parentCount)return JNI_FALSE;
                    }
                    loadedSculpt->multiresLevels.push_back(std::move(level));
                }
                if(levelCount>0){
                    const auto& active=loadedSculpt->multiresLevels[static_cast<size_t>(activeLevel)];
                    if(active.positions.size()!=vertexCount||active.indices.size()!=indexCount)
                        return JNI_FALSE;
                }
            }
            loadedSculpt->buildAdjacency();
            loadedSculpt->buildChunks();
            loadedSculpt->buildBVH();
            if (sculptMeshId == 0 || loadedScene.find(sculptMeshId) == nullptr)
                return JNI_FALSE;
            nova::Mesh sculptRenderMesh;
            if (!loadedSculpt->toMesh(sculptRenderMesh)) return JNI_FALSE;
            loadedMeshes[sculptMeshId] = std::move(sculptRenderMesh);
            loadedMasks[sculptMeshId] = loadedSculpt->mask;
        } else if (sculptMeshId != 0) {
            return JNI_FALSE;
        }

        size_t nodeCount = 0;
        if (!(file >> loadedScript.enabled >> loadedScript.runOnBeginPlay
              >> loadedScript.runOnTick >> std::quoted(loadedScript.name)
              >> nodeCount) || nodeCount > 128) return JNI_FALSE;
        loadedScript.nodes.reserve(nodeCount);
        for (size_t i = 0; i < nodeCount; ++i) {
            nova::VisualNode node;
            int type = 0;
            if (!(file >> node.id >> type >> node.next >> node.trueNext >> node.falseNext
                  >> node.objectId >> node.vectorValue.x >> node.vectorValue.y >> node.vectorValue.z
                  >> node.value >> node.compareValue >> node.condition)) return JNI_FALSE;
            if (node.id == 0 || type < 0 || type > 8 ||
                !std::isfinite(node.vectorValue.x) || !std::isfinite(node.vectorValue.y) ||
                !std::isfinite(node.vectorValue.z) || !std::isfinite(node.value) ||
                !std::isfinite(node.compareValue)) return JNI_FALSE;
            node.type = static_cast<nova::VisualNodeType>(type);
            loadedScript.nodes.push_back(node);
        }
    }

    std::vector<nova::glb::Asset> loadedGLBAssets;
    if (projectHasGLB) {
        if (!readGLBAssets(file, loadedGLBAssets, projectV4)) return JNI_FALSE;
        for (const auto& asset : loadedGLBAssets)
            for (const auto& binding : asset.meshes)
                if (loadedScene.find(binding.objectId) == nullptr) return JNI_FALSE;
    }

    std::lock_guard<std::mutex> lock(engineMutex);
    waitForSculptJobs();
    std::lock_guard<std::mutex> sculptLock(gSculptDataMutex);
    recordUndo(true);
    gRenderer.releaseAllMeshes();
    gScene = std::move(loadedScene);
    if (current && selectedId != 0) gScene.select(selectedId);
    gUndoStack.clear();
    gRedoStack.clear();
    gCustomMeshes = std::move(loadedMeshes);
    gSculptMasks = std::move(loadedMasks);
    gGLBAssets = std::move(loadedGLBAssets);
    gSculptMesh = std::move(loadedSculpt);
    gSculptMeshId = current ? sculptMeshId : 0;
    gActiveFaceSet=gSculptMesh?gSculptMesh->activeFaceSet:1u;
    gFaceSetPaintMode=false;
    gVisualScript = std::move(loadedScript);
    gVisualScriptStarted = false;
    if (current) gCamera = loadedCamera;
    else gCamera.reset();
    gSculptMode = false;
    gSculptStrokeActive = false;
    gHasPreviousSculptHit = false;
    gRenderer.setSculptCursor(false, nova::Vec3(), nova::Vec3(0, 1, 0), 0.18f);
    gSculptMeshDirty.store(false, std::memory_order_release);
    gSculptMaskDirty.store(false, std::memory_order_release);
    for (auto& entry : gCustomMeshes) {
        if (gSculptMesh && gSculptMeshId != 0 && entry.first == gSculptMeshId) {
            nova::Mesh restoredSculptDisplay;
            if (!gSculptMesh->toMesh(restoredSculptDisplay) ||
                !restoredSculptDisplay.isValid()) return JNI_FALSE;
            entry.second = std::move(restoredSculptDisplay);
        }
        if (!gRenderer.uploadMesh(entry.first, entry.second)) return JNI_FALSE;
    }
    updateGLBAssets(0.0f, false);
    if (gSculptMesh) {
        if (!gSculptMesh->uploadChunks()) return JNI_FALSE;
    }
    synchronizeCoreScene();
    if (gCoreEngine.running() &&
        !gSceneAdapter.restoreHierarchy(gCoreEngine.world(), loadedHierarchy)) {
        NOVA_LOG("Failed to restore hierarchy from project file");
        return JNI_FALSE;
    }
    gVerticalVelocity = 0.0f;
    gPhysicsEnabled = false;
    gPhysicsGrounded = false;
    gJumpWasPressed = false;
    synchronizeCoreScene();
    return JNI_TRUE;
}

JNIEXPORT jobjectArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetSceneObjects(
    JNIEnv* env, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    jclass stringClass = env->FindClass("java/lang/String");
    jobjectArray result = env->NewObjectArray(
        static_cast<jsize>(gScene.objectCount()), stringClass, nullptr
    );
    for (jsize i = 0; i < static_cast<jsize>(gScene.objectCount()); ++i) {
        const nova::SceneObject* object = gScene.get(static_cast<size_t>(i));
        if (!object) continue;
        std::string row = std::to_string(object->id) + "|" + object->name;
        jstring value = env->NewStringUTF(row.c_str());
        env->SetObjectArrayElement(result, i, value);
        env->DeleteLocalRef(value);
    }
    return result;
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSelectObjectById(
    JNIEnv*, jclass, jint objectId
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (gInitialized && gScene.select(static_cast<uint32_t>(objectId))) {
        synchronizeCoreScene();
    }
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetObjectParent(
    JNIEnv*, jclass, jint childObjectId, jint parentObjectId
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized || !gCoreEngine.running() || childObjectId <= 0 || parentObjectId < 0) return JNI_FALSE;
    synchronizeCoreScene();
    const nova::core::Entity child = gSceneAdapter.entityForLegacyId(static_cast<std::uint32_t>(childObjectId));
    const nova::core::Entity parent = parentObjectId == 0
        ? nova::core::Entity{}
        : gSceneAdapter.entityForLegacyId(static_cast<std::uint32_t>(parentObjectId));
    if (!child || (parentObjectId != 0 && !parent)) return JNI_FALSE;
    recordUndo();
    if (!gSceneAdapter.setParent(gCoreEngine.world(), child, parent)) return JNI_FALSE;
    synchronizeCoreScene();
    return JNI_TRUE;
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetObjectParent(
    JNIEnv*, jclass, jint objectId
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized || !gCoreEngine.running() || objectId <= 0) return 0;
    synchronizeCoreScene();
    const nova::core::Entity entity = gSceneAdapter.entityForLegacyId(static_cast<std::uint32_t>(objectId));
    const auto* hierarchy = gCoreEngine.world().get<nova::core::HierarchyComponent>(entity);
    return hierarchy && hierarchy->parent
        ? static_cast<jint>(gSceneAdapter.legacyIdForEntity(hierarchy->parent)) : 0;
}

JNIEXPORT jfloatArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetObjectWorldMatrix(
    JNIEnv* env, jclass, jint objectId
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    jfloat values[16] = {};
    if (gInitialized && gCoreEngine.running() && objectId > 0) {
        synchronizeCoreScene();
        const auto* worldTransform = gSceneAdapter.worldTransformForLegacyId(
            gCoreEngine.world(), static_cast<std::uint32_t>(objectId));
        if (worldTransform) {
            for (int i=0;i<16;++i) values[i] = worldTransform->matrix.m[i];
        }
    }
    jfloatArray result = env->NewFloatArray(16);
    if (result) env->SetFloatArrayRegion(result, 0, 16, values);
    return result;
}

JNIEXPORT jfloatArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetSelectedMaterial(
    JNIEnv* env, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    synchronizeCoreScene();
    jfloat values[6] = {};
    const nova::SceneObject* object = gScene.selected();
    if (object) {
        const auto entity = gSceneAdapter.entityForLegacyId(object->id);
        const auto* material = gCoreEngine.running()
            ? gCoreEngine.world().get<nova::core::MaterialComponent>(entity) : nullptr;
        const nova::Color color = material ? material->color : object->color;
        const nova::Material pbr = material ? material->material : object->material;
        values[0]=color.r; values[1]=color.g; values[2]=color.b; values[3]=color.a;
        values[4]=pbr.roughness; values[5]=pbr.metallic;
    }
    jfloatArray result=env->NewFloatArray(6);
    if(result)env->SetFloatArrayRegion(result,0,6,values);
    return result;
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetSelectedMaterial(
    JNIEnv* env, jclass, jfloatArray values
) {
    if (!values || env->GetArrayLength(values) < 6) return;
    jfloat v[6]; env->GetFloatArrayRegion(values,0,6,v);
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized || !gScene.selected()) return;
    synchronizeCoreScene();
    const auto entity = gSceneAdapter.entityForLegacyId(gScene.selectedId());
    auto* material = gCoreEngine.running()
        ? gCoreEngine.world().get<nova::core::MaterialComponent>(entity) : nullptr;
    if (!material) return;
    recordUndo();
    material->color = nova::Color(
        std::clamp(v[0],0.0f,1.0f), std::clamp(v[1],0.0f,1.0f),
        std::clamp(v[2],0.0f,1.0f), std::clamp(v[3],0.0f,1.0f));
    material->material.baseColor = nova::Vec3(material->color.r,material->color.g,material->color.b);
    material->material.roughness = std::clamp(v[4],0.0f,1.0f);
    material->material.metallic = std::clamp(v[5],0.0f,1.0f);
    synchronizeCoreScene();
}

JNIEXPORT jfloatArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetSelectedTransform(
    JNIEnv* env, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    synchronizeCoreScene();
    jfloat values[9] = {};
    const nova::SceneObject* object = gScene.selected();
    const nova::core::Entity entity = object
        ? gSceneAdapter.entityForLegacyId(object->id) : nova::core::Entity{};
    const nova::core::TransformComponent* component =
        gCoreEngine.running() ? gCoreEngine.world().get<nova::core::TransformComponent>(entity) : nullptr;
    const nova::Transform* transform = component ? &component->value : (object ? &object->transform : nullptr);
    if (transform) {
        values[0] = transform->position.x;
        values[1] = transform->position.y;
        values[2] = transform->position.z;
        values[3] = transform->rotation.x;
        values[4] = transform->rotation.y;
        values[5] = transform->rotation.z;
        values[6] = transform->scale.x;
        values[7] = transform->scale.y;
        values[8] = transform->scale.z;
    }
    jfloatArray result = env->NewFloatArray(9);
    env->SetFloatArrayRegion(result, 0, 9, values);
    return result;
}

JNIEXPORT jfloatArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeProjectSelectedPosition(
    JNIEnv* env, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    jfloat values[4] = {0.0f, 0.0f, 2.0f, 0.0f};
    const nova::SceneObject* object = gScene.selected();
    if (gInitialized && object && gViewportWidth > 0 && gViewportHeight > 0) {
        synchronizeCoreScene();
        const nova::Vec3 p = worldPositionForObject(*object);
        nova::Mat4 vp = multiplyMat4(
            gCamera.projectionMatrix(static_cast<float>(gViewportWidth) /
                                     static_cast<float>(gViewportHeight)),
            gCamera.viewMatrix()
        );
        const float x = p.x, y = p.y, z = p.z;
        const float clipX = vp.m[0] * x + vp.m[4] * y + vp.m[8] * z + vp.m[12];
        const float clipY = vp.m[1] * x + vp.m[5] * y + vp.m[9] * z + vp.m[13];
        const float clipZ = vp.m[2] * x + vp.m[6] * y + vp.m[10] * z + vp.m[14];
        const float clipW = vp.m[3] * x + vp.m[7] * y + vp.m[11] * z + vp.m[15];
        if (clipW > 0.0001f) {
            values[0] = clipX / clipW;
            values[1] = clipY / clipW;
            values[2] = clipZ / clipW;
            values[3] = clipW;
        }
    }
    jfloatArray result = env->NewFloatArray(4);
    if (result) env->SetFloatArrayRegion(result, 0, 4, values);
    return result;
}

JNIEXPORT jfloatArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeProjectSelectedGizmo(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lock(engineMutex);
    synchronizeCoreScene();
    jfloat values[16] = {};
    const nova::SceneObject* object = gScene.selected();
    if (gInitialized && object && gViewportWidth > 0 && gViewportHeight > 0) {
        const nova::Mat4 vp = multiplyMat4(
            gCamera.projectionMatrix((float)gViewportWidth/(float)gViewportHeight),
            gCamera.viewMatrix());
        const nova::Mat4 model = worldMatrixForObject(*object);
        const nova::Vec3 points[4] = {
            nova::core::transformPoint(model, nova::Vec3()),
            nova::core::transformPoint(model, nova::Vec3(1.0f,0.0f,0.0f)),
            nova::core::transformPoint(model, nova::Vec3(0.0f,1.0f,0.0f)),
            nova::core::transformPoint(model, nova::Vec3(0.0f,0.0f,1.0f))
        };
        for (int i=0;i<4;i++) {
            const nova::Vec3& p=points[i];
            const float x=vp.m[0]*p.x+vp.m[4]*p.y+vp.m[8]*p.z+vp.m[12];
            const float y=vp.m[1]*p.x+vp.m[5]*p.y+vp.m[9]*p.z+vp.m[13];
            const float z=vp.m[2]*p.x+vp.m[6]*p.y+vp.m[10]*p.z+vp.m[14];
            const float w=vp.m[3]*p.x+vp.m[7]*p.y+vp.m[11]*p.z+vp.m[15];
            const int o=i*4;
            if (w>0.0001f) { values[o]=x/w; values[o+1]=y/w; values[o+2]=z/w; values[o+3]=w; }
        }
    }
    jfloatArray result=env->NewFloatArray(16);
    if(result)env->SetFloatArrayRegion(result,0,16,values);
    return result;
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetSelectedTransform(
    JNIEnv* env, jclass, jfloatArray values
) {
    if (!values || env->GetArrayLength(values) < 9) return;
    jfloat v[9];
    env->GetFloatArrayRegion(values, 0, 9, v);
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return;
    if (!gScene.selected()) return;
    recordUndo();
    nova::Transform* transform = selectedTransformForEdit();
    if (!transform) return;
    transform->position = nova::Vec3(v[0], v[1], v[2]);
    transform->rotation = nova::Vec3(v[3], v[4], v[5]);
    transform->scale = nova::Vec3(
        std::max(0.01f, v[6]),
        std::max(0.01f, v[7]),
        std::max(0.01f, v[8])
    );
    synchronizeCoreScene();
}


JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeBeginTransformEdit(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (gInitialized && gScene.selected()) recordUndo();
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeUpdateSelectedTransform(JNIEnv* env, jclass, jfloatArray values) {
    if (!values || env->GetArrayLength(values) < 9) return;
    jfloat v[9];
    env->GetFloatArrayRegion(values,0,9,v);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return;
    if (!gScene.selected()) return;
    nova::Transform* transform = selectedTransformForEdit();
    if (!transform) return;
    transform->position = nova::Vec3(v[0],v[1],v[2]);
    transform->rotation = nova::Vec3(v[3],v[4],v[5]);
    transform->scale = nova::Vec3(std::max(0.01f,v[6]),std::max(0.01f,v[7]),std::max(0.01f,v[8]));
    synchronizeCoreScene();
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeImportGlb(JNIEnv* env, jclass, jstring pathValue) {
    if (!pathValue) return -1;
    const char* rawPath = env->GetStringUTFChars(pathValue, nullptr);
    if (!rawPath) return -1;
    const std::string path(rawPath);
    env->ReleaseStringUTFChars(pathValue, rawPath);

    cgltf_options options{};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&options, path.c_str(), &data) != cgltf_result_success || !data) return -1;
    if (cgltf_load_buffers(&options, data, path.c_str()) != cgltf_result_success ||
        cgltf_validate(data) != cgltf_result_success) {
        cgltf_free(data);
        return -1;
    }
    if(data->nodes_count>10000 || data->meshes_count>2000 ||
       data->skins_count>1000 || data->animations_count>100) {
        cgltf_free(data);
        return -1;
    }

    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) { cgltf_free(data); return -1; }

    nova::glb::Asset asset=buildGLBAsset(data,path);
    if(asset.nodes.empty()) asset.nodes.emplace_back();
    size_t imported=0, totalVertices=0;
    recordUndo(true);

    auto importPrimitive = [&](const cgltf_mesh& src, const cgltf_primitive& prim,
                               size_t nodeIndex, const cgltf_skin* skin,
                               const std::string& objectName, size_t primitiveIndex) {
        if(imported>=200 || prim.type!=cgltf_primitive_type_triangles) return;
        const cgltf_accessor *pos=nullptr,*norm=nullptr,*uv=nullptr;
        const cgltf_accessor *jointSet[2]={nullptr,nullptr};
        const cgltf_accessor *weightSet[2]={nullptr,nullptr};
        for(cgltf_size ai=0;ai<prim.attributes_count;++ai) {
            const cgltf_attribute& at=prim.attributes[ai];
            if(at.type==cgltf_attribute_type_position) pos=at.data;
            else if(at.type==cgltf_attribute_type_normal) norm=at.data;
            else if(at.type==cgltf_attribute_type_texcoord && at.index==0) uv=at.data;
            else if(at.type==cgltf_attribute_type_joints && at.index>=0 && at.index<2)
                jointSet[at.index]=at.data;
            else if(at.type==cgltf_attribute_type_weights && at.index>=0 && at.index<2)
                weightSet[at.index]=at.data;
        }
        if(!pos || pos->count<3 || pos->count>250000 ||
           totalVertices+pos->count>750000) return;
        const size_t count=static_cast<size_t>(pos->count);
        if(prim.indices && (prim.indices->count<3 || prim.indices->count>750000 ||
                            prim.indices->count%3!=0)) return;

        std::vector<float> positions(count*3), normals, texcoords;
        if(cgltf_accessor_unpack_floats(pos,positions.data(),positions.size())!=positions.size()) return;
        if(norm) {
            normals.resize(count*3);
            if(norm->count<count || cgltf_accessor_unpack_floats(norm,normals.data(),normals.size())!=normals.size()) return;
        }
        if(uv) {
            texcoords.resize(count*2);
            if(uv->count<count || cgltf_accessor_unpack_floats(uv,texcoords.data(),texcoords.size())!=texcoords.size()) return;
        }
        nova::Mesh mesh;
        mesh.reserve(count,prim.indices?static_cast<size_t>(prim.indices->count):count*3);
        for(size_t i=0;i<count;++i) {
            const size_t p=i*3, t=i*2;
            const nova::Vec3 position(positions[p],positions[p+1],positions[p+2]);
            const nova::Vec3 normal=norm
                ?nova::normalize(nova::Vec3(normals[p],normals[p+1],normals[p+2]))
                :nova::Vec3(0,1,0);
            mesh.addVertex(nova::Vertex(position,normal,
                uv?texcoords[t]:0.0f,uv?texcoords[t+1]:0.0f));
        }
        bool valid = true;
        if(prim.indices) {
            const size_t ic=static_cast<size_t>(prim.indices->count);
            for(size_t i=0;i<ic;i+=3) {
                const cgltf_size a=cgltf_accessor_read_index(prim.indices,i);
                const cgltf_size b=cgltf_accessor_read_index(prim.indices,i+1);
                const cgltf_size d=cgltf_accessor_read_index(prim.indices,i+2);
                if(a>=count || b>=count || d>=count) { valid=false; break; }
                mesh.addTriangle(static_cast<uint32_t>(a),static_cast<uint32_t>(b),static_cast<uint32_t>(d));
            }
        } else {
            if(count%3) return;
            for(size_t i=0;i<count;i+=3)
                mesh.addTriangle(static_cast<uint32_t>(i),static_cast<uint32_t>(i+1),static_cast<uint32_t>(i+2));
        }
        if(!valid || !mesh.isValid()) return;
        if(!norm) mesh.recalculateNormals();

        nova::Color color(0.72f,0.74f,0.78f,1.0f);
        float roughness=0.65f,metallic=0.0f;
        if(prim.material) {
            const auto& material=prim.material->pbr_metallic_roughness;
            color=nova::Color(material.base_color_factor[0],material.base_color_factor[1],
                material.base_color_factor[2],material.base_color_factor[3]);
            roughness=std::clamp(material.roughness_factor,0.04f,1.0f);
            metallic=std::clamp(material.metallic_factor,0.0f,1.0f);
        }

        std::string name=objectName.empty()?(src.name?src.name:"GLB Mesh"):objectName;
        if(src.primitives_count>1) name+=" Part "+std::to_string(primitiveIndex+1);
        nova::Transform transform;
        const uint32_t id=gScene.addObject(name,nova::PrimitiveType::Cube,transform,color);
        nova::SceneObject* object=gScene.find(id);
        if(!object || !gRenderer.uploadMesh(id,mesh)) {
            gScene.removeObject(id);
            return;
        }
        object->material.baseColor=nova::Vec3(color.r,color.g,color.b);
        object->material.roughness=roughness;
        object->material.metallic=metallic;
        gCustomMeshes[id]=mesh;
        gSculptMasks[id]=std::vector<float>(count,0.0f);

        nova::glb::MeshBinding binding;
        binding.objectId=id;
        binding.node=nodeIndex;
        binding.baseMesh=mesh;

        if(skin && skin->joints_count>0 && skin->joints_count<=256) {
            binding.jointNodes.reserve(skin->joints_count);
            binding.inverseBindMatrices.resize(skin->joints_count);
            bool skinValid=true;
            for(cgltf_size ji=0;ji<skin->joints_count;++ji) {
                const int jointNode=glbNodeIndex(data,skin->joints[ji]);
                if(jointNode<0) { skinValid=false; break; }
                binding.jointNodes.push_back(jointNode);
            }
            if(skinValid && skin->inverse_bind_matrices) {
                const cgltf_accessor* accessor=skin->inverse_bind_matrices;
                if(accessor->count<skin->joints_count) skinValid=false;
                else {
                    std::vector<float> values(static_cast<size_t>(skin->joints_count)*16);
                    if(cgltf_accessor_unpack_floats(accessor,values.data(),values.size())!=values.size())
                        skinValid=false;
                    else for(size_t ji=0;ji<skin->joints_count;++ji)
                        for(int k=0;k<16;++k) binding.inverseBindMatrices[ji].m[k]=values[ji*16+k];
                }
            }
            if(skinValid) {
                if(!skin->inverse_bind_matrices)
                    for(auto& matrix:binding.inverseBindMatrices) matrix.identity();
                if(jointSet[0] && weightSet[0]) {
                    std::vector<float> jointValues[2], weightValues[2];
                    bool setsValid[2]={false,false};
                    for(int set=0;set<2;++set) {
                        if(!jointSet[set] || !weightSet[set] ||
                           jointSet[set]->count<count || weightSet[set]->count<count) continue;
                        jointValues[set].resize(count*4);
                        weightValues[set].resize(count*4);
                        setsValid[set]=
                            cgltf_accessor_unpack_floats(jointSet[set],jointValues[set].data(),jointValues[set].size())==jointValues[set].size() &&
                            cgltf_accessor_unpack_floats(weightSet[set],weightValues[set].data(),weightValues[set].size())==weightValues[set].size();
                    }
                    if(setsValid[0]) {
                        binding.influences.resize(count);
                        for(size_t vi=0;vi<count;++vi) {
                            auto& influence=binding.influences[vi];
                            size_t slot=0;
                            for(int set=0;set<2;++set) {
                                if(!setsValid[set]) continue;
                                for(int k=0;k<4 && slot<8;++k,++slot) {
                                    const float jointValue=jointValues[set][vi*4+static_cast<size_t>(k)];
                                    const float weight=weightValues[set][vi*4+static_cast<size_t>(k)];
                                    if(!std::isfinite(jointValue) || jointValue<0.0f ||
                                       jointValue>=static_cast<float>(binding.jointNodes.size()) ||
                                       !std::isfinite(weight) || weight<=0.0f) continue;
                                    influence.joints[slot]=static_cast<uint32_t>(jointValue+0.5f);
                                    influence.weights[slot]=weight;
                                }
                            }
                            float sum=0.0f;
                            for(float weight:influence.weights) sum+=weight;
                            if(sum>1e-8f) for(float& weight:influence.weights) weight/=sum;
                        }
                    }
                }
            } else {
                binding.jointNodes.clear();
                binding.inverseBindMatrices.clear();
            }
        }

        const size_t targetCount=std::min<size_t>(32,prim.targets_count);
        binding.morphTargets.reserve(targetCount);
        for(size_t ti=0;ti<targetCount;++ti) {
            const cgltf_morph_target& sourceTarget=prim.targets[ti];
            const cgltf_accessor *positionDelta=nullptr,*normalDelta=nullptr;
            for(cgltf_size ai=0;ai<sourceTarget.attributes_count;++ai) {
                const cgltf_attribute& at=sourceTarget.attributes[ai];
                if(at.type==cgltf_attribute_type_position) positionDelta=at.data;
                else if(at.type==cgltf_attribute_type_normal) normalDelta=at.data;
            }
            nova::glb::MorphTarget target;
            target.name=(src.target_names && ti<src.target_names_count && src.target_names[ti])
                ?src.target_names[ti]:"Morph "+std::to_string(ti+1);
            if(!glbReadVec3Accessor(positionDelta,count,target.positions) ||
               !glbReadVec3Accessor(normalDelta,count,target.normals)) continue;
            binding.morphTargets.push_back(std::move(target));
        }

        asset.meshes.push_back(std::move(binding));
        totalVertices+=count;
        ++imported;
    };

    bool foundNodeMesh=false;
    for(cgltf_size ni=0;ni<data->nodes_count && imported<200;++ni) {
        const cgltf_node& node=data->nodes[ni];
        if(!node.mesh) continue;
        foundNodeMesh=true;
        const std::string nodeName=node.name?node.name:(node.mesh->name?node.mesh->name:"GLB Object");
        for(cgltf_size pi=0;pi<node.mesh->primitives_count && imported<200;++pi)
            importPrimitive(*node.mesh,node.mesh->primitives[pi],static_cast<size_t>(ni),
                node.skin,nodeName,static_cast<size_t>(pi));
    }
    if(!foundNodeMesh) {
        for(cgltf_size mi=0;mi<data->meshes_count && imported<200;++mi) {
            const cgltf_mesh& mesh=data->meshes[mi];
            for(cgltf_size pi=0;pi<mesh.primitives_count && imported<200;++pi)
                importPrimitive(mesh,mesh.primitives[pi],0,nullptr,
                    mesh.name?mesh.name:"GLB Mesh",static_cast<size_t>(pi));
        }
    }

    if(imported>0) {
        if(!asset.clips.empty()) {
            asset.activeClip=0;
            asset.time=0.0f;
            asset.playing=true;
        }
        gGLBAssets.push_back(std::move(asset));
        updateGLBAssets(0.0f,false);
        gScene.deselect();
    }
    cgltf_free(data);
    if(!imported) return 0;
    NOVA_LOG("Imported GLB: meshes=%zu, nodes=%zu, clips=%zu, skin/morph bindings=%zu",
        imported,gGLBAssets.back().nodes.size(),gGLBAssets.back().clips.size(),gGLBAssets.back().meshes.size());
    return static_cast<jint>(imported);
}
JNIEXPORT jobjectArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetGLBAssets(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lock(engineMutex);
    std::vector<std::string> rows;
    for(size_t ai=0;ai<gGLBAssets.size();++ai) {
        const auto& asset=gGLBAssets[ai];
        rows.push_back(std::to_string(ai)+"|"+asset.name+"|"+
            std::to_string(asset.nodes.size())+"|"+
            std::to_string(asset.meshes.size())+"|"+
            std::to_string(asset.clips.size()));
    }
    jclass stringClass=env->FindClass("java/lang/String");
    jobjectArray result=env->NewObjectArray(static_cast<jsize>(rows.size()),stringClass,nullptr);
    for(jsize i=0;i<static_cast<jsize>(rows.size());++i) {
        jstring value=env->NewStringUTF(rows[static_cast<size_t>(i)].c_str());
        env->SetObjectArrayElement(result,i,value);
        env->DeleteLocalRef(value);
    }
    return result;
}

JNIEXPORT jobjectArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetGLBSkeleton(JNIEnv* env, jclass, jint assetIndex) {
    std::lock_guard<std::mutex> lock(engineMutex);
    std::vector<std::string> rows;
    if(assetIndex>=0 && static_cast<size_t>(assetIndex)<gGLBAssets.size()) {
        const auto& asset=gGLBAssets[static_cast<size_t>(assetIndex)];
        std::vector<bool> isJoint(asset.nodes.size(),false);
        for(const auto& binding:asset.meshes)
            for(int joint:binding.jointNodes)
                if(joint>=0 && static_cast<size_t>(joint)<isJoint.size())
                    isJoint[static_cast<size_t>(joint)]=true;
        for(size_t ni=0;ni<asset.nodes.size();++ni) {
            const auto& node=asset.nodes[ni];
            rows.push_back(std::to_string(ni)+"|"+std::to_string(node.parent)+"|"+
                (isJoint[ni]?"1":"0")+"|"+node.name);
        }
    }
    jclass stringClass=env->FindClass("java/lang/String");
    jobjectArray result=env->NewObjectArray(static_cast<jsize>(rows.size()),stringClass,nullptr);
    for(jsize i=0;i<static_cast<jsize>(rows.size());++i) {
        jstring value=env->NewStringUTF(rows[static_cast<size_t>(i)].c_str());
        env->SetObjectArrayElement(result,i,value);
        env->DeleteLocalRef(value);
    }
    return result;
}

JNIEXPORT jobjectArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetGLBMorphTargets(
    JNIEnv* env, jclass, jint assetIndex, jint bindingIndex
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    std::vector<std::string> rows;
    if(assetIndex>=0 && static_cast<size_t>(assetIndex)<gGLBAssets.size()) {
        const auto& asset=gGLBAssets[static_cast<size_t>(assetIndex)];
        if(bindingIndex>=0 && static_cast<size_t>(bindingIndex)<asset.meshes.size()) {
            const auto& binding=asset.meshes[static_cast<size_t>(bindingIndex)];
            const auto& weights=asset.nodes[binding.node].morphWeights;
            for(size_t ti=0;ti<binding.morphTargets.size();++ti) {
                const float weight=ti<weights.size()?weights[ti]:0.0f;
                rows.push_back(std::to_string(ti)+"|"+binding.morphTargets[ti].name+"|"+
                    std::to_string(weight));
            }
        }
    }
    jclass stringClass=env->FindClass("java/lang/String");
    jobjectArray result=env->NewObjectArray(static_cast<jsize>(rows.size()),stringClass,nullptr);
    for(jsize i=0;i<static_cast<jsize>(rows.size());++i) {
        jstring value=env->NewStringUTF(rows[static_cast<size_t>(i)].c_str());
        env->SetObjectArrayElement(result,i,value);
        env->DeleteLocalRef(value);
    }
    return result;
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetGLBMorphWeight(
    JNIEnv*, jclass, jint assetIndex, jint bindingIndex, jint targetIndex, jfloat weight
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if(assetIndex<0 || static_cast<size_t>(assetIndex)>=gGLBAssets.size() ||
       !std::isfinite(weight) || weight<-4.0f || weight>4.0f) return JNI_FALSE;
    auto& asset=gGLBAssets[static_cast<size_t>(assetIndex)];
    if(bindingIndex<0 || static_cast<size_t>(bindingIndex)>=asset.meshes.size()) return JNI_FALSE;
    const auto& binding=asset.meshes[static_cast<size_t>(bindingIndex)];
    if(targetIndex<0 || static_cast<size_t>(targetIndex)>=binding.morphTargets.size() ||
       binding.node>=asset.nodes.size()) return JNI_FALSE;
    auto& weights=asset.nodes[binding.node].morphWeights;
    if(weights.size()<binding.morphTargets.size()) weights.resize(binding.morphTargets.size(),0.0f);
    weights[static_cast<size_t>(targetIndex)]=weight;
    updateGLBAssets(0.0f,false);
    return JNI_TRUE;
}

JNIEXPORT jobjectArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetGLBAnimations(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lock(engineMutex);
    std::vector<std::string> rows;
    for(size_t ai=0;ai<gGLBAssets.size();++ai) {
        const auto& asset=gGLBAssets[ai];
        for(size_t ci=0;ci<asset.clips.size();++ci) {
            const auto& clip=asset.clips[ci];
            rows.push_back(std::to_string(ai)+"|"+std::to_string(ci)+"|"+asset.name+"|"+
                clip.name+"|"+std::to_string(clip.duration));
        }
    }
    jclass stringClass=env->FindClass("java/lang/String");
    jobjectArray result=env->NewObjectArray(static_cast<jsize>(rows.size()),stringClass,nullptr);
    for(jsize i=0;i<static_cast<jsize>(rows.size());++i) {
        jstring value=env->NewStringUTF(rows[static_cast<size_t>(i)].c_str());
        env->SetObjectArrayElement(result,i,value);
        env->DeleteLocalRef(value);
    }
    return result;
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetGLBAnimation(
    JNIEnv*, jclass, jint assetIndex, jint clipIndex, jboolean playing
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if(assetIndex<0 || static_cast<size_t>(assetIndex)>=gGLBAssets.size()) return JNI_FALSE;
    auto& asset=gGLBAssets[static_cast<size_t>(assetIndex)];
    if(clipIndex<0 || static_cast<size_t>(clipIndex)>=asset.clips.size()) return JNI_FALSE;
    asset.activeClip=clipIndex;
    asset.time=0.0f;
    asset.playing=playing==JNI_TRUE;
    updateGLBAssets(0.0f,false);
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetGLBAnimationTime(
    JNIEnv*, jclass, jint assetIndex, jfloat seconds
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if(assetIndex<0 || static_cast<size_t>(assetIndex)>=gGLBAssets.size() ||
       !std::isfinite(seconds) || seconds<0.0f) return JNI_FALSE;
    auto& asset=gGLBAssets[static_cast<size_t>(assetIndex)];
    if(asset.activeClip<0 || static_cast<size_t>(asset.activeClip)>=asset.clips.size()) return JNI_FALSE;
    const float duration=asset.clips[static_cast<size_t>(asset.activeClip)].duration;
    asset.time=duration>1e-6f?std::fmod(seconds,duration):0.0f;
    updateGLBAssets(0.0f,false);
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetGLBAnimationPlaying(
    JNIEnv*, jclass, jint assetIndex, jboolean playing
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if(assetIndex<0 || static_cast<size_t>(assetIndex)>=gGLBAssets.size()) return JNI_FALSE;
    gGLBAssets[static_cast<size_t>(assetIndex)].playing=playing==JNI_TRUE;
    return JNI_TRUE;
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeCreateSculptMesh(
    JNIEnv*, jclass, jint shapeValue, jint densityValue
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return 0;
    // Sculpt Shape Library: sphere, plane, cube, cylinder, cone, torus,
    // capsule, wedge and a higher-density rounded sphere.
    const int shape = std::clamp(static_cast<int>(shapeValue), 0, 8);
    const int density = std::clamp(static_cast<int>(densityValue), 16, 128);
    nova::Mesh mesh;
    if (shape == 0 || shape == 8) {
        auto sculpt = std::make_unique<nova::SculptMesh>(
            nova::SculptMesh::cubeSphere(shape == 8 ? std::min(128, density * 2) : density, 1.0f));
        if (!sculpt->toMesh(mesh)) return 0;
        sculpt->uploadChunks();
        clearQueuedSculptJobs();
        std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
        gSculptMesh = std::move(sculpt);
        gSculptMeshId = 0;
    } else {
        switch (shape) {
            case 1: mesh = nova::MeshSculptor::makePlane(density); break;
            case 2: mesh = nova::PrimitiveBuilder::createCube(); break;
            case 3: mesh = nova::PrimitiveBuilder::createCylinder(std::min(128, density)); break;
            case 4: {
                const int segments = std::clamp(density, 16, 128);
                const float pi = 3.14159265358979323846f;
                for (int i = 0; i < segments; ++i) {
                    const float a0 = 2.0f*pi*i/segments, a1 = 2.0f*pi*(i+1)/segments;
                    const uint32_t s = static_cast<uint32_t>(mesh.vertexCount());
                    mesh.addVertex(nova::Vertex(nova::Vec3(0,0.5f,0),nova::Vec3(0,1,0),0.5f,1));
                    mesh.addVertex(nova::Vertex(nova::Vec3(0.5f*std::cos(a0),-0.5f,0.5f*std::sin(a0)),nova::Vec3(std::cos(a0),0.5f,std::sin(a0)),0,0));
                    mesh.addVertex(nova::Vertex(nova::Vec3(0.5f*std::cos(a1),-0.5f,0.5f*std::sin(a1)),nova::Vec3(std::cos(a1),0.5f,std::sin(a1)),1,0));
                    mesh.addTriangle(s,s+1,s+2);
                    const uint32_t b = static_cast<uint32_t>(mesh.vertexCount());
                    mesh.addVertex(nova::Vertex(nova::Vec3(0,-0.5f,0),nova::Vec3(0,-1,0),0.5f,0.5f));
                    mesh.addVertex(nova::Vertex(nova::Vec3(0.5f*std::cos(a1),-0.5f,0.5f*std::sin(a1)),nova::Vec3(0,-1,0),1,0));
                    mesh.addVertex(nova::Vertex(nova::Vec3(0.5f*std::cos(a0),-0.5f,0.5f*std::sin(a0)),nova::Vec3(0,-1,0),0,0));
                    mesh.addTriangle(b,b+1,b+2);
                }
                mesh.recalculateNormals();
                break;
            }
            case 5: {
                const int major = std::clamp(density, 16, 96), minor = std::clamp(density/2, 8, 48);
                const float pi = 3.14159265358979323846f, majorR = 0.34f, tubeR = 0.16f;
                for (int i=0;i<=major;i++) for(int j=0;j<=minor;j++) {
                    const float u=2*pi*i/major, v=2*pi*j/minor;
                    const float rr=majorR+tubeR*std::cos(v);
                    nova::Vec3 p(rr*std::cos(u),tubeR*std::sin(v),rr*std::sin(u));
                    mesh.addVertex(nova::Vertex(p,nova::normalize(nova::Vec3(std::cos(v)*std::cos(u),std::sin(v),std::cos(v)*std::sin(u))),static_cast<float>(i)/major,static_cast<float>(j)/minor));
                }
                for(int i=0;i<major;i++) for(int j=0;j<minor;j++) {
                    uint32_t a=i*(minor+1)+j,b=a+minor+1;
                    mesh.addTriangle(a,b,a+1); mesh.addTriangle(a+1,b,b+1);
                }
                break;
            }
            case 6: mesh = nova::PrimitiveBuilder::createCapsule(std::min(64, density)); break;
            case 7: mesh = nova::PrimitiveBuilder::createWedge(); break;
        }
        if (!mesh.isValid()) return 0;
        auto sculpt = std::make_unique<nova::SculptMesh>();
        const auto& sourceVertices = mesh.getVertices();
        sculpt->positions.reserve(sourceVertices.size());
        sculpt->normals.reserve(sourceVertices.size());
        for (const auto& vertex : sourceVertices) {
            sculpt->positions.push_back(vertex.position);
            sculpt->normals.push_back(vertex.normal);
        }
        sculpt->indices = mesh.getIndices();
        sculpt->mask.assign(sculpt->positions.size(), 0.0f);
        sculpt->buildAdjacency();
        sculpt->buildChunks();
        sculpt->buildBVH();
        clearQueuedSculptJobs();
        std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
        gSculptMesh = std::move(sculpt);
        gSculptMeshId = 0;
        gSculptMeshDirty.store(false, std::memory_order_release);
        gSculptMaskDirty.store(false, std::memory_order_release);
    }
    if (!mesh.isValid()) return 0;
    recordUndo(true);
    nova::Transform transform;
    // Place new sculpt primitives at the Blender-style world origin.
    transform.position = nova::Vec3(0.0f, 0.0f, 0.0f);
    const nova::Color color(0.68f, 0.72f, 0.80f, 1.0f);
    const uint32_t id = gScene.addObject(
        std::string("Sculpt ") + (shape == 0 ? "Sphere" : shape == 1 ? "Plane" : shape == 2 ? "Cube" : shape == 3 ? "Cylinder" : shape == 4 ? "Cone" : shape == 5 ? "Torus" : shape == 6 ? "Capsule" : shape == 7 ? "Wedge" : "Rounded Sphere"),
        shape == 1 ? nova::PrimitiveType::Plane : shape == 3 ? nova::PrimitiveType::Cylinder : shape == 6 ? nova::PrimitiveType::Capsule : shape == 0 || shape == 8 ? nova::PrimitiveType::Sphere : nova::PrimitiveType::Cube,
        transform, color);
    if (!gRenderer.uploadMesh(id, mesh)) {
        gScene.removeObject(id);
        return 0;
    }
    gCustomMeshes[id] = std::move(mesh);
    {
        std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
        gSculptMeshId=id;
        if(gSculptMesh) gSculptMasks[id]=gSculptMesh->mask;
        else gSculptMasks[id]=std::vector<float>(gCustomMeshes[id].vertexCount(),0.0f);
        gSculptMeshDirty.store(false,std::memory_order_release);
        gSculptMaskDirty.store(false,std::memory_order_release);
    }
    if (nova::SceneObject* object = gScene.find(id)) {
        object->material.baseColor = nova::Vec3(0.68f, 0.72f, 0.80f);
        object->material.roughness = 0.72f;
        object->material.metallic = 0.0f;
    }
    gScene.select(id);
    return static_cast<jint>(id);
}


JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeEnterSculptMode(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return 0;
    gRenderer.setSculptCursor(false, nova::Vec3(), nova::Vec3(0,1,0), 0.18f);
    gRenderer.releaseAllMeshes();
    gScene.clear();
    gCustomMeshes.clear();
    gSculptMasks.clear();
    gGLBAssets.clear();
    clearQueuedSculptJobs();
    { std::lock_guard<std::mutex> dataLock(gSculptDataMutex); gSculptMesh.reset(); }
    gSculptMeshDirty.store(false,std::memory_order_release);
    gSculptMaskDirty.store(false,std::memory_order_release);
    gSculptStrokeActive = false;
    gHasPreviousSculptHit = false;
    gSculptMode = true;
    gFaceSetPaintMode=false;
    gActiveFaceSet=1;

    { std::lock_guard<std::mutex> dataLock(gSculptDataMutex); gSculptMesh.reset(new nova::SculptMesh(nova::SculptMesh::cubeSphere(64, 1.0f))); }
    nova::Mesh renderMesh;
    { std::lock_guard<std::mutex> dataLock(gSculptDataMutex); if (!gSculptMesh->toMesh(renderMesh)) { gSculptMesh.reset(); return 0; }
    gSculptMesh->uploadChunks(); }

    nova::Transform transform;
    transform.position = nova::Vec3(0.0f, 1.8f, 0.0f);
    gSculptMeshId = gScene.addObject("Sculpt Sphere", nova::PrimitiveType::Sphere,
        transform, nova::Color(0.68f, 0.72f, 0.80f, 1.0f));
    if (!gRenderer.uploadMesh(gSculptMeshId, renderMesh)) {
        gScene.clear(); gSculptMesh.reset(); gSculptMeshId = 0; return 0;
    }
    gCustomMeshes[gSculptMeshId] = std::move(renderMesh);
    gSculptMasks[gSculptMeshId].assign(gSculptMesh->positions.size(), 0.0f);
    if (nova::SceneObject* object = gScene.find(gSculptMeshId)) {
        object->material.baseColor = nova::Vec3(0.68f,0.72f,0.80f);
        object->material.roughness = 0.72f;
        object->material.metallic = 0.0f;
        object->castsShadow = true;
    }
    gScene.select(gSculptMeshId);
    gCamera.position = nova::Vec3(0.0f, 1.8f, 4.2f);
    setCameraDirection(nova::Vec3(0.0f, 0.0f, -1.0f));
    RendererSettings settings = gRenderer.getSettings();
    settings.showGrid = false;
    settings.showBounds = false;
    settings.showSky = true;
    settings.showShadows = true;
    settings.showSelectionOutline = false;
    gRenderer.setSettings(settings);
    return static_cast<jint>(gSculptMeshId);
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeUpdateSculptCursor(
    JNIEnv*, jclass, jfloat screenX, jfloat screenY, jfloat radiusValue, jboolean active
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if(!gInitialized||!gSculptMode||!active||gSculptMeshId==0) {
        gRenderer.setSculptCursor(false,nova::Vec3(),nova::Vec3(0,1,0),0.18f);return;
    }
    nova::Vec3 ray;
    if(!makeScreenRay((float)screenX,(float)screenY,ray)) {
        gRenderer.setSculptCursor(false,nova::Vec3(),nova::Vec3(0,1,0),0.18f);return;
    }
    const nova::SceneObject* object=gScene.find(gSculptMeshId);
    if(!object)return;
    std::unique_lock<std::mutex> dataLock(gSculptDataMutex,std::try_to_lock);
    if(!dataLock.owns_lock()||!gSculptMesh)return;
    nova::Vec3 localOrigin=worldToSculptLocalPoint(gCamera.position,object->transform);
    nova::Vec3 localRay=nova::normalize(worldToSculptLocalVector(ray,object->transform));
    nova::SculptMesh::Hit hit=gSculptMesh->raycast(localOrigin,localRay);
    if(!hit.found) {
        gRenderer.setSculptCursor(false,nova::Vec3(),nova::Vec3(0,1,0),0.18f);return;
    }
    gRenderer.setSculptCursor(true,sculptLocalToWorldPoint(hit.point,object->transform),
        sculptLocalToWorldNormal(hit.normal,object->transform),
        std::clamp((float)radiusValue,0.02f,8.0f));
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeExportSelectedObj(
    JNIEnv* env, jclass, jstring pathValue
) {
    if (!pathValue) return JNI_FALSE;
    const char* raw = env->GetStringUTFChars(pathValue, nullptr);
    if (!raw) return JNI_FALSE;
    const std::string path(raw);
    env->ReleaseStringUTFChars(pathValue, raw);
    std::lock_guard<std::mutex> lock(engineMutex);
    const uint32_t id = gScene.selectedId();
    auto found = gCustomMeshes.find(id);
    if (!gInitialized || found == gCustomMeshes.end()) return JNI_FALSE;
    std::ofstream out(path);
    if (!out) return JNI_FALSE;
    const auto& vertices = found->second.getVertices();
    const auto& indices = found->second.getIndices();
    out << "# Novaingine sculpt export\n";
    for (const auto& v : vertices) out << "v " << v.position.x << " " << v.position.y << " " << v.position.z << "\n";
    for (const auto& v : vertices) out << "vt " << v.u << " " << v.v << "\n";
    for (const auto& v : vertices) out << "vn " << v.normal.x << " " << v.normal.y << " " << v.normal.z << "\n";
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const uint32_t a = indices[i] + 1, b = indices[i + 1] + 1, c = indices[i + 2] + 1;
        out << "f " << a << "/" << a << "/" << a << " "
            << b << "/" << b << "/" << b << " "
            << c << "/" << c << "/" << c << "\n";
    }
    return out.good() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetManualSculptWorkspace(JNIEnv*, jclass, jboolean enabled) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return;

    const bool entering = enabled == JNI_TRUE;
    if (entering == gManualSculptWorkspaceActive) return;

    RendererSettings settings = gRenderer.getSettings();
    if (entering) {
        // Blender-like sculpt viewport: neutral charcoal world, visible floor grid,
        // and no arena environment or decorative scene props.
        settings.showSky = false;
        settings.showGrid = true;
        settings.showBounds = false;
        settings.showShadows = false;
        gSculptWorkspaceVisibility.clear();
        gSculptWorkspaceVisibility.reserve(gScene.objectCount());
        for (nova::SceneObject& object : gScene.getObjects()) {
            gSculptWorkspaceVisibility.emplace_back(object.id, object.visible);
            // Keep an already active sculpt target visible, but hide every arena
            // prop, wall, floor mesh and other scene object behind the workspace.
            if (object.id != gSculptMeshId) object.visible = false;
        }
        const RendererSettings previousSettings = gRenderer.getSettings();
        gSculptWorkspacePreviousShowGrid = previousSettings.showGrid;
        gSculptWorkspacePreviousShowBounds = previousSettings.showBounds;
        gSculptWorkspacePreviousShowSky = previousSettings.showSky;
        gSculptWorkspacePreviousShowShadows = previousSettings.showShadows;
        gRenderer.setSettings(settings);
        gManualSculptWorkspaceActive = true;
    } else {
        for (const auto& saved : gSculptWorkspaceVisibility) {
            if (nova::SceneObject* object = gScene.find(saved.first)) {
                object->visible = saved.second;
            }
        }
        gSculptWorkspaceVisibility.clear();
        settings.showGrid = gSculptWorkspacePreviousShowGrid;
        settings.showBounds = gSculptWorkspacePreviousShowBounds;
        settings.showSky = gSculptWorkspacePreviousShowSky;
        settings.showShadows = gSculptWorkspacePreviousShowShadows;
        gRenderer.setSettings(settings);
        gManualSculptWorkspaceActive = false;
    }
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetSculptMode(JNIEnv*, jclass, jboolean enabled) {
    std::lock_guard<std::mutex> lock(engineMutex);
    gSculptMode = enabled == JNI_TRUE;
    if (!gSculptMode && gSculptStrokeActive) {
        gSculptStrokeActive=false;gHasPreviousSculptHit=false;
        enqueueSculptJob(SculptDabJob{nova::Vec3(),nova::Vec3(),nova::Vec3(),nova::SculptMesh::Brush{},false,true});
    }
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeBeginSculptStroke(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized || !gSculptMode) return;
    const uint32_t id=gScene.selectedId();
    if(id==0||id!=gSculptMeshId||gCustomMeshes.find(id)==gCustomMeshes.end()||!gSculptMesh)return;

    // Finish the previous stroke before capturing this stroke's undo baseline.
    // The scene mesh is a cached copy, so synchronize it from the CPU-authoritative
    // SculptMesh before recording an undo snapshot.
    waitForSculptJobs();
    if (!syncSculptMeshToScene(id)) return;
    {
        std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
        if (!gSculptMesh) return;
        gSculptMesh->beginStroke();
    }
    recordUndo(true);
    gSculptStrokeActive=true;
    gHasPreviousSculptHit=false;
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSculptAtScreen(
    JNIEnv*, jclass, jfloat screenX, jfloat screenY,
    jfloat radiusValue, jfloat strengthValue, jint brushValue,
    jfloat falloffValue, jint symmetryAxisValue, jboolean subtractValue,
    jfloat pressureValue, jfloat spacingValue, jfloat stabilizationValue,
    jboolean frontFacesOnlyValue, jint radialCountValue
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if(!gInitialized||!gSculptMode||!gSculptStrokeActive)return 0;
    const uint32_t id=gScene.selectedId();
    nova::SceneObject* object=gScene.find(id);
    if(!object||id!=gSculptMeshId||!gSculptMesh)return -1;
    nova::Vec3 ray;
    if(!makeScreenRay(screenX,screenY,ray)){gHasPreviousSculptHit=false;gRenderer.setSculptCursor(false,nova::Vec3(),nova::Vec3(0,1,0),0.18f);return 0;}
    const nova::Vec3 localOrigin=worldToSculptLocalPoint(gCamera.position,object->transform);
    const nova::Vec3 localRay=nova::normalize(worldToSculptLocalVector(ray,object->transform));
    if(nova::length(localRay)<0.0001f)return 0;
    nova::SculptMesh::Hit hit;
    {
        std::unique_lock<std::mutex> dataLock(gSculptDataMutex,std::try_to_lock);
        if(!dataLock.owns_lock())return 0;
        hit=gSculptMesh->raycast(localOrigin,localRay);
    }
    if(!hit.found){gHasPreviousSculptHit=false;gRenderer.setSculptCursor(false,nova::Vec3(),nova::Vec3(0,1,0),0.18f);return 0;}
    if (frontFacesOnlyValue == JNI_TRUE && nova::dot(hit.normal, localRay) >= -0.0001f) {
        gHasPreviousSculptHit = false;
        gRenderer.setSculptCursor(false, nova::Vec3(), nova::Vec3(0,1,0), 0.18f);
        return 0;
    }
    const float stabilization = std::clamp(static_cast<float>(stabilizationValue), 0.0f, 0.9f);
    if (gHasPreviousSculptHit && stabilization > 0.0f) {
        const float follow = 1.0f - stabilization * 0.85f;
        hit.point = gPreviousSculptHit + (hit.point - gPreviousSculptHit) * follow;
        hit.normal = nova::normalize(gPreviousSculptNormal * (1.0f - follow) + hit.normal * follow);
    }
    nova::SculptMesh::Brush brush;
    brush.radius=std::clamp(sculptLocalRadius((float)radiusValue,object->transform),0.02f,8.0f);
    brush.strength=std::clamp((float)strengthValue,0.0f,1.0f);
    brush.hardness=std::clamp((float)falloffValue,0.0f,1.0f);
    brush.pressure=std::clamp((float)pressureValue,0.0f,1.0f);
    brush.type=std::clamp((int)brushValue,0,24);
    brush.symmetryAxis=std::clamp((int)symmetryAxisValue,-1,2);
    brush.radialCount=std::clamp((int)radialCountValue,1,12);
    brush.subtract=subtractValue==JNI_TRUE;
    brush.dynamicTopology=gDynamicTopologyEnabled;
    brush.dynamicTopologyDetail=gDynamicTopologyDetail;

    if(gFaceSetPaintMode){
        bool painted=false;
        {
            std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
            if(gSculptMesh)painted=gSculptMesh->paintFaceSet(hit.triangle,hit.point,brush.radius,gActiveFaceSet);
        }
        if(painted)gSculptMeshDirty.store(true,std::memory_order_release);
        gPreviousSculptHit=hit.point;gPreviousSculptNormal=hit.normal;gHasPreviousSculptHit=true;
        gRenderer.setSculptCursor(true,sculptLocalToWorldPoint(hit.point,object->transform),
            sculptLocalToWorldNormal(hit.normal,object->transform),(float)radiusValue);
        return painted?1:0;
    }

    if(!gHasPreviousSculptHit) {
        enqueueSculptJob(SculptDabJob{hit.point,hit.normal,nova::Vec3(),brush,false,false});
    } else {
        nova::Vec3 segment=hit.point-gPreviousSculptHit;
        nova::Vec3 view=ray;
        segment=segment-view*nova::dot(segment,view);
        float distance=nova::length(hit.point-gPreviousSculptHit);
        const float spacingFactor = std::clamp(static_cast<float>(spacingValue), 0.05f, 1.0f);
        const float spacing = std::max(0.002f, brush.radius * spacingFactor);
        int steps=std::clamp((int)std::ceil(distance/spacing),1,512);
        nova::Vec3 previous=gPreviousSculptHit;
        nova::Vec3 previousNormal=gPreviousSculptNormal;
        for(int step=1;step<=steps;step++) {
            float t=(float)step/(float)steps;
            nova::Vec3 point=previous+(hit.point-previous)*t;
            nova::Vec3 normal=nova::normalize(previousNormal+(hit.normal-previousNormal)*t);
            enqueueSculptJob(SculptDabJob{point,normal,segment/(float)steps,brush,false,false});
        }
    }
    gPreviousSculptHit=hit.point;
    gPreviousSculptNormal=hit.normal;
    gHasPreviousSculptHit=true;
    gRenderer.setSculptCursor(true,sculptLocalToWorldPoint(hit.point,object->transform),sculptLocalToWorldNormal(hit.normal,object->transform),(float)radiusValue);
    return 1;
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeEndSculptStroke(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if(!gInitialized||!gSculptStrokeActive)return;
    gSculptStrokeActive=false;
    gHasPreviousSculptHit=false;
    enqueueSculptJob(SculptDabJob{nova::Vec3(),nova::Vec3(),nova::Vec3(),nova::SculptMesh::Brush{},false,true});
}
JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSculptSelectedMesh(
    JNIEnv*, jclass, jfloat cxValue, jfloat cyValue, jfloat czValue,
    jfloat radiusValue, jfloat strengthValue, jint modeValue, jboolean symmetryValue
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return 0;
    const uint32_t id = gScene.selectedId();
    auto found = gCustomMeshes.find(id);
    if (id == 0 || found == gCustomMeshes.end()) return -1;
    const float cx = std::clamp(static_cast<float>(cxValue), -1000.0f, 1000.0f);
    const float cy = std::clamp(static_cast<float>(cyValue), -1000.0f, 1000.0f);
    const float cz = std::clamp(static_cast<float>(czValue), -1000.0f, 1000.0f);
    const float radius = std::clamp(static_cast<float>(radiusValue), 0.01f, 100.0f);
    const float strength = std::clamp(static_cast<float>(strengthValue), 0.001f, 2.0f);
    const int mode = std::clamp(static_cast<int>(modeValue), 0, 3);
    const bool symmetry = symmetryValue == JNI_TRUE;
    const nova::Mesh& source = found->second;
    std::vector<nova::Vertex> vertices = source.getVertices();
    const std::vector<uint32_t>& indices = source.getIndices();
    std::vector<nova::Vec3> neighborSums;
    std::vector<uint32_t> neighborCounts;
    if (mode == 1) {
        neighborSums.resize(vertices.size());
        neighborCounts.resize(vertices.size(), 0);
        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            const uint32_t a = indices[i], b = indices[i + 1], d = indices[i + 2];
            if (a >= vertices.size() || b >= vertices.size() || d >= vertices.size()) continue;
            neighborSums[a] = neighborSums[a] + vertices[b].position + vertices[d].position;
            neighborSums[b] = neighborSums[b] + vertices[a].position + vertices[d].position;
            neighborSums[d] = neighborSums[d] + vertices[a].position + vertices[b].position;
            neighborCounts[a] += 2; neighborCounts[b] += 2; neighborCounts[d] += 2;
        }
    }
    bool changed = false;
    const nova::Vec3 center(cx, cy, cz);
    for (size_t vi = 0; vi < vertices.size(); ++vi) {
        nova::Vertex& vertex = vertices[vi];
        const nova::Vec3 p = vertex.position;
        const nova::Vec3 mirrored(-p.x, p.y, p.z);
        const float primaryDistance = nova::length(p - center);
        const float mirroredDistance = symmetry ? nova::length(mirrored - center) : 1.0e9f;
        const bool useMirror = mirroredDistance < primaryDistance;
        const float distance = std::min(primaryDistance, mirroredDistance);
        if (distance > radius) continue;
        const float t = 1.0f - distance / radius;
        const float falloff = t * t * (3.0f - 2.0f * t);
        nova::Vec3 next = p;
        if (mode == 0 || mode == 3) {
            nova::Vec3 normal = vertex.normal;
            if (useMirror) normal.x = -normal.x;
            next = p + normal * (strength * falloff);
        } else if (mode == 1 && neighborCounts[vi] > 0) {
            const nova::Vec3 average = neighborSums[vi] * (1.0f / static_cast<float>(neighborCounts[vi]));
            next = p + (average - p) * std::min(1.0f, strength * falloff);
        } else if (mode == 2) {
            next.y += (cy - p.y) * std::min(1.0f, strength * falloff);
        }
        if (nova::length(next - p) > 0.000001f) { vertex.position = next; changed = true; }
    }
    if (!changed) return 0;
    recordUndo(true);
    nova::Mesh sculpted(std::move(vertices), indices);
    sculpted.recalculateNormals();
    if (!gRenderer.uploadMesh(id, sculpted)) return 0;
    found->second = std::move(sculpted);
    return 1;
}
JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeAISculptSelectedMesh(
    JNIEnv*, jclass, jfloat cxValue, jfloat cyValue, jfloat czValue,
    jfloat radiusValue, jfloat strengthValue, jint brushValue,
    jfloat falloffValue, jboolean symmetryValue,
    jfloat dragXValue, jfloat dragYValue, jfloat dragZValue
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return -2;
    const uint32_t id = gScene.selectedId();
    auto found = gCustomMeshes.find(id);
    if (id == 0 || found == gCustomMeshes.end()) return -1;

    const nova::Vec3 center(
        std::clamp(static_cast<float>(cxValue), -1000.0f, 1000.0f),
        std::clamp(static_cast<float>(cyValue), -1000.0f, 1000.0f),
        std::clamp(static_cast<float>(czValue), -1000.0f, 1000.0f));
    const float radius = std::clamp(static_cast<float>(radiusValue), 0.01f, 3.0f);
    const float strength = std::clamp(static_cast<float>(strengthValue), 0.001f, 0.5f);
    const float falloff = std::clamp(static_cast<float>(falloffValue), 0.0f, 1.0f);
    const int brushIndex = std::clamp(static_cast<int>(brushValue), 0, 7);
    const nova::Vec3 drag(
        std::clamp(static_cast<float>(dragXValue), -2.0f, 2.0f),
        std::clamp(static_cast<float>(dragYValue), -2.0f, 2.0f),
        std::clamp(static_cast<float>(dragZValue), -2.0f, 2.0f));

    nova::Mesh edited = found->second;
    std::vector<float> masks = gSculptMasks[id];
    const bool changed = nova::MeshSculptor::apply(
        edited, masks, center, drag, radius, strength,
        static_cast<nova::SculptBrush>(brushIndex), falloff,
        symmetryValue == JNI_TRUE);
    if (!changed) return 0;

    recordUndo(true);
    if (!gRenderer.uploadMesh(id, edited)) return -3;
    found->second = std::move(edited);
    gSculptMasks[id] = std::move(masks);
    return 1;
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeAISculptStroke(
    JNIEnv* env, jclass, jfloatArray pointArray,
    jfloat radiusValue, jfloat strengthValue, jint brushValue,
    jfloat hardnessValue, jint symmetryAxisValue, jboolean subtractValue,
    jfloat pressureValue, jfloat dragXValue, jfloat dragYValue, jfloat dragZValue
) {
    if(!pointArray)return -5;
    const jsize length=env->GetArrayLength(pointArray);
    if(length<3||length>192||length%3!=0)return -5;
    std::vector<jfloat> values(static_cast<size_t>(length));
    env->GetFloatArrayRegion(pointArray,0,length,values.data());
    if(env->ExceptionCheck()){env->ExceptionClear();return -5;}
    for(float value:values)if(!std::isfinite(value)||std::fabs(value)>1000.0f)return -5;

    std::lock_guard<std::mutex> engineLock(engineMutex);
    if(!gInitialized)return -2;
    const uint32_t id=gScene.selectedId();
    if(id==0||id!=gSculptMeshId||gCustomMeshes.find(id)==gCustomMeshes.end())return -1;
    {
        std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
        if(!gSculptMesh)return -4;
    }
    nova::SculptMesh::Brush brush;
    brush.radius=std::clamp(static_cast<float>(radiusValue),0.02f,3.0f);
    brush.strength=std::clamp(static_cast<float>(strengthValue),0.0f,1.0f);
    brush.hardness=std::clamp(static_cast<float>(hardnessValue),0.0f,1.0f);
    brush.pressure=std::clamp(static_cast<float>(pressureValue),0.0f,1.0f);
    brush.type=std::clamp(static_cast<int>(brushValue),0,24);
    brush.symmetryAxis=std::clamp(static_cast<int>(symmetryAxisValue),-1,2);
    brush.subtract=subtractValue==JNI_TRUE;
    const size_t pointCount=static_cast<size_t>(length/3);
    const nova::Vec3 drag(
        std::clamp(static_cast<float>(dragXValue),-2.0f,2.0f),
        std::clamp(static_cast<float>(dragYValue),-2.0f,2.0f),
        std::clamp(static_cast<float>(dragZValue),-2.0f,2.0f));
    auto pointAt=[&](size_t i){return nova::Vec3(values[i*3],values[i*3+1],values[i*3+2]);};

    const float spacing=std::max(0.005f,brush.radius*0.25f);
    size_t estimatedDabs=1;
    if(pointCount>1) {
        for(size_t i=0;i+1<pointCount;i++) {
            float distance=nova::length(pointAt(i+1)-pointAt(i));
            estimatedDabs+=(size_t)std::max(1,(int)std::ceil(distance/spacing));
            if(estimatedDabs>240)return -6;
        }
    }
    // Store an undo snapshot for each AI-authored sculpt stroke before it is queued.
    recordUndo(true);
    startSculptWorker();
    enqueueSculptJob(SculptDabJob{nova::Vec3(),nova::Vec3(),nova::Vec3(),brush,true,false});
    int dabCount=0;
    const nova::Vec3 up(0.0f,1.0f,0.0f);
    if(pointCount==1&&brush.type==2&&nova::length(drag)>1e-7f) {
        nova::Vec3 start=pointAt(0);
        enqueueSculptJob(SculptDabJob{start,up,nova::Vec3(),brush,false,false});
        enqueueSculptJob(SculptDabJob{start+drag,up,drag,brush,false,false});
        dabCount=2;
    } else if(pointCount==1) {
        enqueueSculptJob(SculptDabJob{pointAt(0),up,drag,brush,false,false});
        dabCount=1;
    } else {
        nova::Vec3 first=pointAt(0);
        enqueueSculptJob(SculptDabJob{first,up,nova::Vec3(),brush,false,false});
        dabCount=1;
        for(size_t segmentIndex=0;segmentIndex+1<pointCount;segmentIndex++) {
            nova::Vec3 a=pointAt(segmentIndex),b=pointAt(segmentIndex+1);
            nova::Vec3 segment=b-a;
            int steps=std::max(1,(int)std::ceil(nova::length(segment)/spacing));
            for(int step=1;step<=steps;step++) {
                float t=(float)step/(float)steps;
                nova::Vec3 center=a+segment*t;
                nova::Vec3 delta=segment*(1.0f/(float)steps);
                enqueueSculptJob(SculptDabJob{center,up,delta,brush,false,false});
                ++dabCount;
            }
        }
    }
    enqueueSculptJob(SculptDabJob{nova::Vec3(),nova::Vec3(),nova::Vec3(),brush,false,true});
    return dabCount;
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeCreateMeshPart(
    JNIEnv* env, jclass, jfloatArray positionArray, jintArray triangleArray,
    jstring nameValue, jfloat x, jfloat y, jfloat z, jfloat red, jfloat green, jfloat blue
) {
    if (!positionArray || !triangleArray) return 0;
    const jsize pc=env->GetArrayLength(positionArray), ic=env->GetArrayLength(triangleArray);
    if(pc<9 || pc>9000 || pc%3 || ic<3 || ic>18000 || ic%3) return 0;
    std::vector<jfloat> p(static_cast<size_t>(pc)); std::vector<jint> ix(static_cast<size_t>(ic));
    env->GetFloatArrayRegion(positionArray,0,pc,p.data()); env->GetIntArrayRegion(triangleArray,0,ic,ix.data());
    if(env->ExceptionCheck()){env->ExceptionClear();return 0;}
    std::string name="AI Mesh Part";
    if(nameValue){const char* raw=env->GetStringUTFChars(nameValue,nullptr);if(raw){name=raw;env->ReleaseStringUTFChars(nameValue,raw);}}
    std::lock_guard<std::mutex> lock(engineMutex); if(!gInitialized)return 0;
    const size_t vc=static_cast<size_t>(pc/3); nova::Mesh mesh; mesh.reserve(vc,static_cast<size_t>(ic));
    for(size_t i=0;i<vc;i++){float a=p[i*3],b=p[i*3+1],c=p[i*3+2];if(!std::isfinite(a)||!std::isfinite(b)||!std::isfinite(c)||std::fabs(a)>20||std::fabs(b)>20||std::fabs(c)>20)return 0;mesh.addVertex(nova::Vertex(nova::Vec3(a,b,c),nova::Vec3(0,1,0),0,0));}
    for(size_t i=0;i<static_cast<size_t>(ic);i+=3){jint a=ix[i],b=ix[i+1],c=ix[i+2];if(a<0||b<0||c<0||static_cast<size_t>(a)>=vc||static_cast<size_t>(b)>=vc||static_cast<size_t>(c)>=vc)return 0;mesh.addTriangle(static_cast<uint32_t>(a),static_cast<uint32_t>(b),static_cast<uint32_t>(c));}
    if(!mesh.isValid())return 0; mesh.recalculateNormals(); recordUndo(true);
    nova::Transform transform; transform.position=nova::Vec3(x,y,z);
    const nova::Color color(std::clamp(red,0.0f,1.0f),std::clamp(green,0.0f,1.0f),std::clamp(blue,0.0f,1.0f),1.0f);
    const uint32_t id=gScene.addObject(name,nova::PrimitiveType::Cube,transform,color);
    if(!gRenderer.uploadMesh(id,mesh)){gScene.removeObject(id);return 0;}
    gCustomMeshes[id]=mesh; gSculptMasks[id]=std::vector<float>(mesh.vertexCount(),0.0f);
    if(nova::SceneObject* object=gScene.find(id)){object->material.baseColor=nova::Vec3(color.r,color.g,color.b);object->material.roughness=0.58f;object->material.metallic=0.0f;}
    gScene.select(id); return static_cast<jint>(id);
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeAddPrimitive(
    JNIEnv* env, jclass, jint primitiveValue, jstring nameValue,
    jfloat x, jfloat y, jfloat z, jfloat sx, jfloat sy, jfloat sz,
    jfloat red, jfloat green, jfloat blue
) {
    const char* rawName = nameValue ? env->GetStringUTFChars(nameValue, nullptr) : nullptr;
    const std::string objectName = rawName ? rawName : "AI Object";
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) {
        if (rawName) env->ReleaseStringUTFChars(nameValue, rawName);
        return 0;
    }
    const int primitiveIndex = std::clamp(static_cast<int>(primitiveValue), 0, 5);
    const nova::PrimitiveType primitive = static_cast<nova::PrimitiveType>(primitiveIndex);
    recordUndo();
    nova::Transform transform;
    transform.position = nova::Vec3(x, y, z);
    transform.scale = nova::Vec3(
        std::max(0.01f, std::fabs(sx)),
        std::max(0.01f, std::fabs(sy)),
        std::max(0.01f, std::fabs(sz))
    );
    const nova::Color color(
        std::clamp(static_cast<float>(red), 0.0f, 1.0f),
        std::clamp(static_cast<float>(green), 0.0f, 1.0f),
        std::clamp(static_cast<float>(blue), 0.0f, 1.0f),
        1.0f
    );
    const uint32_t id = gScene.addObject(objectName, primitive, transform, color);
    if (nova::SceneObject* object = gScene.find(id)) {
        object->material.baseColor = nova::Vec3(color.r, color.g, color.b);
        object->material.roughness = 0.72f;
        object->material.metallic = 0.0f;
    }
    gRenderer.releaseAllMeshes();
    if (rawName) env->ReleaseStringUTFChars(nameValue, rawName);
    return static_cast<jint>(id);
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativePaintFoliage(
    JNIEnv*, jclass, jfloat centerXValue, jfloat centerZValue,
    jfloat radiusValue, jint countValue, jint kindValue
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return 0;

    const float centerX = static_cast<float>(centerXValue);
    const float centerZ = static_cast<float>(centerZValue);
    const float radius = std::clamp(static_cast<float>(radiusValue), 1.0f, 30.0f);
    const int count = std::clamp(static_cast<int>(countValue), 1, 60);
    const int kind = std::clamp(static_cast<int>(kindValue), 0, 1);

    size_t existing = 0;
    for (const nova::SceneObject& object : gScene.getObjects()) {
        if (object.name.rfind("Foliage ", 0) == 0) ++existing;
    }
    if (existing >= 240) return 0;
    const int objectsPerPlant = kind == 0 ? 2 : 1;
    const int accepted = std::min(
        count, static_cast<int>((240 - existing) / objectsPerPlant)
    );
    if (accepted <= 0) return 0;

    recordUndo();
    uint32_t seed = static_cast<uint32_t>(
        std::fabs(centerX * 173.0f + centerZ * 997.0f) * 1000.0f
    ) + static_cast<uint32_t>(gScene.objectCount() * 7919u) + 0x9e3779b9u;
    auto random01 = [&seed]() -> float {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>((seed >> 8) & 0x00ffffffu) / 16777215.0f;
    };

    for (int i = 0; i < accepted; ++i) {
        const float angle = random01() * 6.28318530718f;
        const float distance = std::sqrt(random01()) * radius;
        const float x = centerX + std::cos(angle) * distance;
        const float z = centerZ + std::sin(angle) * distance;

        nova::Transform stemTransform;
        stemTransform.position = nova::Vec3(x, kind == 0 ? 0.58f : 0.38f, z);
        stemTransform.scale = kind == 0
            ? nova::Vec3(0.13f, 0.58f, 0.13f)
            : nova::Vec3(0.48f, 0.34f, 0.48f);
        const nova::Color stemColor = kind == 0
            ? nova::Color(0.27f, 0.13f, 0.055f, 1.0f)
            : nova::Color(0.12f, 0.34f, 0.075f, 1.0f);
        const uint32_t stemId = gScene.addObject(
            "Foliage " + std::string(kind == 0 ? "Tree Trunk " : "Bush ") + std::to_string(i + 1),
            kind == 0 ? nova::PrimitiveType::Cylinder : nova::PrimitiveType::Sphere,
            stemTransform, stemColor
        );
        if (nova::SceneObject* stem = gScene.find(stemId)) {
            stem->material.baseColor = nova::Vec3(stemColor.r, stemColor.g, stemColor.b);
            stem->material.roughness = 0.92f;
            stem->material.metallic = 0.0f;
        }

        if (kind == 0) {
            nova::Transform crownTransform;
            crownTransform.position = nova::Vec3(x, 1.62f + random01() * 0.22f, z);
            const float size = 0.58f + random01() * 0.28f;
            crownTransform.scale = nova::Vec3(size, size * 1.12f, size);
            const float green = 0.30f + random01() * 0.16f;
            const nova::Color leaves(0.10f, green, 0.075f, 1.0f);
            const uint32_t crownId = gScene.addObject(
                "Foliage Tree Canopy " + std::to_string(i + 1),
                nova::PrimitiveType::Sphere, crownTransform, leaves
            );
            if (nova::SceneObject* canopy = gScene.find(crownId)) {
                canopy->material.baseColor = nova::Vec3(leaves.r, leaves.g, leaves.b);
                canopy->material.roughness = 0.88f;
                canopy->material.metallic = 0.0f;
            }
        }
    }

    gScene.deselect();
    gRenderer.releaseAllMeshes();
    return static_cast<jint>(accepted);
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeClearFoliage(
    JNIEnv*, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return 0;

    std::vector<uint32_t> removeIds;
    for (const nova::SceneObject& object : gScene.getObjects()) {
        if (object.name.rfind("Foliage ", 0) == 0) removeIds.push_back(object.id);
    }
    if (removeIds.empty()) return 0;

    recordUndo();
    for (uint32_t id : removeIds) gScene.removeObject(id);
    gRenderer.releaseAllMeshes();
    return static_cast<jint>(removeIds.size());
}


JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeCreateTerrain(
    JNIEnv*, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return JNI_FALSE;

    recordUndo();
    std::vector<uint32_t> oldTerrain;
    for (const nova::SceneObject& object : gScene.getObjects()) {
        if (object.name.rfind("Terrain Tile ", 0) == 0) {
            oldTerrain.push_back(object.id);
        }
    }
    for (uint32_t id : oldTerrain) gScene.removeObject(id);

    const nova::Color grass(0.25f, 0.42f, 0.17f, 1.0f);
    for (int z = -5; z <= 5; ++z) {
        for (int x = -5; x <= 5; ++x) {
            const float height = 0.15f;
            nova::Transform transform;
            transform.position = nova::Vec3(
                static_cast<float>(x),
                -0.08f + height * 0.5f,
                -4.0f + static_cast<float>(z)
            );
            transform.scale = nova::Vec3(0.96f, height, 0.96f);
            uint32_t id = gScene.addObject(
                "Terrain Tile " + std::to_string(x) + " " + std::to_string(z),
                nova::PrimitiveType::Cube,
                transform,
                grass
            );
            nova::SceneObject* tile = gScene.find(id);
            if (tile) {
                tile->material.baseColor = nova::Vec3(grass.r, grass.g, grass.b);
                tile->material.roughness = 0.96f;
                tile->material.metallic = 0.0f;
            }
        }
    }
    gScene.deselect();
    gRenderer.releaseAllMeshes();
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSculptTerrain(
    JNIEnv*, jclass, jfloat centerXValue, jfloat centerZValue,
    jfloat radiusValue, jfloat strengthValue, jint modeValue
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return JNI_FALSE;

    const float centerX = static_cast<float>(centerXValue);
    const float centerZ = static_cast<float>(centerZValue);
    const float radius = std::clamp(static_cast<float>(radiusValue), 0.5f, 8.0f);
    const float strength = std::clamp(static_cast<float>(strengthValue), 0.02f, 1.5f);
    const int mode = std::clamp(static_cast<int>(modeValue), 0, 3);

    std::vector<nova::SceneObject*> tiles;
    for (nova::SceneObject& object : gScene.getObjects()) {
        if (object.name.rfind("Terrain Tile ", 0) == 0) tiles.push_back(&object);
    }
    if (tiles.empty()) return JNI_FALSE;

    const SceneSnapshot beforeSculpt = captureScene();
    std::vector<float> oldHeights;
    oldHeights.reserve(tiles.size());
    for (const nova::SceneObject* tile : tiles) {
        oldHeights.push_back(tile->transform.scale.y);
    }

    bool changed = false;
    for (size_t i = 0; i < tiles.size(); ++i) {
        nova::SceneObject& tile = *tiles[i];
        const float dx = tile.transform.position.x - centerX;
        const float dz = tile.transform.position.z - centerZ;
        const float distance = std::sqrt(dx * dx + dz * dz);
        if (distance > radius) continue;

        const float falloff = 1.0f - distance / radius;
        const float smoothFalloff = falloff * falloff * (3.0f - 2.0f * falloff);
        float height = oldHeights[i];

        if (mode == 0) {
            height += strength * smoothFalloff;
        } else if (mode == 1) {
            height -= strength * smoothFalloff;
        } else if (mode == 2) {
            float sum = 0.0f;
            int count = 0;
            for (size_t j = 0; j < tiles.size(); ++j) {
                const float nx = tiles[j]->transform.position.x - tile.transform.position.x;
                const float nz = tiles[j]->transform.position.z - tile.transform.position.z;
                if (nx * nx + nz * nz <= 2.1f) {
                    sum += oldHeights[j];
                    ++count;
                }
            }
            if (count > 0) {
                const float average = sum / static_cast<float>(count);
                height += (average - height) * std::clamp(strength, 0.0f, 1.0f) * smoothFalloff;
            }
        } else {
            const float targetHeight = 0.75f;
            height += (targetHeight - height) * std::clamp(strength, 0.0f, 1.0f) * smoothFalloff;
        }

        height = std::clamp(height, 0.12f, 4.5f);
        if (std::fabs(height - oldHeights[i]) > 0.0001f) {
            tile.transform.scale.y = height;
            tile.transform.position.y = -0.08f + height * 0.5f;
            changed = true;
        }
    }

    if (changed) {
        gUndoStack.push_back(beforeSculpt);
        if (gUndoStack.size() > MAX_UNDO_STEPS) {
            gUndoStack.erase(gUndoStack.begin());
        }
        gRedoStack.clear();
    }
    return changed ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetFps(
    JNIEnv*,
    jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) {
        return 0;
    }

    return static_cast<jint>(gRenderer.statistics().fps);
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetDrawCalls(
    JNIEnv*,
    jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) {
        return 0;
    }

    return static_cast<jint>(
        gRenderer.statistics().drawCalls
    );
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetTriangles(
    JNIEnv*,
    jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) {
        return 0;
    }

    return static_cast<jint>(
        gRenderer.statistics().triangles
    );
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetVisualScript(
    JNIEnv* env, jclass, jintArray nodeData, jfloatArray nodeValues, jboolean enabled
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return JNI_FALSE;
    if (enabled != JNI_TRUE || !nodeData || !nodeValues) {
        gVisualScript.nodes.clear(); gVisualScript.enabled = false; gVisualScriptStarted = false;
        return JNI_TRUE;
    }
    const jsize dataLength = env->GetArrayLength(nodeData);
    const jsize valueLength = env->GetArrayLength(nodeValues);
    if (dataLength <= 0 || dataLength % 6 != 0 || valueLength != (dataLength / 6) * 6 || dataLength / 6 > 128) return JNI_FALSE;
    std::vector<jint> data(static_cast<size_t>(dataLength));
    std::vector<jfloat> values(static_cast<size_t>(valueLength));
    env->GetIntArrayRegion(nodeData, 0, dataLength, data.data());
    env->GetFloatArrayRegion(nodeValues, 0, valueLength, values.data());
    if (env->ExceptionCheck()) { env->ExceptionClear(); return JNI_FALSE; }
    nova::VisualScript next;
    next.enabled = true; next.runOnBeginPlay = true; next.runOnTick = true;
    next.nodes.reserve(static_cast<size_t>(dataLength / 6));
    for (jsize i = 0; i < dataLength / 6; ++i) {
        const size_t d = static_cast<size_t>(i) * 6;
        const size_t v = static_cast<size_t>(i) * 6;
        if (data[d] <= 0 || data[d + 1] < 0 || data[d + 1] > 8) return JNI_FALSE;
        nova::VisualNode node;
        node.id = static_cast<uint32_t>(data[d]);
        node.type = static_cast<nova::VisualNodeType>(data[d + 1]);
        node.next = static_cast<uint32_t>(std::max(0, data[d + 2]));
        node.trueNext = static_cast<uint32_t>(std::max(0, data[d + 3]));
        node.falseNext = static_cast<uint32_t>(std::max(0, data[d + 4]));
        node.objectId = static_cast<uint32_t>(std::max(0, data[d + 5]));
        node.vectorValue = nova::Vec3(values[v], values[v + 1], values[v + 2]);
        node.value = values[v + 3]; node.compareValue = values[v + 4]; node.condition = values[v + 5] >= 0.5f;
        next.nodes.push_back(node);
    }
    gVisualScript = std::move(next);
    gVisualScriptStarted = false;
    return JNI_TRUE;
}
JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeUndo(
    JNIEnv*, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    return (gInitialized && applyUndo(true)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeRedo(
    JNIEnv*, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    return (gInitialized && applyUndo(false)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeCreateEmptyScene(
    JNIEnv*, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return;
    recordUndo(true);
    gSculptMode = false;
    gSculptStrokeActive = false;
    gHasPreviousSculptHit = false;
    { std::lock_guard<std::mutex> dataLock(gSculptDataMutex); gSculptMesh.reset(); }
    clearQueuedSculptJobs();
    gSculptMeshDirty.store(false, std::memory_order_release);
    gSculptMaskDirty.store(false, std::memory_order_release);
    gSculptMeshId = 0;
    gRenderer.setSculptCursor(false, nova::Vec3(), nova::Vec3(0,1,0), 0.18f);
    gScene.clear();
    gCustomMeshes.clear();
    gSculptMasks.clear();
    gGLBAssets.clear();
    gVisualScript = nova::VisualScript();
    gVisualScriptStarted = false;
    gUndoStack.clear();
    gRedoStack.clear();
    gRenderer.releaseAllMeshes();
    gCamera.reset();
    gPhysicsEnabled = false;
    gVerticalVelocity = 0.0f;
    gPhysicsGrounded = false;
    gJumpWasPressed = false;
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeResetScene(
    JNIEnv*,
    jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);

    if (!gInitialized) {
        return;
    }

    recordUndo(true);
    gSculptMode = false;
    gSculptStrokeActive = false;
    gHasPreviousSculptHit = false;
    { std::lock_guard<std::mutex> dataLock(gSculptDataMutex); gSculptMesh.reset(); }
    clearQueuedSculptJobs();
    gSculptMeshDirty.store(false,std::memory_order_release);
    gSculptMeshId = 0;
    gRenderer.setSculptCursor(false, nova::Vec3(), nova::Vec3(0,1,0), 0.18f);
    nova::SceneFactory::buildDefaultScene(gScene);
    gCustomMeshes.clear();
    gSculptMasks.clear();
    gGLBAssets.clear();
    gRenderer.releaseAllMeshes();
    gCamera.reset();
    gVerticalVelocity = 0.0f;
    gPhysicsGrounded = false;
    gJumpWasPressed = false;

    NOVA_LOG(
        "Scene reset. Objects: %zu",
        gScene.objectCount()
    );
}


JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeModelSelectedMesh(
    JNIEnv*, jclass, jint operationValue, jint elementIndex, jfloat amountValue
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return -2;
    const uint32_t id = gScene.selectedId();
    auto found = gCustomMeshes.find(id);
    if (id == 0 || found == gCustomMeshes.end()) return -1;
    const int operation = std::clamp(static_cast<int>(operationValue), 0, 6);
    const int element = std::clamp(static_cast<int>(elementIndex), 0, 300000);
    const float amount = std::clamp(static_cast<float>(amountValue), 0.001f, 5.0f);
    nova::Mesh edited = found->second;
    bool changed = false;
    switch (operation) {
        case 0: changed = nova::MeshModeling::extrudeFace(edited, static_cast<size_t>(element), amount); break;
        case 1: changed = nova::MeshModeling::insetFace(edited, static_cast<size_t>(element), std::clamp(amount, 0.01f, 0.90f)); break;
        case 2: changed = nova::MeshModeling::bevelEdge(edited, static_cast<size_t>(element), amount); break;
        case 3: changed = nova::MeshModeling::loopCut(edited); break;
        case 4: changed = nova::MeshModeling::subdivide(edited, std::clamp(element, 1, 3)); break;
        case 5: changed = nova::MeshModeling::mergeNearby(edited, amount); break;
        case 6: changed = nova::MeshModeling::knifeTriangle(edited, static_cast<size_t>(element)); break;
    }
    if (!changed || !edited.isValid()) return 0;
    if (edited.vertexCount() > 180000 || edited.triangleCount() > 300000) return -3;
    recordUndo(true);
    if (!gRenderer.uploadMesh(id, edited)) return -4;
    found->second = std::move(edited);
    gSculptMasks[id].resize(found->second.vertexCount(), 0.0f);
    return 1;
}


JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeRefineSculptMesh(
    JNIEnv*, jclass
) {
    std::lock_guard<std::mutex> engineLock(engineMutex);
    if (!gInitialized || !gSculptMode || gSculptMeshId == 0 ||
        gScene.selectedId() != gSculptMeshId || !gSculptMesh) return -1;
    if (gSculptStrokeActive) return -2;
    waitForSculptJobs();
    if (!syncSculptMeshToScene(gSculptMeshId)) return -3;
    recordUndo(true);

    std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
    if (!gSculptMesh) return -4;
    if (!gSculptMesh->subdivideOnce()) return -5;

    nova::Mesh refined;
    if (!gSculptMesh->toMesh(refined) || !refined.isValid()) return -4;
    if (!gRenderer.uploadMesh(gSculptMeshId, refined)) return -6;
    if (!gSculptMesh->uploadChunks()) {
        gSculptMeshDirty.store(true, std::memory_order_release);
        return -7;
    }
    gCustomMeshes[gSculptMeshId] = std::move(refined);
    gSculptMasks[gSculptMeshId] = gSculptMesh->mask;
    gSculptMeshDirty.store(false, std::memory_order_release);
    gSculptMaskDirty.store(false, std::memory_order_release);
    return 1;
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeVoxelRemeshSculptMesh(
    JNIEnv*, jclass, jint resolutionValue
) {
    std::lock_guard<std::mutex> engineLock(engineMutex);
    if (!gInitialized || !gSculptMode || gSculptMeshId == 0 ||
        gScene.selectedId() != gSculptMeshId || !gSculptMesh) return -1;
    if (gSculptStrokeActive) return -2;

    waitForSculptJobs();
    if (!syncSculptMeshToScene(gSculptMeshId)) return -3;
    recordUndo(true);

    std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
    if (!gSculptMesh) return -4;
    const int resolution=std::clamp(static_cast<int>(resolutionValue),24,96);
    bool remeshSucceeded=false;
    try {
        remeshSucceeded=gSculptMesh->voxelRemesh(resolution);
    } catch (...) {
        // Native allocation failures must not escape across the JNI boundary.
        // voxelRemesh builds a temporary mesh, so the active sculpt mesh is intact.
        return -5;
    }
    if (!remeshSucceeded) return -5;

    nova::Mesh remeshed;
    if (!gSculptMesh->toMesh(remeshed) || !remeshed.isValid()) return -6;
    // Store the CPU-authoritative result before GPU uploads. If either upload
    // fails, nativeRender retries from this correct mesh on the next frame.
    gCustomMeshes[gSculptMeshId]=std::move(remeshed);
    gSculptMasks[gSculptMeshId]=gSculptMesh->mask;
    if (!gRenderer.uploadMesh(gSculptMeshId, gCustomMeshes[gSculptMeshId])) {
        gSculptMeshDirty.store(true,std::memory_order_release);
        gSculptMaskDirty.store(true,std::memory_order_release);
        return -7;
    }
    if (!gSculptMesh->uploadChunks()) {
        gSculptMeshDirty.store(true,std::memory_order_release);
        gSculptMaskDirty.store(true,std::memory_order_release);
        return -8;
    }
    gSculptMeshDirty.store(false,std::memory_order_release);
    gSculptMaskDirty.store(false,std::memory_order_release);
    return 1;
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetDynamicTopologyOptions(
    JNIEnv*,jclass,jboolean enabled,jfloat detailValue
){
    std::lock_guard<std::mutex> lock(engineMutex);
    gDynamicTopologyEnabled=enabled==JNI_TRUE;
    gDynamicTopologyDetail=std::clamp(static_cast<float>(detailValue),0.06f,0.75f);
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeAddMultiresLevel(JNIEnv*,jclass){
    std::lock_guard<std::mutex> engineLock(engineMutex);
    if(!gInitialized||!gSculptMode||gSculptMeshId==0||
       gScene.selectedId()!=gSculptMeshId||!gSculptMesh)return -1;
    if(gSculptStrokeActive)return -2;
    waitForSculptJobs();
    if(!syncSculptMeshToScene(gSculptMeshId))return -3;
    recordUndo(true);
    std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
    if(!gSculptMesh->addMultiresLevel())return -4;
    nova::Mesh updated;
    if(!gSculptMesh->toMesh(updated)||!updated.isValid())return -5;
    gCustomMeshes[gSculptMeshId]=std::move(updated);
    gSculptMasks[gSculptMeshId]=gSculptMesh->mask;
    if(!gRenderer.uploadMesh(gSculptMeshId,gCustomMeshes[gSculptMeshId])){
        gSculptMeshDirty.store(true,std::memory_order_release);return -6;
    }
    if(!gSculptMesh->uploadChunks()){
        gSculptMeshDirty.store(true,std::memory_order_release);return -7;
    }
    gSculptMeshDirty.store(false,std::memory_order_release);
    gSculptMaskDirty.store(false,std::memory_order_release);
    return gSculptMesh->activeMultiresLevel;
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetMultiresLevel(JNIEnv*,jclass,jint levelValue){
    std::lock_guard<std::mutex> engineLock(engineMutex);
    if(!gInitialized||!gSculptMode||gSculptMeshId==0||
       gScene.selectedId()!=gSculptMeshId||!gSculptMesh)return -1;
    if(gSculptStrokeActive)return -2;
    waitForSculptJobs();
    if(!syncSculptMeshToScene(gSculptMeshId))return -3;
    recordUndo(true);
    std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
    if(!gSculptMesh->setMultiresLevel(static_cast<int>(levelValue)))return -4;
    nova::Mesh updated;
    if(!gSculptMesh->toMesh(updated)||!updated.isValid())return -5;
    gCustomMeshes[gSculptMeshId]=std::move(updated);
    gSculptMasks[gSculptMeshId]=gSculptMesh->mask;
    if(!gRenderer.uploadMesh(gSculptMeshId,gCustomMeshes[gSculptMeshId])){
        gSculptMeshDirty.store(true,std::memory_order_release);return -6;
    }
    if(!gSculptMesh->uploadChunks()){
        gSculptMeshDirty.store(true,std::memory_order_release);return -7;
    }
    gSculptMeshDirty.store(false,std::memory_order_release);
    gSculptMaskDirty.store(false,std::memory_order_release);
    return gSculptMesh->activeMultiresLevel;
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetMultiresLevel(JNIEnv*,jclass){
    std::lock_guard<std::mutex> engineLock(engineMutex);
    if(!gSculptMesh)return 0;
    std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
    return gSculptMesh->activeMultiresLevel;
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeCreateFaceSet(JNIEnv*,jclass){
    std::lock_guard<std::mutex> engineLock(engineMutex);
    if(!gInitialized||!gSculptMode||!gSculptMesh||gSculptMeshId==0||
       gScene.selectedId()!=gSculptMeshId)return -1;
    if(gSculptStrokeActive)return -2;
    waitForSculptJobs();
    std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
    gActiveFaceSet=gSculptMesh->createFaceSet();
    gSculptMesh->activeFaceSet=gActiveFaceSet;
    gSculptMesh->setFaceSetOverlay(true);
    gSculptMeshDirty.store(true,std::memory_order_release);
    gFaceSetPaintMode=true;
    return static_cast<jint>(gActiveFaceSet);
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetFaceSetPaintMode(JNIEnv*,jclass,jboolean enabled){
    std::lock_guard<std::mutex> engineLock(engineMutex);
    gFaceSetPaintMode=enabled==JNI_TRUE;
    if(gFaceSetPaintMode&&gSculptMesh){
        std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
        gSculptMesh->setFaceSetOverlay(true);
        gSculptMesh->activeFaceSet=gActiveFaceSet;
        gSculptMeshDirty.store(true,std::memory_order_release);
    }
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetFaceSetOverlay(JNIEnv*,jclass,jboolean enabled){
    std::lock_guard<std::mutex> engineLock(engineMutex);
    if(!gSculptMesh)return;
    std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
    gSculptMesh->setFaceSetOverlay(enabled==JNI_TRUE);
    gSculptMeshDirty.store(true,std::memory_order_release);
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeApplySculptMaskOperation(
    JNIEnv*, jclass, jint operationValue, jfloat strengthValue
) {
    std::lock_guard<std::mutex> engineLock(engineMutex);
    if (!gInitialized || !gSculptMode || gSculptMeshId == 0 ||
        gScene.selectedId() != gSculptMeshId || !gSculptMesh) return -1;
    if (gSculptStrokeActive) return -2;

    // Drain pending mask dabs and synchronize the displayed mesh before creating
    // an undo baseline. This makes mask operations undoable with the exact prior state.
    waitForSculptJobs();
    if (!syncSculptMeshToScene(gSculptMeshId)) return -3;

    std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
    if (!gSculptMesh || gSculptMesh->positions.empty()) return -4;
    const int operation = std::clamp(static_cast<int>(operationValue), 0, 5);
    const float strength = std::clamp(static_cast<float>(strengthValue), 0.0f, 1.0f);
    const std::vector<float>& original = gSculptMesh->mask;
    if (original.size() != gSculptMesh->positions.size()) return -5;

    std::vector<float> updated = original;
    for (size_t i = 0; i < original.size(); ++i) {
        const float current = std::clamp(original[i], 0.0f, 1.0f);
        if (operation == 0) {
            updated[i] = 0.0f; // Clear
            continue;
        }
        if (operation == 1) {
            updated[i] = 1.0f - current; // Invert
            continue;
        }

        float sum = current;
        float minimum = current;
        float maximum = current;
        uint32_t count = 1;
        if (i + 1 < gSculptMesh->adjacencyOffsets.size()) {
            for (uint32_t q = gSculptMesh->adjacencyOffsets[i];
                 q < gSculptMesh->adjacencyOffsets[i + 1]; ++q) {
                const uint32_t neighbor = gSculptMesh->adjacency[q];
                if (neighbor >= original.size()) continue;
                const float value = std::clamp(original[neighbor], 0.0f, 1.0f);
                sum += value;
                minimum = std::min(minimum, value);
                maximum = std::max(maximum, value);
                ++count;
            }
        }
        const float average = sum / static_cast<float>(count);
        if (operation == 2) { // Blur
            updated[i] = current + (average - current) * strength;
        } else if (operation == 3) { // Sharpen
            updated[i] = std::clamp(current + (current - average) * strength, 0.0f, 1.0f);
        } else if (operation == 4) { // Grow
            updated[i] = current + (maximum - current) * strength;
        } else { // Shrink
            updated[i] = current + (minimum - current) * strength;
        }
    }

    bool changed = false;
    for (size_t i = 0; i < updated.size(); ++i) {
        if (std::fabs(updated[i] - original[i]) > 0.00001f) {
            changed = true;
            break;
        }
    }
    if (!changed) return 0;

    recordUndo(true);
    gSculptMesh->mask = std::move(updated);
    gSculptMasks[gSculptMeshId] = gSculptMesh->mask;
    // Every chunk carries its own vertex-color copy, so bulk mask operations
    // must invalidate all chunk color buffers even though positions are unchanged.
    for (auto& chunk : gSculptMesh->chunks) chunk.dirty = true;
    gSculptMaskDirty.store(true, std::memory_order_release);
    gSculptMeshDirty.store(true, std::memory_order_release);
    return 1;
}

} // extern "C"
