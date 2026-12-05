#include "Core/Engine.h"
#include "Core/NativeTypeRegistration.h"
#include "Scene/SceneCompatibilitySubsystem.h"
#include "Animation/GLBAnimation.h"
#include "Geometry/MeshModeling.h"
#include "Physics/PhysicsWorld.h"
#include "Geometry/SculptMesh.h"
#include "Scene/ProjectHierarchyIO.h"

#include <any>
#include <cassert>
#include <cmath>
#include <iostream>
#include <sstream>
#include <memory>
#include <string_view>
#include <unordered_map>

struct TestEvent { int value = 0; };

class TestSubsystem final : public nova::core::ISubsystem {
    int& updates_;
    int& shutdowns_;
public:
    TestSubsystem(int& updates, int& shutdowns) : updates_(updates), shutdowns_(shutdowns) {}
    std::string_view name() const noexcept override { return "TestSubsystem"; }
    bool initialize(nova::core::SubsystemContext& context) override {
        auto entity = context.world.create();
        context.world.emplace<nova::core::TransformComponent>(entity);
        return context.reflection.find<nova::Camera>() != nullptr;
    }
    void update(float dt) override {
        assert(dt >= 0.0f && dt <= 0.25f);
        ++updates_;
    }
    void shutdown() noexcept override { ++shutdowns_; }
};

static nova::Mesh makeTriangleMesh() {
    nova::Mesh mesh;
    mesh.addVertex(nova::Vertex(nova::Vec3(0,0,0), nova::Vec3(0,1,0), 0,0));
    mesh.addVertex(nova::Vertex(nova::Vec3(1,0,0), nova::Vec3(0,1,0), 1,0));
    mesh.addVertex(nova::Vertex(nova::Vec3(0,1,0), nova::Vec3(0,1,0), 0,1));
    mesh.addTriangle(0,1,2);
    return mesh;
}

static void testReflection() {
    nova::core::ReflectionRegistry registry;
    nova::core::registerNovaEngineTypes(registry);
    assert(registry.find<nova::Transform>());
    assert(registry.find<nova::Mesh>());
    assert(registry.find<nova::Material>());
    assert(registry.find<nova::Camera>());
    assert(registry.find<nova::core::CameraComponent>());
    assert(registry.find<nova::core::HierarchyComponent>());

    nova::Transform transform;
    const auto* position = registry.find<nova::Transform>()->findProperty("position");
    assert(position && position->set(&transform, std::any(nova::Vec3(1,2,3))));
    assert(transform.position.x == 1.0f);

    nova::Mesh mesh;
    const auto* count = registry.find<nova::Mesh>()->findProperty("vertexCount");
    assert(count && count->isReadOnly());
    assert(std::any_cast<std::size_t>(count->get(&mesh)) == 0U);
}

