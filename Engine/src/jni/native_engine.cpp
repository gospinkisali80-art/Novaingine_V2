#include <jni.h>
#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <thread>
#include <atomic>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <utility>
#include <cstdio>
#include <thread>

#include "../Camera/Camera.h"
#include "../Scene/Scene.h"
#include "../Scene/SceneFactory.h"
#include "../Renderer/Renderer.h"
#include "../Renderer/Ktx2Decoder.h"
#include "../Renderer/BasisKtx2Decoder.h"
#include "../Renderer/MeshLodGenerator.h"
#include "../Physics/PhysicsWorld.h"
#include "../Physics/RigidBodyWorld.h"
#include "../Geometry/Mesh.h"
#include "../Geometry/PrimitiveBuilder.h"
#include "../Geometry/MeshSculptor.h"
#include "../Geometry/MeshModeling.h"
#include "../Geometry/SculptMesh.h"
#include "../Geometry/GltfNodeTransform.h"
#include "../Animation/GltfDeformation.h"
#include <memory>
#include "../VisualScripting/VisualScriptRuntime.h"
#define CGLTF_IMPLEMENTATION
#include "../ThirdParty/cgltf.h"

#define NOVA_LOG_TAG "NovaEngine"
#define NOVA_LOG(...) __android_log_print(ANDROID_LOG_INFO, NOVA_LOG_TAG, __VA_ARGS__)

namespace {

std::mutex engineMutex;

Renderer gRenderer;
nova::Scene gScene;
nova::RigidBodyWorld gRigidBodyWorld;
std::unordered_map<uint32_t, nova::Mesh> gCustomMeshes;
std::unordered_map<uint32_t, std::vector<float>> gSculptMasks;
std::unordered_map<uint32_t,std::shared_ptr<nova::gltf::AssetRuntime>> gGltfRuntimeAssets;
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
nova::Vec3 gPreviousSculptHit;
nova::Vec3 gPreviousSculptNormal;
nova::VisualScript gVisualScript;
nova::VisualScriptRuntime gVisualScriptRuntime;
bool gVisualScriptStarted = false;
nova::Camera gCamera;

struct SculptDabJob {
    nova::Vec3 center, normal, delta;
    nova::SculptMesh::Brush brush;
    bool begin=false;
    bool end=false;
};
std::mutex gSculptDataMutex;
std::mutex gSculptQueueMutex;
std::condition_variable gSculptQueueCv;
std::deque<SculptDabJob> gSculptQueue;
std::thread gSculptWorker;
std::atomic<bool> gSculptWorkerStarted{false};
std::atomic<bool> gSculptMeshDirty{false};
std::atomic<bool> gSculptMaskDirty{false};
std::atomic<uint32_t> gSculptJobsPending{0};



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
            std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
            if(!gSculptMesh) { gSculptJobsPending.fetch_sub(1, std::memory_order_release); continue; }
            if(job.begin){gSculptMesh->beginStroke();gSculptJobsPending.fetch_sub(1,std::memory_order_release);continue;}
            if(job.end){gSculptMesh->endStroke();gSculptJobsPending.fetch_sub(1,std::memory_order_release);continue;}
            if(gSculptMesh->applyDab(job.center,job.normal,job.delta,job.brush)) {
                if(job.brush.type==7||job.brush.type==11)gSculptMaskDirty.store(true,std::memory_order_release);
                else gSculptMeshDirty.store(true,std::memory_order_release);
            }
            gSculptJobsPending.fetch_sub(1, std::memory_order_release);
        }
    }).detach();
}
void enqueueSculptJob(const SculptDabJob& job) {
    gSculptJobsPending.fetch_add(1, std::memory_order_acq_rel);
    {
        std::lock_guard<std::mutex> lock(gSculptQueueMutex);
        if(gSculptQueue.size()>=4096){gSculptQueue.pop_front();gSculptJobsPending.fetch_sub(1,std::memory_order_release);}
        gSculptQueue.push_back(job);
    }
    gSculptQueueCv.notify_one();
}

// Evaluate imported glTF clips on the CPU and stream deformed vertices into
// existing GPU buffers. The source mesh and skin data remain immutable, so
// each frame starts from the bind pose and cannot accumulate deformation drift.
void updateGltfAnimationRuntime(float deltaTime,bool playing) {
    for(auto& entry:gGltfRuntimeAssets){
        if(!entry.second)continue;
        nova::gltf::AssetRuntime& asset=*entry.second;
        if(asset.animations.empty())continue;
        if(playing){
            nova::gltf::applyAnimation(asset,deltaTime,true);
            asset.playing=true;
        }else{
            if(!asset.playing)continue;
            asset.nodes=asset.bindPose;
            nova::gltf::updateWorldMatrices(asset.nodes);
            asset.animationTime=0.0f;
            asset.playing=false;
        }
        for(const nova::gltf::PrimitiveRuntime& primitive:asset.primitives){
            if(primitive.objectId==0)continue;
            auto custom=gCustomMeshes.find(primitive.objectId);
            if(custom==gCustomMeshes.end())continue;
            nova::Mesh evaluated=nova::gltf::deformPrimitive(asset,primitive);
            if(!evaluated.isValid())continue;
            if (!primitive.lods.empty()) {
                std::vector<MeshLodLevel> levels;
                levels.push_back(MeshLodLevel{0.0f, evaluated, {}});
                bool validLods = true;
                for (const nova::gltf::PrimitiveLodRuntime& lod : primitive.lods) {
                    nova::Mesh lodEvaluated = nova::gltf::deformPrimitive(asset, lod);
                    if (!lodEvaluated.isValid()) {
                        validLods = false;
                        break;
                    }
                    levels.push_back(MeshLodLevel{
                        lod.switchDistance, std::move(lodEvaluated), {}});
                }
                if (!validLods || !gRenderer.updateMeshLODs(primitive.objectId, levels))
                    gRenderer.uploadMesh(primitive.objectId, evaluated);
            } else if(!gRenderer.updateMeshVertices(primitive.objectId,evaluated)) {
                gRenderer.uploadMesh(primitive.objectId,evaluated);
            }
            custom->second=std::move(evaluated);
        }
    }
}





bool gInitialized = false;
bool gPaused = false;
bool gPlayMode = false;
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
    std::unordered_map<uint32_t, nova::Mesh> customMeshes;
    std::unordered_map<uint32_t, std::vector<float>> sculptMasks;
    bool includesCustomMeshes = false;
    uint32_t selectedId = 0;
};

std::vector<SceneSnapshot> gUndoStack;
std::vector<SceneSnapshot> gRedoStack;
constexpr size_t MAX_UNDO_STEPS = 64;

SceneSnapshot captureScene(bool includeCustomMeshes = false) {
    SceneSnapshot snapshot;
    snapshot.objects = gScene.getObjects();
    snapshot.includesCustomMeshes = includeCustomMeshes;
    if (includeCustomMeshes) { snapshot.customMeshes = gCustomMeshes; snapshot.sculptMasks = gSculptMasks; }
    snapshot.selectedId = gScene.selectedId();
    return snapshot;
}

void recordUndo(bool includeCustomMeshes = false) {
    gUndoStack.push_back(captureScene(includeCustomMeshes));
    if (gUndoStack.size() > MAX_UNDO_STEPS) {
        gUndoStack.erase(gUndoStack.begin());
    }
    gRedoStack.clear();
}

void restoreScene(const SceneSnapshot& snapshot) {
    gScene.clear();
    if (snapshot.includesCustomMeshes) { gCustomMeshes = snapshot.customMeshes; gSculptMasks = snapshot.sculptMasks; }
    for (const nova::SceneObject& object : snapshot.objects) {
        gScene.addObject(object);
    }
    if (snapshot.selectedId != 0) {
        gScene.select(snapshot.selectedId);
    }
    gRenderer.releaseAllMeshes();
    for (const auto& entry : gCustomMeshes) gRenderer.uploadMesh(entry.first, entry.second);
    {
        std::lock_guard<std::mutex> qlock(gSculptQueueMutex);
        { const uint32_t dropped = static_cast<uint32_t>(gSculptQueue.size()); gSculptQueue.clear(); if (dropped) gSculptJobsPending.fetch_sub(dropped, std::memory_order_release); }
    }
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
            gSculptMesh->buildAdjacency();gSculptMesh->buildChunks();gSculptMesh->buildBVH();
        } else if(gSculptMode) { gSculptMesh.reset();gSculptMeshId=0; }
        gSculptMeshDirty.store(false,std::memory_order_release);
    gSculptMaskDirty.store(false,std::memory_order_release);
    }
    gVerticalVelocity = 0.0f;
    gPhysicsGrounded = false;
    gJumpWasPressed = false;
}

bool applyUndo(bool undo) {
    std::vector<SceneSnapshot>& source = undo ? gUndoStack : gRedoStack;
    std::vector<SceneSnapshot>& destination = undo ? gRedoStack : gUndoStack;
    if (source.empty()) return false;

    destination.push_back(captureScene(source.back().includesCustomMeshes));
    if (destination.size() > MAX_UNDO_STEPS) {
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

    settings.showSelectionOutline = !gPlayMode;

    gRenderer.setSettings(settings);
}


bool decodeBase64ImagePayload(const std::string& encoded, std::vector<uint8_t>& output) {
    auto decode = [](unsigned char value) -> int {
        if (value >= 'A' && value <= 'Z') return static_cast<int>(value - 'A');
        if (value >= 'a' && value <= 'z') return static_cast<int>(value - 'a') + 26;
        if (value >= '0' && value <= '9') return static_cast<int>(value - '0') + 52;
        if (value == '+') return 62;
        if (value == '/') return 63;
        return -1;
    };
    output.clear();
    uint32_t accumulator = 0;
    int bits = 0;
    for (unsigned char ch : encoded) {
        if (ch == '=') break;
        const int value = decode(ch);
        if (value < 0) {
            if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') continue;
            return false;
        }
        accumulator = (accumulator << 6u) | static_cast<uint32_t>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            output.push_back(static_cast<uint8_t>((accumulator >> bits) & 0xFFu));
            if (output.size() > 16u * 1024u * 1024u) return false;
        }
    }
    return !output.empty();
}

