#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include <string>

#include "../Camera/Camera.h"
#include "../Geometry/Mesh.h"
#include "../Renderer/MeshLodGenerator.h"
#include <unordered_map>

namespace nova {
namespace gltf {

inline Mat4 multiply(const Mat4& a,const Mat4& b) {
    Mat4 out;
    for(int c=0;c<4;c++)for(int r=0;r<4;r++){
        out.m[c*4+r]=0.0f;
        for(int k=0;k<4;k++)out.m[c*4+r]+=a.m[k*4+r]*b.m[c*4+k];
    }
    return out;
}

inline Vec3 transformPoint(const Mat4& m,const Vec3& p) {
    const float x=m.m[0]*p.x+m.m[4]*p.y+m.m[8]*p.z+m.m[12];
    const float y=m.m[1]*p.x+m.m[5]*p.y+m.m[9]*p.z+m.m[13];
    const float z=m.m[2]*p.x+m.m[6]*p.y+m.m[10]*p.z+m.m[14];
    const float w=m.m[3]*p.x+m.m[7]*p.y+m.m[11]*p.z+m.m[15];
    const float inv=std::fabs(w)>1.0e-8f?1.0f/w:1.0f;
    return Vec3(x*inv,y*inv,z*inv);
}

inline Vec3 transformVector(const Mat4& m,const Vec3& p) {
    return Vec3(m.m[0]*p.x+m.m[4]*p.y+m.m[8]*p.z,
                m.m[1]*p.x+m.m[5]*p.y+m.m[9]*p.z,
                m.m[2]*p.x+m.m[6]*p.y+m.m[10]*p.z);
}

inline Vec3 transformNormal(const Mat4& m,const Vec3& n) {
    const float a=m.m[0],b=m.m[4],c=m.m[8];
    const float d=m.m[1],e=m.m[5],f=m.m[9];
    const float g=m.m[2],h=m.m[6],i=m.m[10];
    const float c00=e*i-f*h,c01=f*g-d*i,c02=d*h-e*g;
    const float c10=c*h-b*i,c11=a*i-c*g,c12=b*g-a*h;
    const float c20=b*f-c*e,c21=c*d-a*f,c22=a*e-b*d;
    const float det=a*c00+b*c01+c*c02;
    if(std::fabs(det)<1.0e-8f)return normalize(transformVector(m,n));
    const float inv=1.0f/det;
    return normalize(Vec3((c00*n.x+c01*n.y+c02*n.z)*inv,
                          (c10*n.x+c11*n.y+c12*n.z)*inv,
                          (c20*n.x+c21*n.y+c22*n.z)*inv));
}

struct JointInfluence {
    std::array<uint16_t,8> joints{};
    std::array<float,8> weights{};
};

struct MorphTarget {
    std::vector<Vec3> positionDeltas;
    std::vector<Vec3> normalDeltas;
};

struct DeformedVertex {
    Vec3 position;
    Vec3 normal;
};

inline DeformedVertex deformVertex(
        const Vec3& sourcePosition,
        const Vec3& sourceNormal,
        const JointInfluence& influence,
        const std::vector<Mat4>& jointMatrices,
        const Mat4& meshNodeWorld,
        const Vec3& objectOrigin,
        const std::vector<MorphTarget>& morphTargets,
        const std::vector<float>& morphWeights,
        size_t vertexIndex) {
    Vec3 position=sourcePosition;
    Vec3 normal=sourceNormal;
    const size_t count=std::min(morphTargets.size(),morphWeights.size());
    for(size_t target=0;target<count;target++){
        const float weight=morphWeights[target];
        if(std::fabs(weight)<1.0e-7f)continue;
        const MorphTarget& morph=morphTargets[target];
        if(vertexIndex<morph.positionDeltas.size())
            position=position+morph.positionDeltas[vertexIndex]*weight;
        if(vertexIndex<morph.normalDeltas.size())
            normal=normal+morph.normalDeltas[vertexIndex]*weight;
    }

    Vec3 skinnedPosition;
    Vec3 skinnedNormal;
    float totalWeight=0.0f;
    for(size_t slot=0;slot<influence.weights.size();slot++){
        const float weight=std::max(0.0f,influence.weights[slot]);
        const uint16_t joint=influence.joints[slot];
        if(weight<=1.0e-7f||joint>=jointMatrices.size())continue;
        const Mat4& matrix=jointMatrices[joint];
        skinnedPosition=skinnedPosition+transformPoint(matrix,position)*weight;
        skinnedNormal=skinnedNormal+transformNormal(matrix,normal)*weight;
        totalWeight+=weight;
    }
    if(totalWeight>1.0e-7f){
        skinnedPosition=skinnedPosition/totalWeight;
        skinnedNormal=normalize(skinnedNormal);
    }else{
        skinnedPosition=transformPoint(meshNodeWorld,position);
        skinnedNormal=transformNormal(meshNodeWorld,normal);
    }
    return {skinnedPosition-objectOrigin,skinnedNormal};
}

struct NodePose {
    int parent=-1;
    Vec3 translation{};
    Vec3 scale{1.0f,1.0f,1.0f};
    // glTF quaternion order is x, y, z, w.
    std::array<float,4> rotation{{0.0f,0.0f,0.0f,1.0f}};
    Mat4 matrixLocal;
    bool usesMatrix=false;
    Mat4 world;
    std::vector<float> morphWeights;
};

inline Mat4 composeNode(const NodePose& node) {
    if(node.usesMatrix)return node.matrixLocal;
    const float x=node.rotation[0],y=node.rotation[1],z=node.rotation[2],w=node.rotation[3];
    const float xx=x*x, yy=y*y, zz=z*z, xy=x*y, xz=x*z, yz=y*z, wx=w*x, wy=w*y, wz=w*z;
    Mat4 m;
    m.m[0]=(1.0f-2.0f*(yy+zz))*node.scale.x;
    m.m[1]=(2.0f*(xy+wz))*node.scale.x;
    m.m[2]=(2.0f*(xz-wy))*node.scale.x;
    m.m[4]=(2.0f*(xy-wz))*node.scale.y;
    m.m[5]=(1.0f-2.0f*(xx+zz))*node.scale.y;
    m.m[6]=(2.0f*(yz+wx))*node.scale.y;
    m.m[8]=(2.0f*(xz+wy))*node.scale.z;
    m.m[9]=(2.0f*(yz-wx))*node.scale.z;
    m.m[10]=(1.0f-2.0f*(xx+yy))*node.scale.z;
    m.m[12]=node.translation.x;
    m.m[13]=node.translation.y;
    m.m[14]=node.translation.z;
    return m;
}

inline void updateWorldMatrices(std::vector<NodePose>& nodes) {
    std::vector<uint8_t> state(nodes.size(),0);
    auto visit=[&](auto&& self,size_t index)->void {
        if(index>=nodes.size()||state[index]==2)return;
        if(state[index]==1){nodes[index].parent=-1;return;}
        state[index]=1;
        Mat4 local=composeNode(nodes[index]);
        const int parent=nodes[index].parent;
        if(parent>=0&&static_cast<size_t>(parent)<nodes.size()){
            self(self,static_cast<size_t>(parent));
            nodes[index].world=multiply(nodes[static_cast<size_t>(parent)].world,local);
        }else nodes[index].world=local;
        state[index]=2;
    };
    for(size_t i=0;i<nodes.size();i++)visit(visit,i);
}

struct AnimationSampler {
    std::vector<float> times;
    std::vector<float> values;
    size_t components=0;
    int interpolation=0; // 0 LINEAR, 1 STEP, 2 CUBICSPLINE
};

struct AnimationChannel {
    size_t sampler=0;
    size_t node=0;
    int path=0; // 1 translation, 2 rotation, 3 scale, 4 morph weights
};

struct AnimationClip {
    std::string name;
    float duration=0.0f;
    std::vector<AnimationSampler> samplers;
    std::vector<AnimationChannel> channels;
};

inline float sampleComponent(const AnimationSampler& sampler,float time,size_t component) {
    if(sampler.times.empty()||sampler.components==0||component>=sampler.components)return 0.0f;
    const size_t n=sampler.times.size();
    auto valueAt=[&](size_t key,int part)->float {
        const size_t stride=sampler.components*(sampler.interpolation==2?3u:1u);
        const size_t offset=key*stride+(sampler.interpolation==2?static_cast<size_t>(part)*sampler.components:0u)+component;
        return offset<sampler.values.size()?sampler.values[offset]:0.0f;
    };
    if(time<=sampler.times.front())return sampler.interpolation==2?valueAt(0,1):valueAt(0,0);
    if(time>=sampler.times.back())return sampler.interpolation==2?valueAt(n-1,1):valueAt(n-1,0);
    size_t right=1;
    while(right<n&&sampler.times[right]<time)right++;
    const size_t left=right-1;
    const float t0=sampler.times[left],t1=sampler.times[right];
    const float dt=std::max(1.0e-7f,t1-t0);
    const float u=std::clamp((time-t0)/dt,0.0f,1.0f);
    if(sampler.interpolation==1)return valueAt(left,0);
    if(sampler.interpolation==2){
        const float u2=u*u,u3=u2*u;
        const float h00=2*u3-3*u2+1,h10=u3-2*u2+u,h01=-2*u3+3*u2,h11=u3-u2;
        return h00*valueAt(left,1)+h10*dt*valueAt(left,2)
                +h01*valueAt(right,1)+h11*dt*valueAt(right,0);
    }
    return valueAt(left,0)+(valueAt(right,0)-valueAt(left,0))*u;
}

inline std::array<float,4> sampleQuaternion(const AnimationSampler& sampler,float time,
                                             const std::array<float,4>& fallback) {
    if(sampler.components<4||sampler.times.empty())return fallback;
    if(sampler.interpolation==2){
        std::array<float,4> q{};
        for(size_t i=0;i<4;i++)q[i]=sampleComponent(sampler,time,i);
        float length=std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]);
        if(length<1.0e-7f)return fallback;
        for(float& v:q)v/=length;
        return q;
    }
    const size_t count=sampler.times.size();
    size_t right=1;
    while(right<count&&sampler.times[right]<time)right++;
    if(time<=sampler.times.front())right=0;
    if(time>=sampler.times.back())right=count-1;
    const size_t left=right==0?0:right-1;
    std::array<float,4> a{},b{};
    auto read=[&](size_t key,std::array<float,4>& q){
        const size_t offset=key*sampler.components;
        for(size_t i=0;i<4;i++)q[i]=offset+i<sampler.values.size()?sampler.values[offset+i]:0.0f;
    };
    read(left,a);read(right,b);
    float t=0.0f;
    if(left!=right){
        const float span=sampler.times[right]-sampler.times[left];
        t=span>1.0e-7f?std::clamp((time-sampler.times[left])/span,0.0f,1.0f):0.0f;
    }
    float cosine=0.0f;
    for(size_t i=0;i<4;i++)cosine+=a[i]*b[i];
    if(cosine<0.0f){cosine=-cosine;for(float& v:b)v=-v;}
    std::array<float,4> q{};
    if(cosine>0.9995f){
        for(size_t i=0;i<4;i++)q[i]=a[i]+(b[i]-a[i])*t;
    }else{
        const float angle=std::acos(std::clamp(cosine,-1.0f,1.0f));
        const float sine=std::sin(angle);
        const float wa=std::sin((1.0f-t)*angle)/sine;
        const float wb=std::sin(t*angle)/sine;
        for(size_t i=0;i<4;i++)q[i]=a[i]*wa+b[i]*wb;
    }
    float length=std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]);
    if(length<1.0e-7f)return fallback;
    for(float& v:q)v/=length;
    return q;
}

