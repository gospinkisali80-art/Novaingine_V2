#pragma once

#include "../Core/Subsystem.h"
#include "../Core/TransformHierarchy.h"
#include "Scene.h"
#include "../Camera/Camera.h"
#include "../Geometry/Mesh.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace nova::core {

struct SceneObjectLinkComponent {
    std::uint32_t legacyId = 0;
    std::string name;
    nova::PrimitiveType primitive = nova::PrimitiveType::Cube;
    std::size_t order = 0;
    bool visible = true;
    bool castsShadow = true;
    bool isStatic = true;
    bool selected = false;
};

struct MaterialResourceHandle {
    std::uint32_t assetId = 0;
    std::uint64_t revision = 0;
    bool valid() const noexcept { return assetId != 0 && revision != 0; }
};
struct MaterialComponent {
    MaterialResourceHandle resource;
    nova::Color color;
    nova::Material material;
};
struct MeshResourceHandle {
    std::uint32_t assetId = 0;
    std::uint64_t revision = 0;
    std::uint64_t topologyRevision = 0;
    bool valid() const noexcept { return assetId != 0 && revision != 0; }
};
struct MeshComponent {
    MeshResourceHandle resource;
    bool customGeometry = false;
    std::size_t vertexCount = 0;
    std::size_t indexCount = 0;
};
struct CameraComponent {
    nova::Camera value;
    bool active = true;
};

class SceneCompatibilityAdapter {
public:
    struct SyncStats {
        std::size_t created = 0;
        std::size_t updated = 0;
        std::size_t removed = 0;
        std::size_t unchanged = 0;
    };

    SyncStats synchronize(
        nova::Scene& scene,
        const std::unordered_map<std::uint32_t, nova::Mesh>& customMeshes,
        nova::Camera& camera,
        World& world) {

        SyncStats stats;
        std::unordered_set<std::uint32_t> seen;
        seen.reserve(scene.objectCount());
        const std::uint32_t selectedId = scene.selectedId();

        std::size_t order = 0;
        for (nova::SceneObject& object : scene.getObjects()) {
            seen.insert(object.id);

            const auto mesh = customMeshes.find(object.id);
            const bool custom = mesh != customMeshes.end();
            const std::size_t vertexCount = custom ? mesh->second.vertexCount() : 0;
            const std::size_t indexCount = custom ? mesh->second.indexCount() : 0;
            const std::uint64_t legacyHash = fingerprintLegacy(
                object, selectedId == object.id, order, custom, vertexCount, indexCount);

            auto found = entities_.find(object.id);
            if (found == entities_.end()) {
                Record record;
                record.entity = world.create();
                const Entity entity = record.entity;
                copyLegacyToEcs(object, selectedId == object.id, order,
                                custom, vertexCount, indexCount,
                                custom ? mesh->second.revision() : 0,
                                custom ? mesh->second.topologyRevision() : 0,
                                world, entity);
                record.legacyFingerprint = legacyHash;
                record.ecsFingerprint = fingerprintEcs(world, entity);
                entities_.emplace(object.id, record);
                ++stats.created;
                ++stats.updated;
                ++order;
                continue;
            }

            Record& record = found->second;
            const std::uint64_t ecsHash = fingerprintEcs(world, record.entity);
            const bool legacyChanged = legacyHash != record.legacyFingerprint;
            const bool ecsChanged = ecsHash != record.ecsFingerprint;

            // ECS wins only when it alone changed. If legacy editor code and ECS
            // both changed the same object in one frame, preserve legacy behaviour.
            if (ecsChanged && !legacyChanged) {
                copyEcsToLegacy(world, record.entity, object);
                ++stats.updated;
            } else if (legacyChanged) {
                copyLegacyToEcs(object, selectedId == object.id, order,
                                custom, vertexCount, indexCount,
                                custom ? mesh->second.revision() : 0,
                                custom ? mesh->second.topologyRevision() : 0,
                                world, record.entity);
                ++stats.updated;
            } else {
                ++stats.unchanged;
                // Refresh resource metadata even when the object properties did
                // not change (for example, a GLB mesh was replaced in-place).
                MeshComponent* meshComponent = world.get<MeshComponent>(record.entity);
                if (meshComponent) {
                    meshComponent->resource = {
                        custom ? object.id : 0,
                        custom ? mesh->second.revision() : 0,
                        custom ? mesh->second.topologyRevision() : 0
                    };
                    meshComponent->customGeometry = custom;
                    meshComponent->vertexCount = vertexCount;
                    meshComponent->indexCount = indexCount;
                }
            }

            const nova::SceneObject* refreshed = scene.find(object.id);
            if (refreshed) {
                record.legacyFingerprint = fingerprintLegacy(
                    *refreshed, selectedId == object.id, order, custom, vertexCount, indexCount);
            }
            record.ecsFingerprint = fingerprintEcs(world, record.entity);
            ++order;
        }

        for (auto it = entities_.begin(); it != entities_.end();) {
            if (seen.find(it->first) == seen.end()) {
                detachFromHierarchy(world, it->second.entity);
                world.destroy(it->second.entity);
                it = entities_.erase(it);
                ++stats.removed;
            } else {
                ++it;
            }
        }

        synchronizeCamera(camera, world);
        lastHierarchyUpdateSucceeded_ = TransformHierarchySystem::update(world);
        return stats;
    }

