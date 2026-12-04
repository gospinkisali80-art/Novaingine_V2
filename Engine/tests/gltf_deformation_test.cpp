#include <cassert>
#include <cmath>
#include "../src/Animation/GltfDeformation.h"

static bool near(float a,float b,float epsilon=1.0e-4f){
    return std::fabs(a-b)<=epsilon;
}

int main(){
    using namespace nova;
    using namespace nova::gltf;

    Mat4 joint;
    joint.m[12]=2.0f;
    JointInfluence one;
    one.joints[0]=0;
    one.weights[0]=1.0f;
    const DeformedVertex skinned=deformVertex(
        Vec3(1,0,0),Vec3(0,1,0),one,{joint},Mat4{},Vec3(),
        {},{},0);
    assert(near(skinned.position.x,3.0f));
    assert(near(skinned.position.y,0.0f));
    assert(near(skinned.normal.y,1.0f));

    Mat4 jointB;
    jointB.m[13]=4.0f;
    JointInfluence blended;
    blended.joints[0]=0;blended.weights[0]=0.25f;
    blended.joints[1]=1;blended.weights[1]=0.75f;
    const DeformedVertex blend=deformVertex(
        Vec3(0,0,0),Vec3(0,0,1),blended,{joint,jointB},Mat4{},Vec3(),
        {},{},0);
    assert(near(blend.position.x,0.5f));
    assert(near(blend.position.y,3.0f));

    MorphTarget morph;
    morph.positionDeltas.push_back(Vec3(0,0,2));
    morph.normalDeltas.push_back(Vec3(0,1,0));
    const DeformedVertex morphed=deformVertex(
        Vec3(1,0,0),Vec3(0,0,1),JointInfluence{}, {},
        Mat4{},Vec3(),{morph},{0.5f},0);
    assert(near(morphed.position.x,1.0f));
    assert(near(morphed.position.z,1.0f));
    assert(morphed.normal.y>0.4f&&morphed.normal.z>0.8f);

    NodePose root;
    root.translation=Vec3(3,0,0);
    NodePose child;
    child.parent=0;
    child.translation=Vec3(0,2,0);
    std::vector<NodePose> nodes{root,child};
    updateWorldMatrices(nodes);
    const Vec3 childOrigin=transformPoint(nodes[1].world,Vec3());
    assert(near(childOrigin.x,3.0f)&&near(childOrigin.y,2.0f));

    AssetRuntime asset;
    asset.nodes={root};
    asset.bindPose=asset.nodes;
    AnimationSampler sampler;
    sampler.times={0.0f,1.0f};
    sampler.values={0.0f,0.0f,0.0f, 2.0f,0.0f,0.0f};
    sampler.components=3;
    sampler.interpolation=0;
    AnimationClip clip;
    clip.duration=1.0f;
    clip.samplers.push_back(sampler);
    clip.channels.push_back(AnimationChannel{0,0,1});
    asset.animations.push_back(clip);
    asset.playing=true;
    applyAnimation(asset,0.5f,true);
    assert(near(asset.nodes[0].translation.x,1.0f));
    // Delta time accumulates: 0.5 s + 0.25 s = 0.75 s, halfway
    // between the 0 s and 1 s keys only on the first sample.
    applyAnimation(asset,0.25f,true);
    assert(near(asset.animationTime,0.75f));
    assert(near(asset.nodes[0].translation.x,1.5f));

    AnimationSampler step;
    step.times={0.0f,1.0f};step.values={1.0f,5.0f};
    step.components=1;step.interpolation=1;
    assert(near(sampleComponent(step,0.8f,0),1.0f));

    AnimationSampler cubic;
    cubic.times={0.0f,1.0f};
    cubic.components=1;cubic.interpolation=2;
    // [in,value,out] triplet per key: smoothstep 0 -> 1 with zero tangents.
    cubic.values={0.0f,0.0f,0.0f, 0.0f,1.0f,0.0f};
    assert(near(sampleComponent(cubic,0.5f,0),0.5f));

    // The same structural checks are run on native GLB assets after Android
    // import, not just on synthetic interpolation examples.
    const AssetValidation validAsset = validateAssetRuntime(asset);
    assert(validAsset.valid);
    assert(validAsset.nodeCount == 1);
    assert(validAsset.animationCount == 1);

    AssetRuntime invalidSkin = asset;
    Skin badSkin;
    badSkin.jointNodes.push_back(7);
    invalidSkin.skins.push_back(badSkin);
    const AssetValidation invalidSkinResult = validateAssetRuntime(invalidSkin);
    assert(!invalidSkinResult.valid);

    AssetRuntime invalidKeys = asset;
    invalidKeys.animations[0].samplers[0].times = {0.0f, 0.0f};
    const AssetValidation invalidKeysResult = validateAssetRuntime(invalidKeys);
    assert(!invalidKeysResult.valid);

    std::string smokeMessage;
    assert(runSkeletalAnimationSmokeTest(&smokeMessage));
    assert(smokeMessage.find("PASS") == 0);


    // Exercise the imported-clip diagnostic against a concrete animated mesh:
    // a real translation channel must produce finite, changed evaluated vertices.
    {
        nova::gltf::AssetRuntime asset;
        asset.nodes.resize(1);
        asset.nodes[0].parent = -1;
        asset.bindPose = asset.nodes;
        nova::gltf::updateWorldMatrices(asset.nodes);

        nova::gltf::AnimationClip clip;
        clip.name = "Translation";
        clip.duration = 1.0f;
        nova::gltf::AnimationSampler sampler;
        sampler.times = {0.0f, 1.0f};
        sampler.values = {0.0f,0.0f,0.0f, 0.0f,2.0f,0.0f};
        sampler.components = 3;
        clip.samplers.push_back(sampler);
        clip.channels.push_back(nova::gltf::AnimationChannel{0,0,1});
        asset.animations.push_back(clip);

        nova::gltf::PrimitiveRuntime primitive;
        primitive.objectId = 1;
        primitive.nodeIndex = 0;
        primitive.baseMesh.setData(
            {nova::Vertex(nova::Vec3(0,0,0),nova::Vec3(0,0,1),0,0),
             nova::Vertex(nova::Vec3(1,0,0),nova::Vec3(0,0,1),1,0),
             nova::Vertex(nova::Vec3(0,1,0),nova::Vec3(0,0,1),0,1)},
            {0,1,2});
        primitive.sourcePositions = {
            nova::Vec3(0,0,0),nova::Vec3(1,0,0),nova::Vec3(0,1,0)};
        primitive.sourceNormals = {
            nova::Vec3(0,0,1),nova::Vec3(0,0,1),nova::Vec3(0,0,1)};
        asset.primitives.push_back(primitive);

        const auto playback = nova::gltf::validateImportedAnimationPlayback(asset);
        assert(playback.valid);
        assert(playback.clipsSampled == 1);
        assert(playback.primitiveSamples == 3);
        assert(playback.maximumPoseDelta > 0.5f);
    }


    // Deformation-aware LODs merge source vertices and remap joint weights
    // and morph deltas into the clustered vertex stream.
    {
        AssetRuntime lodAsset;
        lodAsset.nodes.resize(1);
        lodAsset.bindPose = lodAsset.nodes;
        Skin lodSkin;
        lodSkin.jointNodes.push_back(0);
        lodSkin.inverseBindMatrices.push_back(Mat4{});
        lodAsset.skins.push_back(lodSkin);

        PrimitiveRuntime source;
        source.nodeIndex = 0;
        source.skinIndex = 0;
        source.baseMesh.setData({
            Vertex(Vec3(0,0,0),Vec3(0,0,1),0,0,0.1f,0.2f),
            Vertex(Vec3(1,0,0),Vec3(0,0,1),1,0,0.8f,0.2f),
            Vertex(Vec3(0,1,0),Vec3(0,0,1),0,1,0.1f,0.9f),
            Vertex(Vec3(0,0,0),Vec3(0,0,1),0,0,0.1f,0.2f),
            Vertex(Vec3(0,1,0),Vec3(0,0,1),0,1,0.1f,0.9f),
            Vertex(Vec3(1,1,0),Vec3(0,0,1),1,1,0.8f,0.9f)
        },{0,1,2,3,4,5});
        source.sourcePositions = {
            Vec3(0,0,0),Vec3(1,0,0),Vec3(0,1,0),
            Vec3(0,0,0),Vec3(0,1,0),Vec3(1,1,0)};
        source.sourceNormals.assign(6,Vec3(0,0,1));
        source.influences.resize(6);
        for (JointInfluence& influence : source.influences) {
            influence.joints[0]=0;
            influence.weights[0]=1.0f;
        }
        MorphTarget target;
        target.positionDeltas.assign(6,Vec3(0,0,0.25f));
        target.normalDeltas.assign(6,Vec3(0,0,0));
        source.morphTargets.push_back(target);
        source.defaultMorphWeights.push_back(1.0f);

        PrimitiveLodRuntime lod;
        assert(buildDeformationLod(source,18.0f,0.05f,lod));
        assert(lod.baseMesh.vertexCount()<source.baseMesh.vertexCount());
        assert(lod.influences.size()==lod.baseMesh.vertexCount());
        assert(lod.morphTargets.size()==1);
        assert(lod.morphTargets[0].positionDeltas.size()==lod.baseMesh.vertexCount());
        for (const JointInfluence& influence : lod.influences)
            assert(near(influence.weights[0],1.0f));
        lodAsset.primitives.push_back(source);
        const Mesh deformedLod=deformPrimitive(lodAsset,lod);
        assert(deformedLod.isValid());
        assert(deformedLod.vertexCount()==lod.baseMesh.vertexCount());
        for (const Vertex& vertex : deformedLod.getVertices())
            assert(std::isfinite(vertex.position.z));
    }

    return 0;
}