struct Skin {
    std::vector<int> jointNodes;
    std::vector<Mat4> inverseBindMatrices;
};

struct PrimitiveLodRuntime {
    float switchDistance = 0.0f;
    int nodeIndex = -1;
    int skinIndex = -1;
    Vec3 objectOrigin{};
    Mesh baseMesh;
    std::vector<Vec3> sourcePositions;
    std::vector<Vec3> sourceNormals;
    std::vector<JointInfluence> influences;
    std::vector<MorphTarget> morphTargets;
    std::vector<float> defaultMorphWeights;
};

struct PrimitiveRuntime {
    uint32_t objectId=0;
    int nodeIndex=-1;
    int skinIndex=-1;
    Vec3 objectOrigin{};
    Mesh baseMesh;
    std::vector<Vec3> sourcePositions;
    std::vector<Vec3> sourceNormals;
    std::vector<JointInfluence> influences;
    std::vector<MorphTarget> morphTargets;
    std::vector<float> defaultMorphWeights;
    std::vector<PrimitiveLodRuntime> lods;
};

struct AssetRuntime {
    std::vector<NodePose> nodes;
    std::vector<NodePose> bindPose;
    std::vector<Skin> skins;
    std::vector<PrimitiveRuntime> primitives;
    std::vector<AnimationClip> animations;
    size_t activeAnimation=0;
    float animationTime=0.0f;
    bool playing=false;
};