bool readGltfImageBytes(const cgltf_image& image, const std::string& gltfPath,
                        std::vector<uint8_t>& bytes) {
    bytes.clear();
    if (image.buffer_view) {
        const uint8_t* data = cgltf_buffer_view_data(image.buffer_view);
        const size_t size = static_cast<size_t>(image.buffer_view->size);
        if (!data || size == 0 || size > 16u * 1024u * 1024u) return false;
        bytes.assign(data, data + size);
        return true;
    }
    if (!image.uri) return false;
    std::string uri = image.uri;
    if (uri.rfind("data:", 0) == 0) {
        const size_t comma = uri.find(',');
        if (comma == std::string::npos ||
            uri.substr(0, comma).find(";base64") == std::string::npos) return false;
        return decodeBase64ImagePayload(uri.substr(comma + 1), bytes);
    }
    if (uri.find("://") != std::string::npos) return false;
    const cgltf_size decodedLength = cgltf_decode_uri(uri.data());
    uri.resize(decodedLength);
    const size_t slash = gltfPath.find_last_of("/\\");
    const std::string directory = slash == std::string::npos
            ? std::string() : gltfPath.substr(0, slash + 1);
    const std::string imagePath = directory + uri;
    std::ifstream file(imagePath, std::ios::binary);
    if (!file) return false;
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size <= 0 || size > 16 * 1024 * 1024) return false;
    file.seekg(0, std::ios::beg);
    bytes.resize(static_cast<size_t>(size));
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    return file.good();
}

bool decodeImageRgba(JNIEnv* env, const std::vector<uint8_t>& encoded,
                     nova::TexturePixels& output) {
    if (!env || encoded.empty() || encoded.size() > 16u * 1024u * 1024u ||
        encoded.size() > static_cast<size_t>(std::numeric_limits<jsize>::max())) return false;
    jbyteArray bytes = env->NewByteArray(static_cast<jsize>(encoded.size()));
    if (!bytes) return false;
    env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(encoded.size()),
            reinterpret_cast<const jbyte*>(encoded.data()));
    jclass factory = env->FindClass("android/graphics/BitmapFactory");
    if (!factory || env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(bytes);
        return false;
    }
    jmethodID decode = env->GetStaticMethodID(factory, "decodeByteArray",
            "([BII)Landroid/graphics/Bitmap;");
    if (!decode || env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(factory);
        env->DeleteLocalRef(bytes);
        return false;
    }
    jobject bitmap = env->CallStaticObjectMethod(factory, decode, bytes, 0,
            static_cast<jint>(encoded.size()));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        bitmap = nullptr;
    }
    env->DeleteLocalRef(factory);
    env->DeleteLocalRef(bytes);
    if (!bitmap) return false;

    jclass bitmapClass = env->GetObjectClass(bitmap);
    jmethodID getWidth = env->GetMethodID(bitmapClass, "getWidth", "()I");
    jmethodID getHeight = env->GetMethodID(bitmapClass, "getHeight", "()I");
    jmethodID getPixels = env->GetMethodID(bitmapClass, "getPixels", "([IIIIIII)V");
    if (!getWidth || !getHeight || !getPixels) {
        env->DeleteLocalRef(bitmapClass);
        env->DeleteLocalRef(bitmap);
        return false;
    }
    const jint width = env->CallIntMethod(bitmap, getWidth);
    const jint height = env->CallIntMethod(bitmap, getHeight);
    if (env->ExceptionCheck() || width <= 0 || height <= 0 ||
        width > 8192 || height > 8192 ||
        static_cast<uint64_t>(width) * static_cast<uint64_t>(height) > 16000000u) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(bitmapClass);
        env->DeleteLocalRef(bitmap);
        return false;
    }
    jintArray argb = env->NewIntArray(width * height);
    if (!argb) {
        env->DeleteLocalRef(bitmapClass);
        env->DeleteLocalRef(bitmap);
        return false;
    }
    env->CallVoidMethod(bitmap, getPixels, argb, 0, width, 0, 0, width, height);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(argb);
        env->DeleteLocalRef(bitmapClass);
        env->DeleteLocalRef(bitmap);
        return false;
    }
    std::vector<jint> pixels(static_cast<size_t>(width) * static_cast<size_t>(height));
    env->GetIntArrayRegion(argb, 0, width * height, pixels.data());
    env->DeleteLocalRef(argb);
    env->DeleteLocalRef(bitmapClass);
    env->DeleteLocalRef(bitmap);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }

    output.width = width;
    output.height = height;
    output.rgba.resize(pixels.size() * 4u);
    for (size_t i = 0; i < pixels.size(); ++i) {
        const uint32_t color = static_cast<uint32_t>(pixels[i]);
        output.rgba[i * 4u + 0u] = static_cast<uint8_t>((color >> 16) & 0xFFu);
        output.rgba[i * 4u + 1u] = static_cast<uint8_t>((color >> 8) & 0xFFu);
        output.rgba[i * 4u + 2u] = static_cast<uint8_t>(color & 0xFFu);
        output.rgba[i * 4u + 3u] = static_cast<uint8_t>((color >> 24) & 0xFFu);
    }
    return output.valid();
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
    if (!makeScreenRay(screenX, screenY, ray)) return false;

    float closestDistance = std::numeric_limits<float>::max();
    uint32_t closestId = 0;
    const nova::Vec3 worldOrigin = gCamera.position;

    for (const nova::SceneObject& object : gScene.getObjects()) {
        if (!object.visible) continue;

        // Ground planes and decorative floor seams are environment surfaces,
        // not actors. Leaving them out prevents a large floor volume from
        // stealing taps intended for objects standing on it.
        if (object.name == "Arena Floor" || object.name == "Ground" ||
            object.name.find("Floor Joint") == 0) continue;

        const nova::Vec3 localOrigin =
            inverseRotateByObject(worldOrigin - object.transform.position,
                                  object.transform.rotation);
        const nova::Vec3 localDirection =
            inverseRotateByObject(ray, object.transform.rotation);
        const float originValues[3] = {localOrigin.x, localOrigin.y, localOrigin.z};
        const float directionValues[3] = {localDirection.x, localDirection.y, localDirection.z};
        const float halfExtent[3] = {
            std::max(0.05f, std::fabs(object.transform.scale.x) * 0.5f),
            std::max(0.05f, std::fabs(object.transform.scale.y) * 0.5f),
            std::max(0.05f, std::fabs(object.transform.scale.z) * 0.5f)
        };

        float nearDistance = 0.0f;
        float farDistance = std::numeric_limits<float>::max();
        bool hit = true;

        // Ray versus the actor's rotated local-space bounds.
        for (int axis = 0; axis < 3; ++axis) {
            const float o = originValues[axis];
            const float d = directionValues[axis];
            const float extent = halfExtent[axis];

            if (std::fabs(d) < 0.000001f) {
                if (o < -extent || o > extent) {
                    hit = false;
                    break;
                }
                continue;
            }

            float t1 = (-extent - o) / d;
            float t2 = ( extent - o) / d;
            if (t1 > t2) std::swap(t1, t2);
            nearDistance = std::max(nearDistance, t1);
            farDistance = std::min(farDistance, t2);
            if (nearDistance > farDistance) {
                hit = false;
                break;
            }
        }

        if (hit && farDistance >= 0.0f && nearDistance < closestDistance) {
            closestDistance = nearDistance >= 0.0f ? nearDistance : farDistance;
            closestId = object.id;
        }
    }

    if (closestId != 0) return gScene.select(closestId);
    gScene.deselect();
    return false;
}

void focusSelectedObject() {
    nova::SceneObject* object = gScene.selected();

    if (object == nullptr) {
        return;
    }

    nova::Vec3 target = object->transform.position;

    float objectSize = std::max({
        std::fabs(object->transform.scale.x),
        std::fabs(object->transform.scale.y),
        std::fabs(object->transform.scale.z)
    });

    float distance = std::max(objectSize * 3.5f, 4.0f);

    gCamera.position = target + nova::Vec3(
        distance * 0.55f,
        distance * 0.45f,
        distance
    );

    setCameraDirection(target - gCamera.position);
}