static void testSceneEcsBridge() {
    nova::Scene scene;
    nova::Transform transform;
    const std::uint32_t parentId = scene.addObject(
        "Parent", nova::PrimitiveType::Cube, transform, nova::Color(0.2f,0.4f,0.6f,1.0f));
    const std::uint32_t childId = scene.addObject(
        "Child", nova::PrimitiveType::Cube, transform, nova::Color(0.8f,0.3f,0.1f,1.0f));

    std::unordered_map<std::uint32_t, nova::Mesh> meshes;
    meshes.emplace(childId, makeTriangleMesh());
    nova::Camera camera;
    nova::core::World world;
    nova::core::SceneCompatibilityAdapter adapter;

    const auto initial = adapter.synchronize(scene, meshes, camera, world);
    assert(initial.created == 2 && initial.updated == 2);
    const auto parent = adapter.entityForLegacyId(parentId);
    const auto child = adapter.entityForLegacyId(childId);
    assert(world.valid(parent) && world.valid(child));
    assert(world.get<nova::core::TransformComponent>(parent));
    assert(world.get<nova::core::MaterialComponent>(parent));
    assert(world.get<nova::core::MeshComponent>(child)->customGeometry);
    assert(world.get<nova::core::MeshComponent>(child)->resource.valid());
    assert(adapter.resolveMesh(child, world, meshes) == &meshes.at(childId));
    assert(adapter.resolveMaterial(child, world, childId) != nullptr);
    const auto oldMeshRevision = world.get<nova::core::MeshComponent>(child)->resource.revision;

    // Replacing a mesh under the same object ID must refresh the resource handle.
    nova::Mesh replacement = makeTriangleMesh();
    replacement.addVertex(nova::Vertex(nova::Vec3(2,2,0), nova::Vec3(0,1,0), 1,1));
    meshes[childId] = replacement;
    adapter.synchronize(scene, meshes, camera, world);
    assert(world.get<nova::core::MeshComponent>(child)->resource.revision != oldMeshRevision);
    assert(adapter.resolveMesh(child, world, meshes) == &meshes.at(childId));

    const auto noChanges = adapter.synchronize(scene, meshes, camera, world);
    assert(noChanges.unchanged == 2);

    // Editor-style ECS Transform mutation must flow back into the legacy scene.
    auto* childTransform = world.get<nova::core::TransformComponent>(child);
    assert(childTransform);
    childTransform->value.position = nova::Vec3(5,6,7);
    adapter.synchronize(scene, meshes, camera, world);
    assert(scene.find(childId)->transform.position.x == 5.0f);
    assert(scene.find(childId)->transform.position.y == 6.0f);

    // Material component edits must update the material data used by the renderer.
    auto* childMaterial = world.get<nova::core::MaterialComponent>(child);
    assert(childMaterial);
    childMaterial->color.r = 0.15f;
    childMaterial->material.roughness = 0.22f;
    childMaterial->material.metallic = 0.75f;
    adapter.synchronize(scene, meshes, camera, world);
    assert(std::fabs(scene.find(childId)->color.r - 0.15f) < 0.0001f);
    assert(std::fabs(scene.find(childId)->material.roughness - 0.22f) < 0.0001f);
    assert(std::fabs(scene.find(childId)->material.metallic - 0.75f) < 0.0001f);

    // Legacy editor operations still mirror into ECS.
    nova::Transform legacyMoved = transform;
    legacyMoved.position.x = -4.0f;
    assert(scene.setTransform(parentId, legacyMoved));
    adapter.synchronize(scene, meshes, camera, world);
    assert(world.get<nova::core::TransformComponent>(parent)->value.position.x == -4.0f);

    // Hierarchy links are generational, reciprocal and reject cycles.
    assert(adapter.setParent(world, child, parent));
    assert(world.get<nova::core::HierarchyComponent>(child)->parent == parent);
    const auto* parentHierarchy = world.get<nova::core::HierarchyComponent>(parent);
    assert(parentHierarchy && parentHierarchy->children.size() == 1);
    assert(!adapter.setParent(world, parent, child));
    const auto hierarchySnapshot = adapter.serializeHierarchy(world);
    assert(hierarchySnapshot.size() == 1);
    assert(hierarchySnapshot[0].first == childId && hierarchySnapshot[0].second == parentId);
    adapter.clearHierarchy(world);
    assert(world.get<nova::core::HierarchyComponent>(child)->parent == nova::core::Entity{});
    assert(adapter.restoreHierarchy(world, hierarchySnapshot));
    assert(world.get<nova::core::HierarchyComponent>(child)->parent == parent);

    // The renderer snapshot is generated from ECS component data, preserving legacy IDs and order.
    nova::Scene renderScene;
    assert(adapter.buildRenderScene(world, meshes, renderScene));
    assert(renderScene.objectCount() == 2);
    assert(renderScene.find(childId)->transform.position.x == 5.0f);
    assert(renderScene.find(childId)->material.roughness == 0.22f);
    assert(renderScene.selectedId() == scene.selectedId());

    // Camera edits made through the CameraComponent are propagated to the active camera.
    auto* cameraComponent = world.get<nova::core::CameraComponent>(adapter.cameraEntity());
    assert(cameraComponent && cameraComponent->active);
    cameraComponent->value.yaw = 37.0f;
    adapter.synchronize(scene, meshes, camera, world);
    assert(std::fabs(camera.yaw - 37.0f) < 0.0001f);

    // Removing an object invalidates its entity and releases hierarchy links.
    assert(scene.removeObject(parentId));
    const auto removed = adapter.synchronize(scene, meshes, camera, world);
    assert(removed.removed == 1 && !world.valid(parent));
    assert(world.get<nova::core::HierarchyComponent>(child)->parent == nova::core::Entity{});
    assert(adapter.resolveMesh(child, world, meshes) == &meshes.at(childId));
}