inline bool buildDeformationLod(const PrimitiveRuntime& source,
                                   float switchDistance,
                                   float cellSize,
                                   PrimitiveLodRuntime& output) {
    if (!source.baseMesh.isValid() || !std::isfinite(switchDistance) ||
        switchDistance <= 0.0f || !std::isfinite(cellSize) || cellSize <= 1.0e-6f)
        return false;

    std::vector<uint32_t> remap;
    std::vector<uint32_t> clusterCounts;
    Mesh reduced = rendering::generateVertexClusterLod(
            source.baseMesh, cellSize, &remap, &clusterCounts);
    if (!reduced.isValid() ||
        reduced.vertexCount() >= source.baseMesh.vertexCount() ||
        remap.size() != source.baseMesh.vertexCount() ||
        clusterCounts.size() != reduced.vertexCount()) return false;

    output.switchDistance = switchDistance;
    output.nodeIndex = source.nodeIndex;
    output.skinIndex = source.skinIndex;
    output.objectOrigin = source.objectOrigin;
    output.baseMesh = std::move(reduced);
    output.defaultMorphWeights = source.defaultMorphWeights;

    const auto& reducedVertices = output.baseMesh.getVertices();
    output.sourcePositions.reserve(reducedVertices.size());
    output.sourceNormals.reserve(reducedVertices.size());
    for (const Vertex& vertex : reducedVertices) {
        output.sourcePositions.push_back(vertex.position);
        output.sourceNormals.push_back(vertex.normal);
    }

    if (!source.influences.empty()) {
        if (source.influences.size() != remap.size()) return false;
        std::vector<std::unordered_map<uint16_t, float>> merged(clusterCounts.size());
        for (size_t vertex = 0; vertex < source.influences.size(); ++vertex) {
            const uint32_t cluster = remap[vertex];
            if (cluster >= merged.size()) return false;
            const JointInfluence& influence = source.influences[vertex];
            for (size_t slot = 0; slot < influence.weights.size(); ++slot) {
                const float weight = influence.weights[slot];
                if (std::isfinite(weight) && weight > 1.0e-7f)
                    merged[cluster][influence.joints[slot]] += weight;
            }
        }
        output.influences.resize(clusterCounts.size());
        for (size_t cluster = 0; cluster < merged.size(); ++cluster) {
            std::vector<std::pair<uint16_t, float>> sorted(
                    merged[cluster].begin(), merged[cluster].end());
            std::sort(sorted.begin(), sorted.end(),
                    [](const auto& a, const auto& b) { return a.second > b.second; });
            const size_t count = std::min(sorted.size(), output.influences[cluster].weights.size());
            float total = 0.0f;
            for (size_t slot = 0; slot < count; ++slot) total += sorted[slot].second;
            if (total <= 1.0e-8f) continue;
            for (size_t slot = 0; slot < count; ++slot) {
                output.influences[cluster].joints[slot] = sorted[slot].first;
                output.influences[cluster].weights[slot] = sorted[slot].second / total;
            }
        }
    }

    output.morphTargets.resize(source.morphTargets.size());
    for (size_t targetIndex = 0; targetIndex < source.morphTargets.size(); ++targetIndex) {
        const MorphTarget& sourceTarget = source.morphTargets[targetIndex];
        MorphTarget& target = output.morphTargets[targetIndex];
        std::vector<Vec3> positionSums(clusterCounts.size());
        std::vector<Vec3> normalSums(clusterCounts.size());
        for (size_t vertex = 0; vertex < remap.size(); ++vertex) {
            const size_t cluster = remap[vertex];
            if (vertex < sourceTarget.positionDeltas.size())
                positionSums[cluster] = positionSums[cluster] +
                                        sourceTarget.positionDeltas[vertex];
            if (vertex < sourceTarget.normalDeltas.size())
                normalSums[cluster] = normalSums[cluster] +
                                      sourceTarget.normalDeltas[vertex];
        }
        target.positionDeltas.resize(clusterCounts.size());
        target.normalDeltas.resize(clusterCounts.size());
        for (size_t cluster = 0; cluster < clusterCounts.size(); ++cluster) {
            const float inverse = clusterCounts[cluster] > 0
                    ? 1.0f / static_cast<float>(clusterCounts[cluster]) : 0.0f;
            target.positionDeltas[cluster] = positionSums[cluster] * inverse;
            target.normalDeltas[cluster] = normalSums[cluster] * inverse;
        }
    }
    return true;
}