    Entity entityForLegacyId(std::uint32_t legacyId) const noexcept {
        const auto found = entities_.find(legacyId);
        return found == entities_.end() ? Entity{} : found->second.entity;
    }

    Entity cameraEntity() const noexcept { return cameraEntity_; }

    std::uint32_t legacyIdForEntity(Entity entity) const noexcept {
        for (const auto& entry : entities_) if (entry.second.entity == entity) return entry.first;
        return 0;
    }

    const WorldTransformComponent* worldTransformForLegacyId(
        const World& world, std::uint32_t legacyId) const noexcept {
        return world.get<WorldTransformComponent>(entityForLegacyId(legacyId));
    }

    nova::Vec3 worldPositionForLegacyId(const World& world, std::uint32_t legacyId) const noexcept {
        const auto* worldTransform = worldTransformForLegacyId(world, legacyId);
        if (worldTransform) return transformPoint(worldTransform->matrix, nova::Vec3());
        const auto* local = world.get<TransformComponent>(entityForLegacyId(legacyId));
        return local ? local->value.position : nova::Vec3();
    }

    const MaterialComponent* resolveMaterial(
        Entity entity, const World& world, std::uint32_t expectedAssetId) const noexcept {
        const auto* link = world.get<SceneObjectLinkComponent>(entity);
        const auto* material = world.get<MaterialComponent>(entity);
        if (!link || !material || link->legacyId != expectedAssetId ||
            material->resource.assetId != expectedAssetId ||
            material->resource.revision != fingerprintMaterialData(material->color, material->material)) return nullptr;
        return material;
    }

    const nova::Mesh* resolveMesh(
        Entity entity,
        const World& world,
        const std::unordered_map<std::uint32_t, nova::Mesh>& resources) const noexcept {
        const MeshComponent* component = world.get<MeshComponent>(entity);
        if (!component || !component->customGeometry || !component->resource.valid()) return nullptr;
        const auto found = resources.find(component->resource.assetId);
        if (found == resources.end() || !found->second.isValid()) return nullptr;
        if (found->second.revision() != component->resource.revision ||
            found->second.topologyRevision() != component->resource.topologyRevision ||
            found->second.vertexCount() != component->vertexCount ||
            found->second.indexCount() != component->indexCount) return nullptr;
        return &found->second;
    }

    bool setTransform(World& world, std::uint32_t legacyId,
                      const nova::Transform& transform) const {
        const Entity entity = entityForLegacyId(legacyId);
        TransformComponent* component = world.get<TransformComponent>(entity);
        if (!component) return false;
        component->value = transform;
        return true;
    }

    bool setMaterial(World& world, std::uint32_t legacyId,
                     const nova::Color& color, const nova::Material& material) const {
        const Entity entity = entityForLegacyId(legacyId);
        MaterialComponent* component = world.get<MaterialComponent>(entity);
        if (!component) return false;
        component->color = color;
        component->material = material;
        return true;
    }