static void testHierarchyWorldTransforms() {
    nova::core::World world;
    const auto parent = world.create();
    const auto child = world.create();
    const auto grandchild = world.create();

    nova::Transform parentLocal;
    parentLocal.position = nova::Vec3(10,0,0);
    parentLocal.rotation = nova::Vec3(0,90,0);
    parentLocal.scale = nova::Vec3(2,2,2);
    nova::Transform childLocal;
    childLocal.position = nova::Vec3(1,0,0);
    nova::Transform grandchildLocal;
    grandchildLocal.position = nova::Vec3(0,0,1);

    world.emplace<nova::core::TransformComponent>(parent, nova::core::TransformComponent{parentLocal});
    world.emplace<nova::core::TransformComponent>(child, nova::core::TransformComponent{childLocal});
    world.emplace<nova::core::TransformComponent>(grandchild, nova::core::TransformComponent{grandchildLocal});
    world.emplace<nova::core::HierarchyComponent>(parent);
    world.emplace<nova::core::HierarchyComponent>(child, nova::core::HierarchyComponent{parent, {grandchild}});
    world.emplace<nova::core::HierarchyComponent>(grandchild, nova::core::HierarchyComponent{child, {}});

    assert(nova::core::TransformHierarchySystem::update(world));
    const auto* childWorld = world.get<nova::core::WorldTransformComponent>(child);
    const auto* grandchildWorld = world.get<nova::core::WorldTransformComponent>(grandchild);
    assert(childWorld && grandchildWorld);
    const nova::Vec3 childPosition = nova::core::transformPoint(childWorld->matrix, nova::Vec3());
    assert(std::fabs(childPosition.x - 10.0f) < 0.001f);
    assert(std::fabs(childPosition.z + 2.0f) < 0.001f);

    // Moving a parent must update every descendant on the next hierarchy pass.
    world.get<nova::core::TransformComponent>(parent)->value.position.x = 20.0f;
    assert(nova::core::TransformHierarchySystem::update(world));
    childWorld = world.get<nova::core::WorldTransformComponent>(child);
    const nova::Vec3 movedChild = nova::core::transformPoint(childWorld->matrix, nova::Vec3());
    assert(std::fabs(movedChild.x - 20.0f) < 0.001f);
    assert(std::fabs(movedChild.z + 2.0f) < 0.001f);

    nova::Mat4 parentLinear;
    parentLinear.m[0] = 2.0f;
    parentLinear.m[5] = 3.0f;
    parentLinear.m[10] = 4.0f;
    nova::Vec3 localDelta;
    assert(nova::core::inverseTransformVector(
        parentLinear, nova::Vec3(4.0f,6.0f,8.0f), localDelta));
    assert(std::fabs(localDelta.x - 2.0f) < 0.001f);
    assert(std::fabs(localDelta.y - 2.0f) < 0.001f);
    assert(std::fabs(localDelta.z - 2.0f) < 0.001f);

    nova::Mat4 singularParent;
    singularParent.m[0] = 0.0f;
    assert(!nova::core::inverseTransformVector(
        singularParent, nova::Vec3(1.0f,0.0f,0.0f), localDelta));

    // A manually corrupted cycle must be rejected rather than recurse indefinitely.
    world.get<nova::core::HierarchyComponent>(parent)->parent = grandchild;
    assert(!nova::core::TransformHierarchySystem::update(world));
}