struct AssetValidation {
    bool valid = true;
    std::string message = "OK";
    size_t nodeCount = 0;
    size_t skinCount = 0;
    size_t jointCount = 0;
    size_t primitiveCount = 0;
    size_t animationCount = 0;
};

inline AssetValidation validateAssetRuntime(const AssetRuntime& asset) {
    AssetValidation result;
    result.nodeCount = asset.nodes.size();
    result.skinCount = asset.skins.size();
    result.primitiveCount = asset.primitives.size();
    result.animationCount = asset.animations.size();
    auto fail = [&](const char* message) {
        result.valid = false;
        result.message = message;
    };

    if (asset.nodes.size() != asset.bindPose.size()) {
        fail("node hierarchy does not match bind pose");
        return result;
    }
    std::vector<uint8_t> state(asset.nodes.size(), 0);
    auto visit = [&](auto&& self, size_t index) -> bool {
        if (state[index] == 2) return true;
        if (state[index] == 1) return false;
        state[index] = 1;
        const int parent = asset.nodes[index].parent;
        if (parent >= 0) {
            if (static_cast<size_t>(parent) >= asset.nodes.size() ||
                !self(self, static_cast<size_t>(parent))) return false;
        }
        state[index] = 2;
        return true;
    };
    for (size_t i = 0; i < asset.nodes.size(); ++i) {
        if (!visit(visit, i)) {
            fail("node hierarchy contains an invalid parent or cycle");
            return result;
        }
    }
    for (const Skin& skin : asset.skins) {
        if (!skin.inverseBindMatrices.empty() &&
            skin.inverseBindMatrices.size() != skin.jointNodes.size()) {
            fail("skin inverse-bind matrix count does not match joint count");
            return result;
        }
        result.jointCount += skin.jointNodes.size();
        for (int joint : skin.jointNodes) {
            if (joint < 0 || static_cast<size_t>(joint) >= asset.nodes.size()) {
                fail("skin references an invalid joint node");
                return result;
            }
        }
    }
    for (const PrimitiveRuntime& primitive : asset.primitives) {
        if (!primitive.baseMesh.isValid()) {
            fail("animated primitive has invalid base mesh data");
            return result;
        }
        const size_t vertexCount = primitive.baseMesh.vertexCount();
        if (primitive.nodeIndex < -1 ||
            (primitive.nodeIndex >= 0 &&
             static_cast<size_t>(primitive.nodeIndex) >= asset.nodes.size())) {
            fail("primitive references an invalid node");
            return result;
        }
        if (primitive.skinIndex < -1 ||
            (primitive.skinIndex >= 0 &&
             static_cast<size_t>(primitive.skinIndex) >= asset.skins.size())) {
            fail("primitive references an invalid skin");
            return result;
        }
        if (!primitive.sourcePositions.empty() &&
            primitive.sourcePositions.size() != vertexCount) {
            fail("source position count does not match primitive vertices");
            return result;
        }
        if (!primitive.sourceNormals.empty() &&
            primitive.sourceNormals.size() != vertexCount) {
            fail("source normal count does not match primitive vertices");
            return result;
        }
        if (!primitive.influences.empty() &&
            primitive.influences.size() != vertexCount) {
            fail("joint influence count does not match primitive vertices");
            return result;
        }
        if (primitive.defaultMorphWeights.size() > primitive.morphTargets.size()) {
            fail("default morph weight count exceeds available targets");
            return result;
        }
        for (const MorphTarget& target : primitive.morphTargets) {
            if ((!target.positionDeltas.empty() &&
                 target.positionDeltas.size() != vertexCount) ||
                (!target.normalDeltas.empty() &&
                 target.normalDeltas.size() != vertexCount)) {
                fail("morph target vertex count does not match primitive");
                return result;
            }
        }
        for (const PrimitiveLodRuntime& lod : primitive.lods) {
            const size_t lodVertexCount = lod.baseMesh.vertexCount();
            if (!lod.baseMesh.isValid() || !std::isfinite(lod.switchDistance) ||
                lod.switchDistance <= 0.0f ||
                lod.sourcePositions.size() != lodVertexCount ||
                lod.sourceNormals.size() != lodVertexCount ||
                (!lod.influences.empty() && lod.influences.size() != lodVertexCount)) {
                fail("deformation LOD streams are incomplete or inconsistent");
                return result;
            }
            if (lod.defaultMorphWeights.size() > lod.morphTargets.size()) {
                fail("deformation LOD morph weight count exceeds target count");
                return result;
            }
            for (const MorphTarget& target : lod.morphTargets) {
                if ((!target.positionDeltas.empty() &&
                     target.positionDeltas.size() != lodVertexCount) ||
                    (!target.normalDeltas.empty() &&
                     target.normalDeltas.size() != lodVertexCount)) {
                    fail("deformation LOD morph target count is inconsistent");
                    return result;
                }
            }
        }
        for (const JointInfluence& influence : primitive.influences) {
            for (size_t slot = 0; slot < influence.weights.size(); ++slot) {
                if (!std::isfinite(influence.weights[slot]) ||
                    influence.weights[slot] < 0.0f) {
                    fail("joint influence contains an invalid weight");
                    return result;
                }
                if (influence.weights[slot] > 0.0f && primitive.skinIndex >= 0) {
                    const Skin& skin = asset.skins[static_cast<size_t>(primitive.skinIndex)];
                    if (influence.joints[slot] >= skin.jointNodes.size()) {
                        fail("joint influence index exceeds skin joint count");
                        return result;
                    }
                }
            }
        }
    }
    for (const AnimationClip& clip : asset.animations) {
        for (const AnimationSampler& sampler : clip.samplers) {
            if (sampler.components == 0 || sampler.times.empty()) {
                fail("animation sampler has no keys or components");
                return result;
            }
            for (size_t i = 0; i < sampler.times.size(); ++i) {
                if (!std::isfinite(sampler.times[i]) ||
                    (i > 0 && sampler.times[i] <= sampler.times[i - 1])) {
                    fail("animation key times must be finite and strictly increasing");
                    return result;
                }
            }
            const size_t interpolationFactor = sampler.interpolation == 2 ? 3u : 1u;
            const size_t expected = sampler.times.size() *
                    sampler.components * interpolationFactor;
            if (sampler.values.size() != expected) {
                fail("animation sampler output size is inconsistent with its keys");
                return result;
            }
        }
        for (const AnimationChannel& channel : clip.channels) {
            if (channel.sampler >= clip.samplers.size() ||
                channel.node >= asset.nodes.size() ||
                channel.path < 1 || channel.path > 4) {
                fail("animation channel references an invalid sampler, node or path");
                return result;
            }
            const size_t components = clip.samplers[channel.sampler].components;
            if ((channel.path == 1 || channel.path == 3) && components != 3) {
                fail("translation and scale channels require three components");
                return result;
            }
            if (channel.path == 2 && components != 4) {
                fail("rotation channels require four quaternion components");
                return result;
            }
        }
    }
    if (asset.activeAnimation >= asset.animations.size() &&
        !asset.animations.empty()) {
        fail("active animation index is out of range");
        return result;
    }
    return result;
}