    bool setParent(World& world, Entity child, Entity newParent) {
        if (!world.valid(child) || !world.has<TransformComponent>(child) ||
            (newParent && (!world.valid(newParent) || !world.has<TransformComponent>(newParent))) ||
            child == newParent) return false;

        if (newParent && !world.has<HierarchyComponent>(newParent)) {
            world.emplace<HierarchyComponent>(newParent);
        }
        if (!world.has<HierarchyComponent>(child)) {
            world.emplace<HierarchyComponent>(child);
        }
        HierarchyComponent* childHierarchy = world.get<HierarchyComponent>(child);

        if (newParent) {
            Entity cursor = newParent;
            std::unordered_set<Entity, EntityHash> visited;
            while (cursor) {
                if (cursor == child || !visited.insert(cursor).second) return false;
                const HierarchyComponent* parentHierarchy = world.get<HierarchyComponent>(cursor);
                if (!parentHierarchy) break;
                cursor = parentHierarchy->parent;
            }
        }

        const Entity oldParent = childHierarchy->parent;
        if (oldParent == newParent) return true;
        if (oldParent) {
            if (auto* old = world.get<HierarchyComponent>(oldParent)) {
                auto& children = old->children;
                children.erase(std::remove(children.begin(), children.end(), child), children.end());
            }
        }

        childHierarchy->parent = newParent;
        if (newParent) {
            HierarchyComponent* parentHierarchy = world.get<HierarchyComponent>(newParent);
            if (!parentHierarchy) parentHierarchy = &world.emplace<HierarchyComponent>(newParent);
            if (std::find(parentHierarchy->children.begin(), parentHierarchy->children.end(), child)
                    == parentHierarchy->children.end()) {
                parentHierarchy->children.push_back(child);
            }
        }
        return true;
    }

    std::vector<std::pair<std::uint32_t, std::uint32_t>> serializeHierarchy(
        const World& world) const {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> links;
        for (const auto& childEntry : entities_) {
            const HierarchyComponent* hierarchy = world.get<HierarchyComponent>(childEntry.second.entity);
            if (!hierarchy || !hierarchy->parent) continue;
            std::uint32_t parentId = 0;
            for (const auto& parentEntry : entities_) {
                if (parentEntry.second.entity == hierarchy->parent) {
                    parentId = parentEntry.first;
                    break;
                }
            }
            if (parentId != 0) links.emplace_back(childEntry.first, parentId);
        }
        std::sort(links.begin(), links.end());
        return links;
    }

    void clearHierarchy(World& world) {
        for (const auto& entry : entities_) {
            if (auto* hierarchy = world.get<HierarchyComponent>(entry.second.entity)) {
                hierarchy->parent = Entity{};
                hierarchy->children.clear();
            }
        }
    }

    bool restoreHierarchy(
        World& world,
        const std::vector<std::pair<std::uint32_t, std::uint32_t>>& links) {
        clearHierarchy(world);
        for (const auto& link : links) {
            const Entity child = entityForLegacyId(link.first);
            const Entity parent = entityForLegacyId(link.second);
            if (!child || !parent || !setParent(world, child, parent)) {
                clearHierarchy(world);
                return false;
            }
        }
        lastHierarchyUpdateSucceeded_ = TransformHierarchySystem::update(world);
        return lastHierarchyUpdateSucceeded_;
    }