void frameAllObjects() {
    const auto& objects = gScene.getObjects();
    nova::Vec3 minimum(
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max());
    nova::Vec3 maximum(
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest());
    bool found = false;

    for (const nova::SceneObject& object : objects) {
        if (!object.visible) continue;
        // PrimitiveBuilder geometry spans local +/-0.5, so transform.scale
        // is a full dimension, not a half-extent.
        const float sx = std::fabs(object.transform.scale.x) * 0.5f;
        const float sy = std::fabs(object.transform.scale.y) * 0.5f;
        const float sz = std::fabs(object.transform.scale.z) * 0.5f;
        // The large neutral floor in a new project should not force the camera
        // to frame a 200-unit ground slab instead of the editable actors.
        if (object.name == "Ground" && std::max({sx, sy, sz}) > 40.0f) continue;

        minimum.x = std::min(minimum.x, object.transform.position.x - sx);
        minimum.y = std::min(minimum.y, object.transform.position.y - sy);
        minimum.z = std::min(minimum.z, object.transform.position.z - sz);
        maximum.x = std::max(maximum.x, object.transform.position.x + sx);
        maximum.y = std::max(maximum.y, object.transform.position.y + sy);
        maximum.z = std::max(maximum.z, object.transform.position.z + sz);
        found = true;
    }

    if (!found) {
        gCamera.reset();
        return;
    }

    const nova::Vec3 center = (minimum + maximum) * 0.5f;
    const nova::Vec3 half = (maximum - minimum) * 0.5f;

    // Fit the complete visible bounds to the actual viewport frustum.
    // The previous max-axis * 3.35 rule placed large scenes much too far away.
    const float sceneRadius = std::max(nova::length(half), 0.75f);
    const float aspect = std::max(
        static_cast<float>(gViewportWidth) /
            static_cast<float>(std::max(gViewportHeight, 1)),
        0.1f);
    const float verticalHalfFov = radians(gCamera.fieldOfView * 0.5f);
    const float horizontalHalfFov = std::atan(
        std::tan(verticalHalfFov) * aspect);
    const float limitingHalfFov = std::max(
        std::min(verticalHalfFov, horizontalHalfFov), radians(8.0f));
    const float distance = (sceneRadius / std::sin(limitingHalfFov)) * 1.12f;
    const nova::Vec3 viewDirection = nova::normalize(nova::Vec3(0.72f, 0.50f, 1.0f));
    gCamera.position = center + viewDirection * distance;
    setCameraDirection(center - gCamera.position);
    gCamera.farPlane = std::max(180.0f, distance + sceneRadius * 4.0f);
}

void frameNewProjectView() {
    // Keep the starter object in the lower-middle of the view while exposing
    // a wide horizon, blue sky, cloud field and the sun disc above it.
    gCamera.fieldOfView = 65.0f;
    gCamera.nearPlane = 0.05f;
    gCamera.farPlane = 650.0f;
    gCamera.position = nova::Vec3(4.2f, 3.2f, 7.0f);
    const nova::Vec3 target(0.0f, 2.7f, 0.0f);
    setCameraDirection(target - gCamera.position);
}