inline void resetNodePose(std::vector<NodePose>& destination,const std::vector<NodePose>& bindPose) {
    destination=bindPose;
}

inline void applyAnimation(AssetRuntime& asset,float deltaTime,bool playing) {
    if(asset.animations.empty()||asset.activeAnimation>=asset.animations.size())return;
    if(!playing)return;
    if(!asset.bindPose.empty())asset.nodes=asset.bindPose;
    const AnimationClip& clip=asset.animations[asset.activeAnimation];
    if(clip.duration>1.0e-6f){
        asset.animationTime=std::fmod(std::max(0.0f,asset.animationTime+std::max(0.0f,deltaTime)),clip.duration);
    }else asset.animationTime=0.0f;
    for(const AnimationChannel& channel:clip.channels){
        if(channel.sampler>=clip.samplers.size()||channel.node>=asset.nodes.size())continue;
        const AnimationSampler& sampler=clip.samplers[channel.sampler];
        NodePose& node=asset.nodes[channel.node];
        if(channel.path==1&&sampler.components>=3){
            node.usesMatrix=false;
            node.translation=Vec3(sampleComponent(sampler,asset.animationTime,0),
                                  sampleComponent(sampler,asset.animationTime,1),
                                  sampleComponent(sampler,asset.animationTime,2));
        }else if(channel.path==2&&sampler.components>=4){
            node.usesMatrix=false;
            node.rotation=sampleQuaternion(sampler,asset.animationTime,node.rotation);
        }else if(channel.path==3&&sampler.components>=3){
            node.usesMatrix=false;
            node.scale=Vec3(sampleComponent(sampler,asset.animationTime,0),
                            sampleComponent(sampler,asset.animationTime,1),
                            sampleComponent(sampler,asset.animationTime,2));
        }else if(channel.path==4){
            node.morphWeights.resize(sampler.components);
            for(size_t i=0;i<sampler.components;i++)
                node.morphWeights[i]=sampleComponent(sampler,asset.animationTime,i);
        }
    }
    updateWorldMatrices(asset.nodes);
}