    bool buildRenderScene(
        World& world,
        const std::unordered_map<std::uint32_t, nova::Mesh>& resources,
        nova::Scene& output) const {
        struct OrderedObject {
            std::size_t order;
            nova::SceneObject object;
        };
        std::vector<OrderedObject> objects;
        objects.reserve(entities_.size());
        std::uint32_t selectedId = 0;
        if (!lastHierarchyUpdateSucceeded_) return false;

        world.each<SceneObjectLinkComponent>([&](Entity entity, SceneObjectLinkComponent& link) {
            if (entities_.find(link.legacyId) == entities_.end()) return;
            const TransformComponent* transform = world.get<TransformComponent>(entity);
            const MaterialComponent* material = resolveMaterial(entity, world, link.legacyId);
            const MeshComponent* mesh = world.get<MeshComponent>(entity);
            const WorldTransformComponent* worldTransform = world.get<WorldTransformComponent>(entity);
            if (!transform || !material || !mesh || !worldTransform) return;
            if (mesh->customGeometry && !resolveMesh(entity, world, resources)) return;

            nova::SceneObject object;
            object.id = link.legacyId;
            object.name = link.name;
            object.primitive = link.primitive;
            object.transform = transform->value;
            object.worldMatrix = worldTransform->matrix;
            object.hasWorldMatrix = true;
            object.hasCustomMesh = mesh->customGeometry;
            object.meshResourceRevision = mesh->resource.revision;
            object.meshTopologyRevision = mesh->resource.topologyRevision;
            object.color = material->color;
            object.material = material->material;
            object.visible = link.visible;
            object.castsShadow = link.castsShadow;
            object.isStatic = link.isStatic;
            objects.push_back({link.order, std::move(object)});
            if (link.selected) selectedId = link.legacyId;
        });

        std::sort(objects.begin(), objects.end(),
            [](const OrderedObject& a, const OrderedObject& b) { return a.order < b.order; });

        output.clear();
        for (const OrderedObject& item : objects) {
            if (!output.addObject(item.object)) return false;
        }
        if (selectedId != 0) output.select(selectedId);
        return output.objectCount() == entities_.size();
    }

    void clear(World& world) {
        for (const auto& entry : entities_) {
            detachFromHierarchy(world, entry.second.entity);
            world.destroy(entry.second.entity);
        }
        entities_.clear();
        if (world.valid(cameraEntity_)) world.destroy(cameraEntity_);
        cameraEntity_ = Entity{};
        lastHierarchyUpdateSucceeded_ = true;
        lastCameraFingerprint_ = 0;
        lastCameraEcsFingerprint_ = 0;
    }

private:
    struct Record {
        Entity entity;
        std::uint64_t legacyFingerprint = 0;
        std::uint64_t ecsFingerprint = 0;
    };

    template<class T>
    static void mix(std::uint64_t& hash, const T& value) noexcept {
        static_assert(std::is_trivially_copyable<T>::value, "Fingerprint values must be trivially copyable");
        unsigned char bytes[sizeof(T)];
        std::memcpy(bytes, &value, sizeof(T));
        for (unsigned char byte : bytes) { hash ^= byte; hash *= 1099511628211ULL; }
    }

    static void mixString(std::uint64_t& hash, const std::string& value) noexcept {
        for (unsigned char byte : value) { hash ^= byte; hash *= 1099511628211ULL; }
        hash ^= 0xff; hash *= 1099511628211ULL;
    }

    static std::uint64_t fingerprintLegacy(const nova::SceneObject& object, bool selected,
        std::size_t order, bool custom, std::size_t vertices, std::size_t indices) noexcept {
        std::uint64_t hash = 1469598103934665603ULL;
        mix(hash, object.id); mixString(hash, object.name);
        const int primitive = static_cast<int>(object.primitive); mix(hash, primitive);
        mix(hash, order);
        mix(hash, object.transform.position.x); mix(hash, object.transform.position.y); mix(hash, object.transform.position.z);
        mix(hash, object.transform.rotation.x); mix(hash, object.transform.rotation.y); mix(hash, object.transform.rotation.z);
        mix(hash, object.transform.scale.x); mix(hash, object.transform.scale.y); mix(hash, object.transform.scale.z);
        mix(hash, object.color.r); mix(hash, object.color.g); mix(hash, object.color.b); mix(hash, object.color.a);
        mix(hash, object.material.baseColor.x); mix(hash, object.material.baseColor.y); mix(hash, object.material.baseColor.z);
        mix(hash, object.material.roughness); mix(hash, object.material.metallic);
        mix(hash, object.visible); mix(hash, object.castsShadow); mix(hash, object.isStatic);
        mix(hash, selected); mix(hash, custom); mix(hash, vertices); mix(hash, indices);
        return hash;
    }