static void testAnimationMeshModelingAndPlayCompatibility() {
    // glTF node hierarchy is independent of the ECS scene hierarchy but must
    // preserve the same parent-before-child world-space transform semantics.
    nova::glb::NodePose root;
    root.name = "Root";
    root.translation = nova::Vec3(4.0f, 0.0f, 0.0f);
    nova::glb::NodePose child;
    child.name = "Child";
    child.parent = 0;
    child.translation = nova::Vec3(0.0f, 2.0f, 0.0f);
    std::vector<nova::glb::NodePose> nodes{root, child};
    std::vector<nova::Mat4> nodeWorld;
    nova::glb::computeWorldMatrices(nodes, nodeWorld);
    const nova::Vec3 childWorld = nova::glb::transformPoint(nodeWorld[1], nova::Vec3());
    assert(std::fabs(childWorld.x - 4.0f) < 0.001f);
    assert(std::fabs(childWorld.y - 2.0f) < 0.001f);

    nova::glb::AnimationTrack translationTrack;
    translationTrack.node = 0;
    translationTrack.path = 1;
    translationTrack.components = 3;
    translationTrack.times = {0.0f, 1.0f};
    translationTrack.values = {0.0f,0.0f,0.0f, 4.0f,2.0f,0.0f};
    const auto sampled = nova::glb::sampleTrack(translationTrack, 0.25f);
    assert(sampled.size() == 3);
    assert(std::fabs(sampled[0] - 1.0f) < 0.001f);
    assert(std::fabs(sampled[1] - 0.5f) < 0.001f);

    nova::glb::AnimationTrack rotationTrack;
    rotationTrack.path = 2;
    rotationTrack.components = 4;
    rotationTrack.times = {0.0f, 1.0f};
    rotationTrack.values = {
        0.0f,0.0f,0.0f,1.0f,
        0.0f,0.0f,0.70710678f,0.70710678f
    };
    const auto sampledRotation = nova::glb::sampleQuaternionLinear(rotationTrack, 0.5f);
    float quaternionLength = 0.0f;
    for (float value : sampledRotation) quaternionLength += value * value;
    assert(std::fabs(quaternionLength - 1.0f) < 0.001f);

    // Meshy3D's native mesh operations must preserve valid topology and advance
    // resource versions so the GPU cache can detect a replacement.
    nova::Mesh editable = makeTriangleMesh();
    const auto beforeTopology = editable.topologyRevision();
    assert(nova::MeshModeling::extrudeFace(editable, 0, 0.25f));
    assert(editable.isValid());
    assert(editable.triangleCount() >= 7);
    assert(editable.topologyRevision() != beforeTopology);

    nova::Mesh knifeMesh = makeTriangleMesh();
    assert(nova::MeshModeling::knifeTriangle(knifeMesh, 0));
    assert(knifeMesh.isValid() && knifeMesh.triangleCount() == 4);

    // Play-mode physics uses ECS-computed world matrices for parented props.
    nova::Scene playScene;
    nova::SceneObject floor;
    floor.id = 1;
    floor.name = "Floor";
    floor.primitive = nova::PrimitiveType::Plane;
    floor.hasWorldMatrix = true;
    floor.worldMatrix.m[0] = 10.0f;
    floor.worldMatrix.m[5] = 1.0f;
    floor.worldMatrix.m[10] = 10.0f;
    floor.worldMatrix.m[13] = 0.0f;
    floor.isStatic = true;
    assert(playScene.addObject(floor));

    nova::SceneObject parentedWall;
    parentedWall.id = 2;
    parentedWall.name = "Parented Wall";
    parentedWall.primitive = nova::PrimitiveType::Cube;
    parentedWall.hasWorldMatrix = true;
    parentedWall.worldMatrix.m[0] = 2.0f;
    parentedWall.worldMatrix.m[5] = 2.0f;
    parentedWall.worldMatrix.m[10] = 2.0f;
    parentedWall.worldMatrix.m[12] = 0.6f;
    parentedWall.worldMatrix.m[13] = 0.9f;
    parentedWall.isStatic = true;
    assert(playScene.addObject(parentedWall));
    const auto wallBounds = nova::PhysicsWorld::boundsFor(parentedWall);
    assert(wallBounds.valid);
    assert(std::fabs(wallBounds.min.x + 0.4f) < 0.001f);
    assert(std::fabs(wallBounds.max.x - 1.6f) < 0.001f);
    assert(nova::PhysicsWorld::hasWallCollision(playScene, 0.0f, 0.0f, 0.0f));

    nova::Camera player;
    player.position = nova::Vec3(5.0f, 1.77f, 5.0f);
    float verticalVelocity = 0.0f;
    bool grounded = false;
    bool jumpWasPressed = false;
    nova::PhysicsWorld::step(playScene, player, 0.0f, 0.0f, 0.0f, 0.05f,
        3.0f, verticalVelocity, grounded, jumpWasPressed);
    assert(grounded);
    assert(std::fabs(player.position.y - (nova::PhysicsWorld::PLAYER_HEIGHT + 0.025f)) < 0.001f);
}