template <typename PrimitiveType>
inline Mesh deformPrimitive(const AssetRuntime& asset,const PrimitiveType& primitive) {
    if(primitive.baseMesh.isEmpty())return Mesh{};
    const NodePose* node=primitive.nodeIndex>=0&&static_cast<size_t>(primitive.nodeIndex)<asset.nodes.size()
            ?&asset.nodes[static_cast<size_t>(primitive.nodeIndex)]:nullptr;
    const Mat4 identity;
    const Mat4 meshWorld=node?node->world:identity;
    std::vector<Mat4> jointMatrices;
    const Skin* skin=primitive.skinIndex>=0&&static_cast<size_t>(primitive.skinIndex)<asset.skins.size()
            ?&asset.skins[static_cast<size_t>(primitive.skinIndex)]:nullptr;
    if(skin){
        jointMatrices.resize(skin->jointNodes.size());
        for(size_t j=0;j<skin->jointNodes.size();j++){
            const int nodeIndex=skin->jointNodes[j];
            const Mat4 jointWorld=nodeIndex>=0&&static_cast<size_t>(nodeIndex)<asset.nodes.size()
                    ?asset.nodes[static_cast<size_t>(nodeIndex)].world:Mat4{};
            const Mat4 inverseBind=j<skin->inverseBindMatrices.size()?skin->inverseBindMatrices[j]:Mat4{};
            jointMatrices[j]=multiply(jointWorld,inverseBind);
        }
    }
    const std::vector<float>& morphWeights=node&&!node->morphWeights.empty()
            ?node->morphWeights:primitive.defaultMorphWeights;
    Mesh output;
    const auto& base=primitive.baseMesh.getVertices();
    const auto& indices=primitive.baseMesh.getIndices();
    output.reserve(base.size(),indices.size());
    for(size_t i=0;i<base.size();i++){
        const Vec3 p=i<primitive.sourcePositions.size()?primitive.sourcePositions[i]:base[i].position;
        const Vec3 n=i<primitive.sourceNormals.size()?primitive.sourceNormals[i]:base[i].normal;
        const JointInfluence influence=i<primitive.influences.size()?primitive.influences[i]:JointInfluence{};
        const DeformedVertex v=deformVertex(p,n,influence,jointMatrices,meshWorld,
                primitive.objectOrigin,primitive.morphTargets,morphWeights,i);
        output.addVertex(Vertex(v.position,v.normal,base[i].u,base[i].v,base[i].u1,base[i].v1));
    }
    for(size_t i=0;i+2<indices.size();i+=3)output.addTriangle(indices[i],indices[i+1],indices[i+2]);
    return output;
}