    static std::uint64_t fingerprintEcs(const World& world, Entity entity) noexcept {
        const auto* link = world.get<SceneObjectLinkComponent>(entity);
        const auto* transform = world.get<TransformComponent>(entity);
        const auto* material = world.get<MaterialComponent>(entity);
        const auto* mesh = world.get<MeshComponent>(entity);
        if (!link || !transform || !material || !mesh) return 0;

        std::uint64_t hash = 1469598103934665603ULL;
        mix(hash, link->legacyId); mixString(hash, link->name);
        const int primitive = static_cast<int>(link->primitive); mix(hash, primitive);
        mix(hash, link->order);
        mix(hash, transform->value.position.x); mix(hash, transform->value.position.y); mix(hash, transform->value.position.z);
        mix(hash, transform->value.rotation.x); mix(hash, transform->value.rotation.y); mix(hash, transform->value.rotation.z);
        mix(hash, transform->value.scale.x); mix(hash, transform->value.scale.y); mix(hash, transform->value.scale.z);
        mix(hash, material->color.r); mix(hash, material->color.g); mix(hash, material->color.b); mix(hash, material->color.a);
        mix(hash, material->material.baseColor.x); mix(hash, material->material.baseColor.y); mix(hash, material->material.baseColor.z);
        mix(hash, material->material.roughness); mix(hash, material->material.metallic);
        mix(hash, material->resource.assetId); mix(hash, material->resource.revision);
        mix(hash, link->visible); mix(hash, link->castsShadow); mix(hash, link->isStatic); mix(hash, link->selected);
        mix(hash, mesh->resource.assetId); mix(hash, mesh->resource.revision);
        mix(hash, mesh->resource.topologyRevision); mix(hash, mesh->customGeometry);
        mix(hash, mesh->vertexCount); mix(hash, mesh->indexCount);
        return hash;
    }

    static std::uint64_t fingerprintMaterialData(
        const nova::Color& color, const nova::Material& material) noexcept {
        std::uint64_t hash = 1469598103934665603ULL;
        mix(hash, color.r); mix(hash, color.g); mix(hash, color.b); mix(hash, color.a);
        mix(hash, material.baseColor.x); mix(hash, material.baseColor.y); mix(hash, material.baseColor.z);
        mix(hash, material.roughness); mix(hash, material.metallic);
        return hash == 0 ? 1 : hash;
    }

    static std::uint64_t fingerprintCamera(const nova::Camera& camera) noexcept {
        std::uint64_t hash = 1469598103934665603ULL;
        mix(hash, camera.position.x); mix(hash, camera.position.y); mix(hash, camera.position.z);
        mix(hash, camera.target.x); mix(hash, camera.target.y); mix(hash, camera.target.z);
        mix(hash, camera.yaw); mix(hash, camera.pitch); mix(hash, camera.fieldOfView);
        mix(hash, camera.nearPlane); mix(hash, camera.farPlane); mix(hash, camera.movementSpeed);
        return hash;
    }

    static void copyLegacyToEcs(const nova::SceneObject& object, bool selected,
        std::size_t order, bool custom, std::size_t vertices, std::size_t indices,
        std::uint64_t meshRevision, std::uint64_t meshTopologyRevision,
        World& world, Entity entity) {
        world.set<SceneObjectLinkComponent>(entity, {object.id, object.name, object.primitive,
            order, object.visible, object.castsShadow, object.isStatic, selected});
        world.set<TransformComponent>(entity, {object.transform});
        world.set<MaterialComponent>(entity, {
            {object.id, fingerprintMaterialData(object.color, object.material)},
            object.color, object.material
        });
        world.set<MeshComponent>(entity, {
            {custom ? object.id : 0, custom ? meshRevision : 0, custom ? meshTopologyRevision : 0},
            custom, vertices, indices
        });
        if (!world.has<HierarchyComponent>(entity)) world.emplace<HierarchyComponent>(entity);
    }