static void testSculptCpuCompatibility() {
    // The host test shim replaces only GLES entry points. Sculpt topology,
    // brush falloff, masks, adjacency and mesh conversion run unchanged.
    nova::SculptMesh sculpt = nova::SculptMesh::cubeSphere(4, 1.0f);
    assert(!sculpt.positions.empty());
    assert(!sculpt.indices.empty());
    assert(sculpt.mask.size() == sculpt.positions.size());

    const auto beforePositions = sculpt.positions;
    nova::SculptMesh::Brush draw;
    draw.radius = 0.8f;
    draw.strength = 0.55f;
    draw.hardness = 0.1f;
    draw.pressure = 1.0f;
    draw.type = 0;
    draw.symmetryAxis = -1;
    draw.radialCount = 1;
    sculpt.beginStroke();
    assert(sculpt.applyDab(nova::Vec3(0.0f,0.0f,1.0f),
                           nova::Vec3(0.0f,0.0f,1.0f),
                           nova::Vec3(), draw));
    bool movedVertex = false;
    for (std::size_t i=0;i<sculpt.positions.size();++i) {
        if (nova::length(sculpt.positions[i]-beforePositions[i]) > 0.000001f) {
            movedVertex = true;
            break;
        }
    }
    assert(movedVertex);

    nova::SculptMesh::Brush maskBrush;
    maskBrush.radius = 0.8f;
    maskBrush.strength = 0.6f;
    maskBrush.hardness = 0.1f;
    maskBrush.pressure = 1.0f;
    maskBrush.type = 7;
    maskBrush.symmetryAxis = -1;
    maskBrush.radialCount = 1;
    assert(sculpt.applyDab(nova::Vec3(0.0f,0.0f,1.0f),
                           nova::Vec3(0.0f,0.0f,1.0f),
                           nova::Vec3(), maskBrush));
    float maximumMask = 0.0f;
    for (float value : sculpt.mask) maximumMask = std::max(maximumMask, value);
    assert(maximumMask > 0.0f);

    sculpt.endStroke();
    nova::Mesh converted;
    assert(sculpt.toMesh(converted));
    assert(converted.isValid());
    assert(converted.vertexCount() == sculpt.positions.size());
}

static void testProjectHierarchyFileRoundTrip() {
    const nova::ProjectHierarchyLinks expected{{2,1},{3,2}};
    std::stringstream saved;
    assert(nova::writeProjectHierarchy(saved, expected));
    const std::unordered_set<std::uint32_t> validIds{1,2,3};
    nova::ProjectHierarchyLinks loaded;
    assert(nova::readProjectHierarchy(saved, 3, validIds, loaded));
    assert(loaded == expected);

    std::stringstream cyclic("2\\n1 2\\n2 1\\n");
    assert(!nova::readProjectHierarchy(cyclic, 3, validIds, loaded));
    assert(loaded.empty());
    std::stringstream duplicateChild("2\\n2 1\\n2 3\\n");
    assert(!nova::readProjectHierarchy(duplicateChild, 3, validIds, loaded));
    std::stringstream missingObject("1\\n3 9\\n");
    assert(!nova::readProjectHierarchy(missingObject, 3, validIds, loaded));
    std::stringstream selfParent("1\\n2 2\\n");
    assert(!nova::readProjectHierarchy(selfParent, 3, validIds, loaded));
}

static void testEventsAndJobs() {
    nova::core::EventBus events;
    int received = 0;
    const auto token = events.subscribe<TestEvent>(
        [&](const TestEvent& event) { received += event.value; });
    events.publish(TestEvent{5});
    assert(received == 5 && events.unsubscribe<TestEvent>(token));
    events.publish(TestEvent{10});
    assert(received == 5);

    nova::core::JobSystem jobs;
    assert(jobs.start(2));
    auto future = jobs.submit([] { return 42; });
    assert(future.get() == 42);
    jobs.stop();
    assert(!jobs.running());
}

static void testEngineLifecycle() {
    nova::core::Engine engine;
    nova::core::registerNovaEngineTypes(engine.reflection());
    int updates = 0;
    int shutdowns = 0;
    assert(engine.registerSubsystem(std::make_unique<TestSubsystem>(updates, shutdowns)));
    assert(!engine.registerSubsystem(std::make_unique<TestSubsystem>(updates, shutdowns)));
    assert(engine.initialize(2));
    assert(engine.world().entityCount() == 1);
    assert(engine.update(0.016f) && updates == 1);
    assert(!engine.update(std::nanf("")));
    engine.shutdown();
    assert(engine.state() == nova::core::EngineState::Stopped);
    assert(engine.world().entityCount() == 0 && shutdowns == 1);
}

int main() {
    testReflection();
    testSceneEcsBridge();
    testHierarchyWorldTransforms();
    testAnimationMeshModelingAndPlayCompatibility();
    testSculptCpuCompatibility();
    testProjectHierarchyFileRoundTrip();
    testEventsAndJobs();
    testEngineLifecycle();
    std::cout << "Novaingine ECS integration tests passed\n";
    return 0;
}