struct ImportedPlaybackValidation {
    bool valid = false;
    std::string message;
    size_t clipsSampled = 0;
    size_t primitiveSamples = 0;
    float maximumPoseDelta = 0.0f;
};

inline ImportedPlaybackValidation validateImportedAnimationPlayback(AssetRuntime& asset) {
    ImportedPlaybackValidation result;
    const size_t savedClip = asset.activeAnimation;
    const float savedTime = asset.animationTime;
    const bool savedPlaying = asset.playing;
    const std::vector<NodePose> savedNodes = asset.nodes;
    auto restore = [&]() {
        asset.activeAnimation = savedClip;
        asset.animationTime = savedTime;
        asset.playing = savedPlaying;
        asset.nodes = savedNodes;
    };
    if (asset.animations.empty()) {
        result.message = "No imported animation clips";
        return result;
    }
    if (asset.primitives.empty()) {
        result.message = "No imported mesh primitives to evaluate";
        return result;
    }

    for (size_t clipIndex = 0; clipIndex < asset.animations.size(); ++clipIndex) {
        const AnimationClip& clip = asset.animations[clipIndex];
        if (clip.channels.empty()) continue;
        asset.activeAnimation = clipIndex;
        asset.animationTime = 0.0f;
        asset.nodes = asset.bindPose;
        asset.playing = true;
        applyAnimation(asset, 0.0f, true);

        std::vector<std::vector<Vec3>> baseline(asset.primitives.size());
        bool clipEvaluated = false;
        for (size_t pi = 0; pi < asset.primitives.size(); ++pi) {
            const PrimitiveRuntime& primitive = asset.primitives[pi];
            if (primitive.baseMesh.isEmpty()) continue;
            Mesh basePose = deformPrimitive(asset, primitive);
            if (!basePose.isValid()) {
                restore();
                result.message = "Imported clip produced an invalid bind-pose mesh";
                return result;
            }
            baseline[pi].reserve(basePose.vertexCount());
            for (const Vertex& vertex : basePose.getVertices())
                baseline[pi].push_back(vertex.position);
            clipEvaluated = true;
        }

        const float duration = std::max(clip.duration, 1.0e-4f);
        const float fractions[3] = {0.25f, 0.5f, 0.75f};
        for (float fraction : fractions) {
            asset.animationTime = 0.0f;
            asset.nodes = asset.bindPose;
            applyAnimation(asset, duration * fraction, true);
            for (size_t pi = 0; pi < asset.primitives.size(); ++pi) {
                const PrimitiveRuntime& primitive = asset.primitives[pi];
                if (primitive.baseMesh.isEmpty()) continue;
                const Mesh pose = deformPrimitive(asset, primitive);
                if (!pose.isValid() || pose.vertexCount() != baseline[pi].size()) {
                    restore();
                    result.message = "Imported clip produced an invalid deformed mesh";
                    return result;
                }
                for (size_t vi = 0; vi < pose.vertexCount(); ++vi) {
                    const Vertex& vertex = pose.getVertices()[vi];
                    if (!std::isfinite(vertex.position.x) ||
                        !std::isfinite(vertex.position.y) ||
                        !std::isfinite(vertex.position.z) ||
                        !std::isfinite(vertex.normal.x) ||
                        !std::isfinite(vertex.normal.y) ||
                        !std::isfinite(vertex.normal.z)) {
                        restore();
                        result.message = "Imported clip produced non-finite vertex data";
                        return result;
                    }
                    result.maximumPoseDelta = std::max(result.maximumPoseDelta,
                            length(vertex.position - baseline[pi][vi]));
                }
                ++result.primitiveSamples;
                for (const PrimitiveLodRuntime& lod : primitive.lods) {
                    const Mesh lodPose = deformPrimitive(asset, lod);
                    if (!lodPose.isValid()) {
                        restore();
                        result.message = "Imported clip produced an invalid animated LOD mesh";
                        return result;
                    }
                    for (const Vertex& vertex : lodPose.getVertices()) {
                        if (!std::isfinite(vertex.position.x) ||
                            !std::isfinite(vertex.position.y) ||
                            !std::isfinite(vertex.position.z) ||
                            !std::isfinite(vertex.normal.x) ||
                            !std::isfinite(vertex.normal.y) ||
                            !std::isfinite(vertex.normal.z)) {
                            restore();
                            result.message = "Imported clip produced non-finite animated LOD data";
                            return result;
                        }
                    }
                    ++result.primitiveSamples;
                }
            }
        }
        if (clipEvaluated) ++result.clipsSampled;
    }
    restore();
    result.valid = result.clipsSampled > 0 && result.primitiveSamples > 0;
    result.message = result.valid
            ? "Imported animation clips sampled; deformed vertex streams are finite"
            : "No imported clip channels could be evaluated against mesh primitives";
    return result;
}