    static void copyEcsToLegacy(World& world, Entity entity, nova::SceneObject& object) {
        const auto* link = world.get<SceneObjectLinkComponent>(entity);
        const auto* transform = world.get<TransformComponent>(entity);
        auto* material = world.get<MaterialComponent>(entity);
        if (!link || !transform || !material) return;
        object.name = link->name;
        object.primitive = link->primitive;
        object.transform = transform->value;
        object.color = material->color;
        object.material = material->material;
        material->resource = {link->legacyId, fingerprintMaterialData(material->color, material->material)};
        object.visible = link->visible;
        object.castsShadow = link->castsShadow;
        object.isStatic = link->isStatic;
    }

    void synchronizeCamera(nova::Camera& legacyCamera, World& world) {
        if (!world.valid(cameraEntity_)) {
            cameraEntity_ = world.create();
            world.emplace<CameraComponent>(cameraEntity_, CameraComponent{legacyCamera, true});
            world.emplace<HierarchyComponent>(cameraEntity_);
            lastCameraFingerprint_ = fingerprintCamera(legacyCamera);
            lastCameraEcsFingerprint_ = fingerprintCamera(legacyCamera);
            return;
        }

        CameraComponent* component = world.get<CameraComponent>(cameraEntity_);
        if (!component) {
            component = &world.emplace<CameraComponent>(cameraEntity_, CameraComponent{legacyCamera, true});
        }
        const std::uint64_t legacyHash = fingerprintCamera(legacyCamera);
        const std::uint64_t ecsHash = fingerprintCamera(component->value);
        const bool legacyChanged = legacyHash != lastCameraFingerprint_;
        const bool ecsChanged = ecsHash != lastCameraEcsFingerprint_;
        if (ecsChanged && !legacyChanged) {
            legacyCamera = component->value;
        } else if (legacyChanged) {
            component->value = legacyCamera;
        }
        lastCameraFingerprint_ = fingerprintCamera(legacyCamera);
        lastCameraEcsFingerprint_ = fingerprintCamera(component->value);
    }

    static void detachFromHierarchy(World& world, Entity entity) {
        HierarchyComponent* hierarchy = world.get<HierarchyComponent>(entity);
        if (!hierarchy) return;
        const Entity parent = hierarchy->parent;
        if (parent) {
            if (auto* parentHierarchy = world.get<HierarchyComponent>(parent)) {
                auto& siblings = parentHierarchy->children;
                siblings.erase(std::remove(siblings.begin(), siblings.end(), entity), siblings.end());
            }
        }
        for (Entity child : hierarchy->children) {
            if (auto* childHierarchy = world.get<HierarchyComponent>(child)) childHierarchy->parent = Entity{};
        }
    }

    std::unordered_map<std::uint32_t, Record> entities_;
    Entity cameraEntity_;
    bool lastHierarchyUpdateSucceeded_ = true;
    std::uint64_t lastCameraFingerprint_ = 0;
    std::uint64_t lastCameraEcsFingerprint_ = 0;
};

class SceneCompatibilitySubsystem final : public ISubsystem {
public:
    SceneCompatibilitySubsystem(
        nova::Scene& scene,
        const std::unordered_map<std::uint32_t, nova::Mesh>& customMeshes,
        nova::Camera& camera,
        SceneCompatibilityAdapter& adapter)
        : scene_(scene), customMeshes_(customMeshes), camera_(camera), adapter_(adapter) {}

    std::string_view name() const noexcept override { return "LegacySceneCompatibility"; }

    bool initialize(SubsystemContext& context) override {
        world_ = &context.world;
        adapter_.synchronize(scene_, customMeshes_, camera_, *world_);
        return true;
    }

    void update(float) override {
        if (world_) adapter_.synchronize(scene_, customMeshes_, camera_, *world_);
    }

    void shutdown() noexcept override {
        if (world_) adapter_.clear(*world_);
        world_ = nullptr;
    }

private:
    nova::Scene& scene_;
    const std::unordered_map<std::uint32_t, nova::Mesh>& customMeshes_;
    nova::Camera& camera_;
    SceneCompatibilityAdapter& adapter_;
    World* world_ = nullptr;
};

} // namespace nova::core