void frameArenaView() {
    // This is a deliberately low, centered editor composition rather than an
    // isometric "fit everything" view. It keeps the pedestal, matched ramps,
    // portal and forward floor visible together on the landscape phone display.
    gCamera.fieldOfView = 50.0f;
    gCamera.nearPlane = 0.05f;
    gCamera.farPlane = 220.0f;
    gCamera.position = nova::Vec3(0.0f, 8.6f, 18.5f);
    const nova::Vec3 target(0.0f, 2.8f, -4.0f);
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
    nova::SceneObject* object = gScene.selected();

    if (object == nullptr) {
        return;
    }

    nova::Transform& transform = object->transform;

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

        return;
    }

    nova::Vec3 movement(deltaX, deltaY, deltaZ);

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

    // Frame the complete example scene for the first viewport render.
    frameAllObjects();

    if (!gRenderer.initialize()) {
        NOVA_LOG("Renderer initialization failed");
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

    applyShowFlags(30);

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
        if (gVisualScript.enabled) {
            if (!gVisualScriptStarted) {
                gVisualScriptRuntime.execute(gVisualScript, gScene, true, dt);
                gVisualScriptStarted = true;
            }
            gVisualScriptRuntime.execute(gVisualScript, gScene, false, dt);
        }
    }

    if (!gPaused) {
        if (gPlayMode) gRigidBodyWorld.step(gScene, gCustomMeshes, dt);
        updateGltfAnimationRuntime(dt, gPlayMode);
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
                gRenderer.uploadMesh(gSculptMeshId,gCustomMeshes[gSculptMeshId]);
                gSculptMeshDirty.store(false,std::memory_order_release);
            }
        }
    }

    gRenderer.beginFrame();
    gRenderer.render(gScene, gCamera);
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

    const nova::Vec3 target = selected->transform.position;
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

    // Damp pinch changes so zooming is gradual and controllable.
    const float gentleScale = 1.0f + (static_cast<float>(scale) - 1.0f) * 0.20f;
    gCamera.zoom(gentleScale);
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
        nova::PhysicsWorld::step(
            gScene,
            gCustomMeshes,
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

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSelect(
    JNIEnv*,
    jclass,
    jfloat screenX,
    jfloat screenY
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return JNI_FALSE;

    return selectObjectAt(
        static_cast<float>(screenX),
        static_cast<float>(screenY)
    ) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_novaingine_v2_NativeBridge_nativeFrameAll(
    JNIEnv*,
    jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return;
    frameAllObjects();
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
Java_com_novaingine_v2_NativeBridge_nativeSetPlayMode(JNIEnv*, jclass, jboolean playing) {
    std::lock_guard<std::mutex> lock(engineMutex);
    const bool nextPlayMode = playing == JNI_TRUE;
    if (gPlayMode && !nextPlayMode) gRigidBodyWorld.reset();
    gPlayMode = nextPlayMode;
    RendererSettings settings = gRenderer.getSettings();
    settings.showSelectionOutline = !gPlayMode;
    gRenderer.setSettings(settings);
    if (gPlayMode) gScene.deselect();
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetSelectedStatic(
    JNIEnv*, jclass, jboolean isStatic
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    nova::SceneObject* selected = gScene.selected();
    if (selected == nullptr) return JNI_FALSE;
    selected->isStatic = isStatic == JNI_TRUE;
    if (selected->isStatic) gRigidBodyWorld.removeBody(selected->id);
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetSelectedCollider(
    JNIEnv*, jclass, jint colliderType, jfloat radius, jfloat halfHeight
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    nova::SceneObject* selected = gScene.selected();
    if (!gInitialized || selected == nullptr || colliderType < 0 || colliderType > 3)
        return JNI_FALSE;
    if (colliderType == 3 &&
        (selected->isStatic == false ||
         gCustomMeshes.find(selected->id) == gCustomMeshes.end()))
        return JNI_FALSE;
    return gRigidBodyWorld.setCollider(selected->id,
            static_cast<nova::physics::ColliderType>(colliderType),
            static_cast<float>(radius), static_cast<float>(halfHeight))
            ? JNI_TRUE : JNI_FALSE;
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
    while (gSculptJobsPending.load(std::memory_order_acquire) != 0) {
        std::this_thread::yield();
    }
    std::lock_guard<std::mutex> sculptLock(gSculptDataMutex);

    const std::string temporaryPath = path + ".tmp";
    std::ofstream file(temporaryPath, std::ios::out | std::ios::trunc);
    if (!file) return JNI_FALSE;
    file << std::setprecision(9);
    file << "NOVA_PROJECT 2\n";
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
    const bool current = magic == "NOVA_PROJECT" && version == 2;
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

    std::lock_guard<std::mutex> lock(engineMutex);
    while (gSculptJobsPending.load(std::memory_order_acquire) != 0) {
        std::this_thread::yield();
    }
    std::lock_guard<std::mutex> sculptLock(gSculptDataMutex);
    recordUndo(true);
    gRenderer.releaseAllMeshes();
    gScene = std::move(loadedScene);
    if (current && selectedId != 0) gScene.select(selectedId);
    gUndoStack.clear();
    gRedoStack.clear();
    gCustomMeshes = std::move(loadedMeshes);
    gSculptMasks = std::move(loadedMasks);
    gSculptMesh = std::move(loadedSculpt);
    gSculptMeshId = current ? sculptMeshId : 0;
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
    for (const auto& entry : gCustomMeshes) {
        if (!gRenderer.uploadMesh(entry.first, entry.second)) return JNI_FALSE;
    }
    if (gSculptMesh) {
        if (!gSculptMesh->uploadChunks()) return JNI_FALSE;
    }
    gVerticalVelocity = 0.0f;
    gPhysicsEnabled = false;
    gPhysicsGrounded = false;
    gJumpWasPressed = false;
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
    if (gInitialized) gScene.select(static_cast<uint32_t>(objectId));
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeRenameSelectedObject(
    JNIEnv* env, jclass, jstring rawName
) {
    if (!rawName) return JNI_FALSE;
    const char* chars = env->GetStringUTFChars(rawName, nullptr);
    if (!chars) return JNI_FALSE;
    std::string name(chars);
    env->ReleaseStringUTFChars(rawName, chars);
    if (name.empty() || name.size() > 128) return JNI_FALSE;
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return JNI_FALSE;
    nova::SceneObject* object = gScene.selected();
    if (!object) return JNI_FALSE;
    object->name = name;
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeRenameObject(
    JNIEnv* env, jclass, jint objectId, jstring rawName
) {
    if (!rawName || objectId <= 0) return JNI_FALSE;
    const char* chars = env->GetStringUTFChars(rawName, nullptr);
    if (!chars) return JNI_FALSE;
    std::string name(chars);
    env->ReleaseStringUTFChars(rawName, chars);
    if (name.empty() || name.size() > 128) return JNI_FALSE;
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return JNI_FALSE;
    nova::SceneObject* object = gScene.find(static_cast<uint32_t>(objectId));
    if (!object) return JNI_FALSE;
    object->name = name;
    return JNI_TRUE;
}

JNIEXPORT jfloatArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetSelectedTransform(
    JNIEnv* env, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    jfloat values[9] = {};
    const nova::SceneObject* object = gScene.selected();
    if (object) {
        values[0] = object->transform.position.x;
        values[1] = object->transform.position.y;
        values[2] = object->transform.position.z;
        values[3] = object->transform.rotation.x;
        values[4] = object->transform.rotation.y;
        values[5] = object->transform.rotation.z;
        values[6] = object->transform.scale.x;
        values[7] = object->transform.scale.y;
        values[8] = object->transform.scale.z;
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
        const nova::Vec3& p = object->transform.position;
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
    jfloat values[16] = {};
    const nova::SceneObject* object = gScene.selected();
    if (gInitialized && object && gViewportWidth > 0 && gViewportHeight > 0) {
        const nova::Mat4 vp = multiplyMat4(
            gCamera.projectionMatrix((float)gViewportWidth/(float)gViewportHeight),
            gCamera.viewMatrix());
        const nova::Vec3 origin = object->transform.position;
        const nova::Vec3 points[4] = {
            origin, origin + nova::Vec3(1.0f,0.0f,0.0f),
            origin + nova::Vec3(0.0f,1.0f,0.0f),
            origin + nova::Vec3(0.0f,0.0f,1.0f)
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
    nova::SceneObject* object = gScene.selected();
    if (!object) return;
    recordUndo();
    object->transform.position = nova::Vec3(v[0], v[1], v[2]);
    object->transform.rotation = nova::Vec3(v[3], v[4], v[5]);
    object->transform.scale = nova::Vec3(
        std::max(0.01f, v[6]),
        std::max(0.01f, v[7]),
        std::max(0.01f, v[8])
    );
}


JNIEXPORT jboolean JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSetSelectedMaterialColor(
    JNIEnv*, jclass, jfloat redValue, jfloat greenValue, jfloat blueValue
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return JNI_FALSE;
    nova::SceneObject* object = gScene.selected();
    if (!object) return JNI_FALSE;
    const float red = std::clamp(static_cast<float>(redValue), 0.0f, 1.0f);
    const float green = std::clamp(static_cast<float>(greenValue), 0.0f, 1.0f);
    const float blue = std::clamp(static_cast<float>(blueValue), 0.0f, 1.0f);
    recordUndo();
    object->color = nova::Color(red, green, blue, 1.0f);
    object->material.baseColor = nova::Vec3(red, green, blue);
    return JNI_TRUE;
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
    nova::SceneObject* object=gScene.selected();
    if (!object) return;
    object->transform.position=nova::Vec3(v[0],v[1],v[2]);
    object->transform.rotation=nova::Vec3(v[3],v[4],v[5]);
    object->transform.scale=nova::Vec3(std::max(0.01f,v[6]),std::max(0.01f,v[7]),std::max(0.01f,v[8]));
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
        cgltf_validate(data) != cgltf_result_success) { cgltf_free(data); return -1; }

    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) { cgltf_free(data); return -1; }
    size_t imported = 0, totalVertices = 0;
    uint32_t firstImportedId = 0;
    float sceneMin[3]={
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max()
    };
    float sceneMax[3]={
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest()
    };
    recordUndo(true);
    struct GlbMeshInstance {
        const cgltf_mesh* mesh = nullptr;
        const cgltf_node* node = nullptr;
        cgltf_float world[16]{};
    };
    std::vector<GlbMeshInstance> instances;
    instances.reserve(std::min<cgltf_size>(data->nodes_count,200));

    // Import mesh instances from the active glTF scene, not merely the mesh
    // definitions. A single mesh may appear in multiple nodes with different
    // transforms, and every parent transform contributes to its world matrix.
    std::vector<const cgltf_node*> nodeStack;
    if(data->scene){
        for(cgltf_size i=data->scene->nodes_count;i>0;--i)
            nodeStack.push_back(data->scene->nodes[i-1]);
    }else{
        for(cgltf_size i=data->nodes_count;i>0;--i)
            if(data->nodes[i-1].parent==nullptr)nodeStack.push_back(&data->nodes[i-1]);
    }
    while(!nodeStack.empty()&&instances.size()<200){
        const cgltf_node* node=nodeStack.back();
        nodeStack.pop_back();
        if(!node)continue;
        if(node->mesh){
            GlbMeshInstance instance{};
            instance.mesh=node->mesh;
            instance.node=node;
            cgltf_node_transform_world(node,instance.world);
            instances.push_back(instance);
        }
        for(cgltf_size i=node->children_count;i>0;--i)
            nodeStack.push_back(node->children[i-1]);
    }

    // Some mesh-only GLBs omit a scene/node graph. Keep those assets importable
    // with an identity transform rather than silently dropping their geometry.
    if(instances.empty()){
        const cgltf_float identity[16]={
            1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1
        };
        for(cgltf_size mi=0;mi<data->meshes_count&&instances.size()<200;++mi){
            GlbMeshInstance instance{};
            instance.mesh=&data->meshes[mi];
            std::copy(identity,identity+16,instance.world);
            instances.push_back(instance);
        }
    }

    auto gltfRuntime=std::make_shared<nova::gltf::AssetRuntime>();
    gltfRuntime->nodes.resize(data->nodes_count);
    for(cgltf_size ni=0;ni<data->nodes_count;ni++){
        const cgltf_node& srcNode=data->nodes[ni];
        nova::gltf::NodePose& node=gltfRuntime->nodes[ni];
        node.parent=srcNode.parent?static_cast<int>(cgltf_node_index(data,srcNode.parent)):-1;
        if(srcNode.has_translation)
            node.translation=nova::Vec3(srcNode.translation[0],srcNode.translation[1],srcNode.translation[2]);
        if(srcNode.has_scale)
            node.scale=nova::Vec3(srcNode.scale[0],srcNode.scale[1],srcNode.scale[2]);
        if(srcNode.has_rotation)
            node.rotation={{srcNode.rotation[0],srcNode.rotation[1],srcNode.rotation[2],srcNode.rotation[3]}};
        node.usesMatrix=srcNode.has_matrix!=0;
        cgltf_node_transform_local(&srcNode,node.matrixLocal.m);
        const cgltf_float* weights=srcNode.weights;
        cgltf_size weightCount=srcNode.weights_count;
        if((!weights||weightCount==0)&&srcNode.mesh){
            weights=srcNode.mesh->weights;
            weightCount=srcNode.mesh->weights_count;
        }
        if(weights&&weightCount){
            node.morphWeights.assign(weights,weights+weightCount);
        }
    }
    nova::gltf::updateWorldMatrices(gltfRuntime->nodes);
    gltfRuntime->skins.reserve(data->skins_count);
    for(cgltf_size si=0;si<data->skins_count;si++){
        const cgltf_skin& sourceSkin=data->skins[si];
        nova::gltf::Skin skin;
        skin.jointNodes.reserve(sourceSkin.joints_count);
        skin.inverseBindMatrices.resize(sourceSkin.joints_count);
        for(cgltf_size ji=0;ji<sourceSkin.joints_count;ji++){
            const int jointNode=sourceSkin.joints[ji]
                    ?static_cast<int>(cgltf_node_index(data,sourceSkin.joints[ji])):-1;
            skin.jointNodes.push_back(jointNode);
            if(sourceSkin.inverse_bind_matrices&&ji<sourceSkin.inverse_bind_matrices->count){
                cgltf_float matrix[16]={};
                if(cgltf_accessor_read_float(sourceSkin.inverse_bind_matrices,ji,matrix,16)){
                    std::copy(matrix,matrix+16,skin.inverseBindMatrices[ji].m);
                }
            }
        }
        gltfRuntime->skins.push_back(std::move(skin));
    }
    gltfRuntime->animations.reserve(data->animations_count);
    for(cgltf_size ai=0;ai<data->animations_count;ai++){
        const cgltf_animation& sourceAnimation=data->animations[ai];
        nova::gltf::AnimationClip clip;
        clip.name=sourceAnimation.name?sourceAnimation.name:"Animation "+std::to_string(ai+1);
        clip.samplers.reserve(sourceAnimation.samplers_count);
        std::vector<size_t> samplerRemap(sourceAnimation.samplers_count,
                std::numeric_limits<size_t>::max());
        for(cgltf_size si=0;si<sourceAnimation.samplers_count;si++){
            const cgltf_animation_sampler& sourceSampler=sourceAnimation.samplers[si];
            nova::gltf::AnimationSampler sampler;
            if(!sourceSampler.input||!sourceSampler.output)continue;
            sampler.times.resize(sourceSampler.input->count);
            for(cgltf_size ti=0;ti<sourceSampler.input->count;ti++){
                cgltf_float t=0.0f;
                if(!cgltf_accessor_read_float(sourceSampler.input,ti,&t,1))t=0.0f;
                sampler.times[ti]=t;
                clip.duration=std::max(clip.duration,t);
            }
            const cgltf_size floatCount=cgltf_accessor_unpack_floats(sourceSampler.output,nullptr,0);
            if(floatCount==0||sampler.times.empty())continue;
            sampler.values.resize(floatCount);
            if(cgltf_accessor_unpack_floats(sourceSampler.output,sampler.values.data(),floatCount)!=floatCount)
                continue;
            sampler.interpolation=sourceSampler.interpolation==cgltf_interpolation_type_step?1
                    :sourceSampler.interpolation==cgltf_interpolation_type_cubic_spline?2:0;
            const size_t factor=sampler.interpolation==2?3u:1u;
            const size_t denominator=sampler.times.size()*factor;
            if(denominator==0||floatCount%denominator!=0)continue;
            sampler.components=floatCount/denominator;
            if(sampler.components==0)continue;
            samplerRemap[si]=clip.samplers.size();
            clip.samplers.push_back(std::move(sampler));
        }
        for(cgltf_size ci=0;ci<sourceAnimation.channels_count;ci++){
            const cgltf_animation_channel& sourceChannel=sourceAnimation.channels[ci];
            if(!sourceChannel.sampler||!sourceChannel.target_node)continue;
            const cgltf_size sourceSamplerIndex=cgltf_animation_sampler_index(&sourceAnimation,sourceChannel.sampler);
            const cgltf_size nodeIndex=cgltf_node_index(data,sourceChannel.target_node);
            if(sourceSamplerIndex>=samplerRemap.size()||
                    samplerRemap[sourceSamplerIndex]==std::numeric_limits<size_t>::max()||
                    nodeIndex>=gltfRuntime->nodes.size())continue;
            clip.channels.push_back(nova::gltf::AnimationChannel{
                samplerRemap[sourceSamplerIndex],static_cast<size_t>(nodeIndex),
                static_cast<int>(sourceChannel.target_path)
            });
        }
        if(!clip.samplers.empty()&&!clip.channels.empty())
            gltfRuntime->animations.push_back(std::move(clip));
    }
    gltfRuntime->bindPose=gltfRuntime->nodes;


    std::unordered_map<const cgltf_image*, nova::TexturePixels> decodedTextureCache;
    std::unordered_set<const cgltf_image*> failedTextureImages;
    auto decodeTextureView = [&](const cgltf_texture_view& view,
                                 nova::TexturePixels& destination,
                                 nova::TextureSamplerSettings& sampler,
                                 nova::TextureCoordinateSettings& coordinates) -> bool {
        if (!view.texture) return false;
        coordinates.texCoord = view.has_transform && view.transform.has_texcoord
                ? view.transform.texcoord : view.texcoord;
        if (view.has_transform) {
            coordinates.offsetX = view.transform.offset[0];
            coordinates.offsetY = view.transform.offset[1];
            coordinates.scaleX = view.transform.scale[0];
            coordinates.scaleY = view.transform.scale[1];
            coordinates.rotation = view.transform.rotation;
        }
        if (view.texture->sampler) {
            const cgltf_sampler& sourceSampler = *view.texture->sampler;
            if (sourceSampler.mag_filter != cgltf_filter_type_undefined)
                sampler.magFilter = static_cast<int>(sourceSampler.mag_filter);
            if (sourceSampler.min_filter != cgltf_filter_type_undefined)
                sampler.minFilter = static_cast<int>(sourceSampler.min_filter);
            if (sourceSampler.wrap_s != 0)
                sampler.wrapS = static_cast<int>(sourceSampler.wrap_s);
            if (sourceSampler.wrap_t != 0)
                sampler.wrapT = static_cast<int>(sourceSampler.wrap_t);
        }
        if (coordinates.texCoord < 0 || coordinates.texCoord > 1) {
            NOVA_LOG("glTF texture uses TEXCOORD_%d; only TEXCOORD_0 and TEXCOORD_1 are available",
                    coordinates.texCoord);
            coordinates.texCoord = 0;
        }
        const cgltf_image* image = view.texture->image;
        if (!image) image = view.texture->webp_image;
        if (!image) image = view.texture->basisu_image;
        if (!image || failedTextureImages.find(image) != failedTextureImages.end()) return false;
        const auto cached = decodedTextureCache.find(image);
        if (cached != decodedTextureCache.end()) {
            destination = cached->second;
            return true;
        }
        std::vector<uint8_t> encoded;
        nova::TexturePixels decoded;
        std::string decodeError;
        bool decodedOk = false;
        if (readGltfImageBytes(*image, path, encoded)) {
            if (nova::rendering::isKtx2File(encoded)) {
                decodedOk = nova::rendering::decodeKtx2GpuCompressed(
                        encoded, decoded, &decodeError);
                if (!decodedOk) {
                    std::string basisError;
                    decodedOk = nova::rendering::decodeBasisKtx2(
                            encoded, decoded, &basisError);
                    if (!decodedOk && !basisError.empty())
                        decodeError = basisError;
                }
            } else {
                decodedOk = decodeImageRgba(env, encoded, decoded);
                if (!decodedOk) decodeError = "Android BitmapFactory could not decode image bytes";
            }
        } else {
            decodeError = "Could not read embedded or external glTF image bytes";
        }
        if (!decodedOk) {
            failedTextureImages.insert(image);
            NOVA_LOG("GLB texture decode failed: %s", decodeError.c_str());
            return false;
        }
        decodedTextureCache.emplace(image, decoded);
        destination = std::move(decoded);
        return true;
    };

    for (size_t mi = 0; mi < instances.size() && imported < 200; ++mi) {
        const GlbMeshInstance& instance=instances[mi];
        if(!instance.mesh)continue;
        const bool reverseWinding=nova::gltf::NodeTransform::reversesWinding(instance.world);
        const cgltf_mesh& src = *instance.mesh;
        for (cgltf_size pi = 0; pi < src.primitives_count && imported < 200; ++pi) {
            const cgltf_primitive& prim = src.primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) continue;
            const cgltf_accessor *pos = nullptr, *norm = nullptr, *uv = nullptr, *uv1 = nullptr;
            for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
                const cgltf_attribute& at = prim.attributes[ai];
                if (at.type == cgltf_attribute_type_position) pos = at.data;
                else if (at.type == cgltf_attribute_type_normal) norm = at.data;
                else if (at.type == cgltf_attribute_type_texcoord && at.index == 0) uv = at.data;
                else if (at.type == cgltf_attribute_type_texcoord && at.index == 1) uv1 = at.data;
            }
            if (!pos || pos->count < 3 || pos->count > 250000 ||
                totalVertices + pos->count > 750000) continue;
            const size_t count = static_cast<size_t>(pos->count);
            // Bake the node hierarchy into vertices. Each primitive remains a
            // movable SceneObject, but no local node transform is lost at import.
            float minP[3]={
                std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max()
            };
            float maxP[3]={
                std::numeric_limits<float>::lowest(),
                std::numeric_limits<float>::lowest(),
                std::numeric_limits<float>::lowest()
            };
            bool valid = true;
            for (size_t i=0;i<count;i++) {
                cgltf_float sample[3]={0,0,0};
                float world[3]={0,0,0};
                if (!cgltf_accessor_read_float(pos,i,sample,3)) { valid=false; break; }
                const nova::Vec3 worldPoint=nova::gltf::NodeTransform::position(
                        instance.world,nova::Vec3(sample[0],sample[1],sample[2]));
                world[0]=worldPoint.x;world[1]=worldPoint.y;world[2]=worldPoint.z;
                for(int axis=0;axis<3;axis++) {
                    minP[axis]=std::min(minP[axis],world[axis]);
                    maxP[axis]=std::max(maxP[axis],world[axis]);
                }
            }
            if(!valid)continue;
            const float centerX=(minP[0]+maxP[0])*0.5f;
            const float centerY=(minP[1]+maxP[1])*0.5f;
            const float centerZ=(minP[2]+maxP[2])*0.5f;
            nova::Mesh mesh;
            mesh.reserve(count, prim.indices ? static_cast<size_t>(prim.indices->count) : count * 3);
            valid = true;
            for (size_t i = 0; i < count; ++i) {
                cgltf_float p[3]={0,0,0}, n[3]={0,1,0}, t[2]={0,0}, t1[2]={0,0};
                float world[3]={0,0,0};
                if (!cgltf_accessor_read_float(pos, i, p, 3)) { valid=false; break; }
                const nova::Vec3 worldPoint=nova::gltf::NodeTransform::position(
                        instance.world,nova::Vec3(p[0],p[1],p[2]));
                world[0]=worldPoint.x;world[1]=worldPoint.y;world[2]=worldPoint.z;
                if (norm) cgltf_accessor_read_float(norm, i, n, 3);
                if (uv) cgltf_accessor_read_float(uv, i, t, 2);
                if (uv1) cgltf_accessor_read_float(uv1, i, t1, 2);
                const nova::Vec3 worldNormal=norm
                        ?nova::gltf::NodeTransform::normal(instance.world,nova::Vec3(n[0],n[1],n[2]))
                        :nova::Vec3(0,1,0);
                mesh.addVertex(nova::Vertex(nova::Vec3(
                    world[0]-centerX,world[1]-centerY,world[2]-centerZ
                ),worldNormal,t[0],t[1],t1[0],t1[1]));
            }
            if (!valid) continue;
            if (prim.indices) {
                const size_t ic = static_cast<size_t>(prim.indices->count);
                if (ic < 3 || ic > 750000 || ic % 3) continue;
                for (size_t i=0; i<ic; i+=3) {
                    cgltf_size a=cgltf_accessor_read_index(prim.indices,i);
                    cgltf_size b=cgltf_accessor_read_index(prim.indices,i+1);
                    cgltf_size d=cgltf_accessor_read_index(prim.indices,i+2);
                    if (a>=count || b>=count || d>=count) { valid=false; break; }
                    if(reverseWinding)std::swap(b,d);
                    mesh.addTriangle(static_cast<uint32_t>(a),static_cast<uint32_t>(b),static_cast<uint32_t>(d));
                }
            } else {
                if (count % 3) continue;
                for (size_t i=0;i<count;i+=3)
                    mesh.addTriangle(static_cast<uint32_t>(i),static_cast<uint32_t>(i+1),static_cast<uint32_t>(i+2));
            }
            if (!valid || !mesh.isValid()) continue;
            if (!norm) mesh.recalculateNormals();
            nova::Color color(0.72f,0.74f,0.78f,1.0f);
            float roughness=0.65f, metallic=0.0f;
            nova::MaterialTextureSet materialTextures;
            bool hasMaterialTextures = false;
            if (prim.material) {
                const auto& m=prim.material->pbr_metallic_roughness;
                auto toSrgb = [](float linear) {
                    return std::pow(std::clamp(linear, 0.0f, 1.0f), 1.0f / 2.2f);
                };
                color=nova::Color(toSrgb(m.base_color_factor[0]),
                        toSrgb(m.base_color_factor[1]),
                        toSrgb(m.base_color_factor[2]),m.base_color_factor[3]);
                roughness=std::clamp(m.roughness_factor,0.04f,1.0f);
                metallic=std::clamp(m.metallic_factor,0.0f,1.0f);
                hasMaterialTextures |= decodeTextureView(m.base_color_texture,
                        materialTextures.baseColor, materialTextures.baseColorSampler,
                        materialTextures.baseColorCoordinates);
                hasMaterialTextures |= decodeTextureView(m.metallic_roughness_texture,
                        materialTextures.metallicRoughness,
                        materialTextures.metallicRoughnessSampler,
                        materialTextures.metallicRoughnessCoordinates);
                hasMaterialTextures |= decodeTextureView(prim.material->normal_texture,
                        materialTextures.normal, materialTextures.normalSampler,
                        materialTextures.normalCoordinates);
                hasMaterialTextures |= decodeTextureView(prim.material->emissive_texture,
                        materialTextures.emissive, materialTextures.emissiveSampler,
                        materialTextures.emissiveCoordinates);
                materialTextures.normalScale = std::clamp(
                        prim.material->normal_texture.scale, 0.0f, 2.0f);
                materialTextures.emissiveFactor = nova::Vec3(
                        prim.material->emissive_factor[0],
                        prim.material->emissive_factor[1],
                        prim.material->emissive_factor[2]);
                hasMaterialTextures = hasMaterialTextures ||
                        materialTextures.emissiveFactor.x > 0.0f ||
                        materialTextures.emissiveFactor.y > 0.0f ||
                        materialTextures.emissiveFactor.z > 0.0f;
            }
            std::string name=instance.node&&instance.node->name
                    ?instance.node->name:(src.name?src.name:"Blender Mesh");
            if (src.primitives_count>1) name += " "+std::to_string(pi+1);
            nova::Transform transform;
            transform.position=nova::Vec3(centerX,centerY,centerZ);
            uint32_t id=gScene.addObject(name,nova::PrimitiveType::Cube,transform,color);
            nova::SceneObject* object=gScene.find(id);
            if(!object)continue;

            // Keep source-space geometry and deformation metadata beside the
            // rendered mesh. The renderer receives evaluated CPU vertices, while
            // this asset retains bind-pose data for animation and morph playback.
            nova::gltf::PrimitiveRuntime runtimePrimitive;
            runtimePrimitive.objectId=id;
            runtimePrimitive.nodeIndex=instance.node
                    ?static_cast<int>(cgltf_node_index(data,instance.node)):-1;
            runtimePrimitive.skinIndex=instance.node&&instance.node->skin
                    ?static_cast<int>(cgltf_skin_index(data,instance.node->skin)):-1;
            runtimePrimitive.objectOrigin=nova::Vec3(centerX,centerY,centerZ);
            runtimePrimitive.baseMesh.reserve(count,mesh.indexCount());
            runtimePrimitive.sourcePositions.reserve(count);
            runtimePrimitive.sourceNormals.reserve(count);
            const auto& triangleIndices=mesh.getIndices();
            for(size_t vi=0;vi<count;vi++){
                cgltf_float p[3]={0,0,0},n[3]={0,1,0},uv0[2]={0,0},uv1Values[2]={0,0};
                if(!cgltf_accessor_read_float(pos,vi,p,3)){valid=false;break;}
                if(norm)cgltf_accessor_read_float(norm,vi,n,3);
                if(uv)cgltf_accessor_read_float(uv,vi,uv0,2);
                if(uv1)cgltf_accessor_read_float(uv1,vi,uv1Values,2);
                const nova::Vec3 sourcePosition(p[0],p[1],p[2]);
                const nova::Vec3 sourceNormal(n[0],n[1],n[2]);
                runtimePrimitive.sourcePositions.push_back(sourcePosition);
                runtimePrimitive.sourceNormals.push_back(sourceNormal);
                runtimePrimitive.baseMesh.addVertex(nova::Vertex(sourcePosition,sourceNormal,
                        uv0[0],uv0[1],uv1Values[0],uv1Values[1]));
            }
            if(!valid||runtimePrimitive.sourcePositions.size()!=count){
                gScene.removeObject(id);
                continue;
            }
            for(size_t ti=0;ti+2<triangleIndices.size();ti+=3)
                runtimePrimitive.baseMesh.addTriangle(triangleIndices[ti],triangleIndices[ti+1],triangleIndices[ti+2]);
            if(!norm){
                runtimePrimitive.baseMesh.recalculateNormals();
                const auto& corrected=runtimePrimitive.baseMesh.getVertices();
                for(size_t vi=0;vi<corrected.size();vi++)
                    runtimePrimitive.sourceNormals[vi]=corrected[vi].normal;
            }

            const cgltf_accessor *joints0=nullptr,*weights0=nullptr,*joints1=nullptr,*weights1=nullptr;
            for(cgltf_size ai=0;ai<prim.attributes_count;ai++){
                const cgltf_attribute& at=prim.attributes[ai];
                if(at.type==cgltf_attribute_type_joints&&at.index==0)joints0=at.data;
                else if(at.type==cgltf_attribute_type_weights&&at.index==0)weights0=at.data;
                else if(at.type==cgltf_attribute_type_joints&&at.index==1)joints1=at.data;
                else if(at.type==cgltf_attribute_type_weights&&at.index==1)weights1=at.data;
            }
            runtimePrimitive.influences.resize(count);
            for(size_t vi=0;vi<count;vi++){
                nova::gltf::JointInfluence& influence=runtimePrimitive.influences[vi];
                cgltf_uint jointValues[4]={0,0,0,0};
                cgltf_float weightValues[4]={0,0,0,0};
                if(joints0&&weights0&&cgltf_accessor_read_uint(joints0,vi,jointValues,4)
                        &&cgltf_accessor_read_float(weights0,vi,weightValues,4)){
                    for(int slot=0;slot<4;slot++){
                        influence.joints[slot]=static_cast<uint16_t>(
                                std::min<cgltf_uint>(jointValues[slot],65535u));
                        influence.weights[slot]=std::max(0.0f,weightValues[slot]);
                    }
                }
                if(joints1&&weights1&&cgltf_accessor_read_uint(joints1,vi,jointValues,4)
                        &&cgltf_accessor_read_float(weights1,vi,weightValues,4)){
                    for(int slot=0;slot<4;slot++){
                        influence.joints[slot+4]=static_cast<uint16_t>(
                                std::min<cgltf_uint>(jointValues[slot],65535u));
                        influence.weights[slot+4]=std::max(0.0f,weightValues[slot]);
                    }
                }
            }

            runtimePrimitive.morphTargets.reserve(prim.targets_count);
            for(cgltf_size targetIndex=0;targetIndex<prim.targets_count;targetIndex++){
                const cgltf_morph_target& sourceTarget=prim.targets[targetIndex];
                const cgltf_accessor* positionDelta=nullptr;
                const cgltf_accessor* normalDelta=nullptr;
                for(cgltf_size ai=0;ai<sourceTarget.attributes_count;ai++){
                    const cgltf_attribute& at=sourceTarget.attributes[ai];
                    if(at.type==cgltf_attribute_type_position)positionDelta=at.data;
                    else if(at.type==cgltf_attribute_type_normal)normalDelta=at.data;
                }
                nova::gltf::MorphTarget target;
                target.positionDeltas.resize(count);
                target.normalDeltas.resize(count);
                for(size_t vi=0;vi<count;vi++){
                    cgltf_float delta[3]={0,0,0};
                    if(positionDelta&&vi<positionDelta->count
                            &&cgltf_accessor_read_float(positionDelta,vi,delta,3))
                        target.positionDeltas[vi]=nova::Vec3(delta[0],delta[1],delta[2]);
                    delta[0]=delta[1]=delta[2]=0.0f;
                    if(normalDelta&&vi<normalDelta->count
                            &&cgltf_accessor_read_float(normalDelta,vi,delta,3))
                        target.normalDeltas[vi]=nova::Vec3(delta[0],delta[1],delta[2]);
                }
                runtimePrimitive.morphTargets.push_back(std::move(target));
            }
            const cgltf_float* defaultWeights=nullptr;
            cgltf_size defaultWeightCount=0;
            if(instance.node&&instance.node->weights&&instance.node->weights_count){
                defaultWeights=instance.node->weights;
                defaultWeightCount=instance.node->weights_count;
            }else if(src.weights&&src.weights_count){
                defaultWeights=src.weights;
                defaultWeightCount=src.weights_count;
            }
            if(defaultWeights&&defaultWeightCount)
                runtimePrimitive.defaultMorphWeights.assign(defaultWeights,
                        defaultWeights+std::min(defaultWeightCount,prim.targets_count));
            if(runtimePrimitive.skinIndex >= 0 ||
               !runtimePrimitive.morphTargets.empty() ||
               !gltfRuntime->animations.empty()) {
                const nova::Vec3 extent = runtimePrimitive.baseMesh.getBounds().extent();
                const float longestAxis = std::max(extent.x,
                        std::max(extent.y, extent.z));
                if (longestAxis > 1.0e-5f) {
                    nova::gltf::PrimitiveLodRuntime medium;
                    if (nova::gltf::buildDeformationLod(runtimePrimitive, 18.0f,
                            longestAxis * 0.015f, medium) &&
                        medium.baseMesh.triangleCount() <
                            runtimePrimitive.baseMesh.triangleCount() * 9 / 10) {
                        runtimePrimitive.lods.push_back(std::move(medium));
                    }
                    nova::gltf::PrimitiveLodRuntime coarse;
                    if (nova::gltf::buildDeformationLod(runtimePrimitive, 36.0f,
                            longestAxis * 0.045f, coarse) &&
                        coarse.baseMesh.triangleCount() <
                            runtimePrimitive.baseMesh.triangleCount() * 8 / 10 &&
                        (runtimePrimitive.lods.empty() ||
                         coarse.baseMesh.triangleCount() <
                            runtimePrimitive.lods.back().baseMesh.triangleCount())) {
                        runtimePrimitive.lods.push_back(std::move(coarse));
                    }
                }
            }

            gltfRuntime->primitives.push_back(std::move(runtimePrimitive));
            mesh=nova::gltf::deformPrimitive(*gltfRuntime,gltfRuntime->primitives.back());
            if(!mesh.isValid()||!gRenderer.uploadMesh(id,mesh)){
                gRenderer.releaseMesh(id);
                gScene.removeObject(id);
                gltfRuntime->primitives.pop_back();
                continue;
            }
            gCustomMeshes[id] = mesh;

            // Static, non-deforming imports get two simplified render LODs.
            // Skeleton and morph assets remain at full detail until their
            // deformed vertex streams have matching LOD data.
            const nova::gltf::PrimitiveRuntime& importedPrimitive =
                    gltfRuntime->primitives.back();
            if (gltfRuntime->animations.empty() &&
                importedPrimitive.skinIndex < 0 &&
                importedPrimitive.morphTargets.empty()) {
                const nova::Bounds& bounds = mesh.getBounds();
                const nova::Vec3 extent = bounds.extent();
                const float longestAxis = std::max(extent.x,
                        std::max(extent.y, extent.z)) * 2.0f;
                if (longestAxis > 1.0e-4f) {
                    std::vector<MeshLodLevel> levels;
                    levels.push_back(MeshLodLevel{0.0f, mesh});
                    nova::Mesh medium = nova::rendering::generateVertexClusterLod(
                            mesh, longestAxis * 0.018f);
                    if (medium.isValid() &&
                        medium.vertexCount() < mesh.vertexCount() * 9 / 10 &&
                        medium.triangleCount() < mesh.triangleCount()) {
                        levels.push_back(MeshLodLevel{18.0f, std::move(medium)});
                    }
                    const nova::Mesh& mediumSource = levels.size() > 1
                            ? levels.back().mesh : mesh;
                    nova::Mesh coarse = nova::rendering::generateVertexClusterLod(
                            mesh, longestAxis * 0.045f);
                    if (coarse.isValid() &&
                        coarse.vertexCount() < mediumSource.vertexCount() * 9 / 10 &&
                        coarse.triangleCount() < mediumSource.triangleCount()) {
                        levels.push_back(MeshLodLevel{36.0f, std::move(coarse)});
                    }
                    if (levels.size() > 1) gRenderer.setMeshLODs(id, levels);
                }
            } else if (!importedPrimitive.lods.empty()) {
                std::vector<MeshLodLevel> levels;
                levels.push_back(MeshLodLevel{0.0f, mesh, {}});
                for (const nova::gltf::PrimitiveLodRuntime& lod : importedPrimitive.lods) {
                    nova::Mesh lodMesh = nova::gltf::deformPrimitive(*gltfRuntime, lod);
                    if (lodMesh.isValid())
                        levels.push_back(MeshLodLevel{
                            lod.switchDistance, std::move(lodMesh), {}});
                }
                if (levels.size() > 1) gRenderer.setMeshLODs(id, levels);
            }

            object->material.baseColor=nova::Vec3(color.r,color.g,color.b);
            object->material.roughness=roughness;
            object->material.metallic=metallic;
            if (prim.material) {
                object->material.alphaMode =
                        prim.material->alpha_mode == cgltf_alpha_mode_mask
                        ? nova::MaterialAlphaMode::Mask
                        : prim.material->alpha_mode == cgltf_alpha_mode_blend
                        ? nova::MaterialAlphaMode::Blend
                        : nova::MaterialAlphaMode::Opaque;
                object->material.alphaCutoff = std::clamp(
                        prim.material->alpha_cutoff, 0.0f, 1.0f);
                object->material.doubleSided = prim.material->double_sided != 0;
            }
            if (hasMaterialTextures &&
                !gRenderer.uploadMaterialTextures(id, materialTextures)) {
                NOVA_LOG("GLB material textures could not be uploaded for object %u", id);
            }
            if(firstImportedId==0)firstImportedId=id;
            for(int axis=0;axis<3;axis++) {
                sceneMin[axis]=std::min(sceneMin[axis],minP[axis]);
                sceneMax[axis]=std::max(sceneMax[axis],maxP[axis]);
            }
            totalVertices+=count;
            ++imported;
        }
    }
    cgltf_free(data);
    if (!imported) return 0;
    const nova::gltf::AssetValidation assetValidation =
            nova::gltf::validateAssetRuntime(*gltfRuntime);
    if (!assetValidation.valid) {
        NOVA_LOG("GLB animation validation failed for asset %u: %s",
                firstImportedId, assetValidation.message.c_str());
    }
    if(firstImportedId!=0&&assetValidation.valid&&
            (!gltfRuntime->animations.empty()||!gltfRuntime->skins.empty())){
        gGltfRuntimeAssets[firstImportedId]=gltfRuntime;
    }else if(firstImportedId!=0&&assetValidation.valid){
        bool hasMorphs=false;
        for(const auto& primitive:gltfRuntime->primitives)
            if(!primitive.morphTargets.empty()){hasMorphs=true;break;}
        if(hasMorphs)gGltfRuntimeAssets[firstImportedId]=gltfRuntime;
    }
    if(firstImportedId!=0)gScene.select(firstImportedId);
    const nova::Vec3 target(
        (sceneMin[0]+sceneMax[0])*0.5f,
        (sceneMin[1]+sceneMax[1])*0.5f,
        (sceneMin[2]+sceneMax[2])*0.5f
    );
    const nova::Vec3 halfExtent(
        (sceneMax[0]-sceneMin[0])*0.5f,
        (sceneMax[1]-sceneMin[1])*0.5f,
        (sceneMax[2]-sceneMin[2])*0.5f
    );
    const float radius=std::max(nova::length(halfExtent),0.5f);
    const float distance=std::max(radius*2.8f,4.0f);
    gCamera.position=target+nova::Vec3(distance*0.55f,distance*0.45f,distance);
    setCameraDirection(target-gCamera.position);
    return static_cast<jint>(imported);
}

JNIEXPORT jstring JNICALL
Java_com_novaingine_v2_NativeBridge_nativeRunSkeletalAnimationSelfTest(
    JNIEnv* env, jclass
) {
    std::string report;
    const bool passed = nova::gltf::runSkeletalAnimationSmokeTest(&report);
    if (!passed && report.empty()) report = "FAIL: skeletal animation smoke test failed";
    return env->NewStringUTF(report.c_str());
}

JNIEXPORT jobjectArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetGLBAnimationDiagnostics(
    JNIEnv* env, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    jclass stringClass = env->FindClass("java/lang/String");
    if (!stringClass) return nullptr;
    std::vector<uint32_t> ids;
    ids.reserve(gGltfRuntimeAssets.size());
    for (const auto& entry : gGltfRuntimeAssets) ids.push_back(entry.first);
    std::sort(ids.begin(), ids.end());
    const jsize count = static_cast<jsize>(ids.size());
    jobjectArray output = env->NewObjectArray(std::max<jsize>(count, 1),
            stringClass, nullptr);
    if (!output) {
        env->DeleteLocalRef(stringClass);
        return nullptr;
    }
    if (ids.empty()) {
        jstring empty = env->NewStringUTF(
                "No animated or morphed GLB asset is loaded. Import an animated GLB first.");
        env->SetObjectArrayElement(output, 0, empty);
        env->DeleteLocalRef(empty);
    } else {
        for (jsize i = 0; i < count; ++i) {
            const uint32_t id = ids[static_cast<size_t>(i)];
            const auto found = gGltfRuntimeAssets.find(id);
            if (found == gGltfRuntimeAssets.end() || !found->second) continue;
            const nova::gltf::AssetValidation report =
                    nova::gltf::validateAssetRuntime(*found->second);
            nova::gltf::ImportedPlaybackValidation playback;
            if (report.valid)
                playback = nova::gltf::validateImportedAnimationPlayback(*found->second);
            const std::string line = std::string("Object ") + std::to_string(id) +
                    (report.valid ? " — PASS" : " — FAIL") +
                    " | " + report.message +
                    " | Nodes " + std::to_string(report.nodeCount) +
                    " | Joints " + std::to_string(report.jointCount) +
                    " | Meshes " + std::to_string(report.primitiveCount) +
                    " | Clips " + std::to_string(report.animationCount) +
                    " | Imported playback " + (playback.valid ? "PASS" : "FAIL") +
                    " (" + playback.message + ")" +
                    " | Samples " + std::to_string(playback.primitiveSamples) +
                    " | Max pose delta " + std::to_string(playback.maximumPoseDelta);
            jstring value = env->NewStringUTF(line.c_str());
            env->SetObjectArrayElement(output, i, value);
            env->DeleteLocalRef(value);
        }
    }
    env->DeleteLocalRef(stringClass);
    return output;
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeClearMeshyImported(
    JNIEnv*, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    if (!gInitialized) return -1;

    std::vector<uint32_t> removeIds;
    for (const nova::SceneObject& object : gScene.getObjects()) {
        if (object.name.rfind("Meshy3D: ", 0) == 0) {
            removeIds.push_back(object.id);
        }
    }
    if (removeIds.empty()) return 0;

    recordUndo(true);
    for (uint32_t id : removeIds) {
        gRenderer.releaseMesh(id);
        gScene.removeObject(id);
        gCustomMeshes.erase(id);
        gSculptMasks.erase(id);
    }
    gScene.deselect();
    return static_cast<jint>(removeIds.size());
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
        { std::lock_guard<std::mutex> qlock(gSculptQueueMutex); gSculptQueue.clear(); }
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
        { std::lock_guard<std::mutex> qlock(gSculptQueueMutex); gSculptQueue.clear(); }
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
    { std::lock_guard<std::mutex> qlock(gSculptQueueMutex); gSculptQueue.clear(); }
    { std::lock_guard<std::mutex> dataLock(gSculptDataMutex); gSculptMesh.reset(); }
    gSculptMeshDirty.store(false,std::memory_order_release);
    gSculptMaskDirty.store(false,std::memory_order_release);
    gSculptStrokeActive = false;
    gHasPreviousSculptHit = false;
    gSculptMode = true;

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
    if(id==0||gCustomMeshes.find(id)==gCustomMeshes.end())return;
    recordUndo(true);
    gSculptStrokeActive=true;
    gHasPreviousSculptHit=false;
    enqueueSculptJob(SculptDabJob{nova::Vec3(),nova::Vec3(),nova::Vec3(),nova::SculptMesh::Brush{},true,false});
}

JNIEXPORT jint JNICALL
Java_com_novaingine_v2_NativeBridge_nativeSculptAtScreen(
    JNIEnv*, jclass, jfloat screenX, jfloat screenY,
    jfloat radiusValue, jfloat strengthValue, jint brushValue,
    jfloat falloffValue, jint symmetryAxisValue, jboolean subtractValue,
    jfloat pressureValue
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
    nova::SculptMesh::Brush brush;
    brush.radius=std::clamp(sculptLocalRadius((float)radiusValue,object->transform),0.02f,8.0f);
    brush.strength=std::clamp((float)strengthValue,0.0f,1.0f);
    brush.hardness=std::clamp((float)falloffValue,0.0f,1.0f);
    brush.pressure=std::clamp((float)pressureValue,0.0f,1.0f);
    brush.type=std::clamp((int)brushValue,0,24);
    brush.symmetryAxis=std::clamp((int)symmetryAxisValue,-1,2);
    brush.subtract=subtractValue==JNI_TRUE;

    if(!gHasPreviousSculptHit) {
        enqueueSculptJob(SculptDabJob{hit.point,hit.normal,nova::Vec3(),brush,false,false});
    } else {
        nova::Vec3 segment=hit.point-gPreviousSculptHit;
        nova::Vec3 view=ray;
        segment=segment-view*nova::dot(segment,view);
        float distance=nova::length(hit.point-gPreviousSculptHit);
        float spacing=std::max(0.005f,brush.radius*0.25f);
        int steps=std::clamp((int)std::ceil(distance/spacing),1,128);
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

JNIEXPORT jfloatArray JNICALL
Java_com_novaingine_v2_NativeBridge_nativeGetRendererMetrics(
    JNIEnv* env, jclass
) {
    std::lock_guard<std::mutex> lock(engineMutex);
    const RendererStatistics& stats = gRenderer.statistics();
    const jfloat values[11] = {
        stats.fps,
        stats.frameTimeMs,
        stats.cpuRenderTimeMs,
        stats.shadowPassTimeMs,
        stats.scenePassTimeMs,
        static_cast<jfloat>(stats.visibleObjects),
        static_cast<jfloat>(stats.culledObjects),
        static_cast<jfloat>(stats.lodTransitions),
        static_cast<jfloat>(stats.drawCalls),
        static_cast<jfloat>(stats.triangles),
        static_cast<jfloat>(stats.gpuMemoryBytes) / (1024.0f * 1024.0f)
    };
    jfloatArray result = env->NewFloatArray(11);
    if (result) env->SetFloatArrayRegion(result, 0, 11, values);
    return result;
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
    { std::lock_guard<std::mutex> qlock(gSculptQueueMutex); gSculptQueue.clear(); }
    gSculptMeshDirty.store(false, std::memory_order_release);
    gSculptMaskDirty.store(false, std::memory_order_release);
    gSculptMeshId = 0;
    gRenderer.setSculptCursor(false, nova::Vec3(), nova::Vec3(0,1,0), 0.18f);
    gScene.clear();
    // A new level is an empty, lit editor environment rather than a black screen:
    // keep the procedural sky visible and provide a neutral ground surface.
    RendererSettings emptyLevelSettings = gRenderer.getSettings();
    emptyLevelSettings.showSky = true;
    emptyLevelSettings.showGrid = false;
    emptyLevelSettings.showShadows = true;
    gRenderer.setSettings(emptyLevelSettings);
    gRenderer.setViewMode(0);
    nova::Transform groundTransform;
    groundTransform.position = nova::Vec3(0.0f, -0.12f, 0.0f);
    // A very large world floor: it extends beyond the normal editor view
    // so the viewport never shows a small test platform or a floating cube.
    groundTransform.scale = nova::Vec3(400.0f, 0.20f, 400.0f);
    const nova::Color groundColor(0.39f, 0.41f, 0.44f, 1.0f);
    const uint32_t groundId = gScene.addObject(
        "Ground", nova::PrimitiveType::Cube, groundTransform, groundColor
    );
    if (nova::SceneObject* ground = gScene.find(groundId)) {
        ground->material.baseColor = nova::Vec3(groundColor.r, groundColor.g, groundColor.b);
        ground->material.roughness = 0.94f;
        ground->material.metallic = 0.0f;
    }

    // Meshy3D starts each new project with a visible, selectable default cube.
    nova::Transform cubeTransform;
    // The starter cube rests directly on the ground surface.
    cubeTransform.position = nova::Vec3(0.0f, 0.50f, 0.0f);
    cubeTransform.scale = nova::Vec3(1.0f, 1.0f, 1.0f);
    const nova::Color cubeColor(0.72f, 0.76f, 0.82f, 1.0f);
    const uint32_t cubeId = gScene.addObject(
        "Cube", nova::PrimitiveType::Cube, cubeTransform, cubeColor
    );
    if (nova::SceneObject* cube = gScene.find(cubeId)) {
        cube->material.baseColor = nova::Vec3(cubeColor.r, cubeColor.g, cubeColor.b);
        cube->material.roughness = 0.72f;
        cube->material.metallic = 0.0f;
    }
    // A new project opens with its starter cube selected, ready for the
    // transform gizmo and Details panel as soon as the user enters the editor.
    gScene.select(cubeId);

    gCustomMeshes.clear();
    gSculptMasks.clear();
    gVisualScript = nova::VisualScript();
    gVisualScriptStarted = false;
    gUndoStack.clear();
    gRedoStack.clear();
    gRenderer.releaseAllMeshes();

    // Frame the starter cube, not the 200-unit ground slab. This aims the
    // camera downward at the object and guarantees a visible first viewport.
    frameNewProjectView();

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
    { std::lock_guard<std::mutex> qlock(gSculptQueueMutex); gSculptQueue.clear(); }
    gSculptMeshDirty.store(false,std::memory_order_release);
    gSculptMeshId = 0;
    gRenderer.setSculptCursor(false, nova::Vec3(), nova::Vec3(0,1,0), 0.18f);
    nova::SceneFactory::buildDefaultScene(gScene);
    // The Arena Example always opens in the clean lit editor view, regardless
    // of the view mode or show flags used in the previously open project.
    gRenderer.setViewMode(0);
    applyShowFlags(30); // shadows, sky, characters and statistics; editor grid off.
    gCustomMeshes.clear();
    gSculptMasks.clear();
    gRenderer.releaseAllMeshes();
    frameAllObjects();
    // Override the generic bounding-box view with the authored front-facing
    // arena composition. New Project continues to use frameAllObjects().
    frameArenaView();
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
    if (gSculptJobsPending.load(std::memory_order_acquire) != 0) return -2;

    std::lock_guard<std::mutex> dataLock(gSculptDataMutex);
    if (!gSculptMesh) return -3;
    recordUndo(true);
    if (!gSculptMesh->subdivideOnce()) return -3;

    nova::Mesh refined;
    if (!gSculptMesh->toMesh(refined) || !refined.isValid()) return -4;
    if (!gRenderer.uploadMesh(gSculptMeshId, refined)) return -5;
    gCustomMeshes[gSculptMeshId] = std::move(refined);
    gSculptMasks[gSculptMeshId] = gSculptMesh->mask;
    gSculptMeshDirty.store(false, std::memory_order_release);
    gSculptMaskDirty.store(false, std::memory_order_release);
    return 1;
}

} // extern "C"