inline bool runSkeletalAnimationSmokeTest(std::string* error = nullptr) {
    auto fail = [&](const char* reason) {
        if (error) *error = reason;
        return false;
    };

    AssetRuntime asset;
    asset.nodes.push_back(NodePose{});
    asset.bindPose = asset.nodes;

    Skin skin;
    skin.jointNodes.push_back(0);
    skin.inverseBindMatrices.push_back(Mat4{});
    asset.skins.push_back(skin);

    PrimitiveRuntime primitive;
    primitive.nodeIndex = 0;
    primitive.skinIndex = 0;
    std::vector<Vertex> vertices{
        Vertex(Vec3(0, 0, 0), Vec3(0, 0, 1), 0, 0),
        Vertex(Vec3(1, 0, 0), Vec3(0, 0, 1), 1, 0),
        Vertex(Vec3(0, 1, 0), Vec3(0, 0, 1), 0, 1)
    };
    primitive.baseMesh.setData(vertices, {0, 1, 2});
    primitive.sourcePositions = {
        Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0)
    };
    primitive.sourceNormals.assign(3, Vec3(0, 0, 1));
    primitive.influences.resize(3);
    for (JointInfluence& influence : primitive.influences) {
        influence.joints[0] = 0;
        influence.weights[0] = 1.0f;
    }
    MorphTarget morph;
    morph.positionDeltas.assign(3, Vec3(0, 0, 0.25f));
    primitive.morphTargets.push_back(morph);
    primitive.defaultMorphWeights.push_back(0.0f);
    asset.primitives.push_back(primitive);

    AnimationSampler sampler;
    sampler.times = {0.0f, 1.0f};
    sampler.values = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    sampler.components = 3;
    sampler.interpolation = 0;
    AnimationClip clip;
    clip.duration = 1.0f;
    clip.samplers.push_back(sampler);
    clip.channels.push_back(AnimationChannel{0, 0, 1});
    asset.animations.push_back(clip);

    const AssetValidation validation = validateAssetRuntime(asset);
    if (!validation.valid) return fail(validation.message.c_str());

    applyAnimation(asset, 0.5f, true);
    if (asset.nodes.empty() || std::fabs(asset.nodes[0].translation.x - 0.5f) > 1.0e-4f)
        return fail("translation animation did not reach its half-time keyframe");

    Mesh animated = deformPrimitive(asset, asset.primitives[0]);
    if (!animated.isValid() ||
        std::fabs(animated.getVertices()[0].position.x - 0.5f) > 1.0e-4f)
        return fail("joint skinning did not deform the vertex with its animated bone");

    asset.nodes[0].morphWeights = {1.0f};
    updateWorldMatrices(asset.nodes);
    Mesh morphed = deformPrimitive(asset, asset.primitives[0]);
    if (!morphed.isValid() ||
        std::fabs(morphed.getVertices()[0].position.z - 0.25f) > 1.0e-4f)
        return fail("morph target weight did not deform the vertex");

    if (error) *error = "PASS: hierarchy, skinning, animation keyframe and morph deformation";
    return true;
}

} // namespace gltf
} // namespace nova
