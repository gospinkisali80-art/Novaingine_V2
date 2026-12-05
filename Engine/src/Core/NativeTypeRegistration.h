#pragma once
#include "Reflection.h"
#include "../Camera/Camera.h"
#include "../Geometry/Mesh.h"
#include "../Scene/Scene.h"
#include "../Scene/SceneCompatibilitySubsystem.h"
namespace nova::core{
inline void registerNovaEngineTypes(ReflectionRegistry&r){
 if(!r.find<nova::Vec3>())r.registerType<nova::Vec3>("Vec3").property("x",&nova::Vec3::x).property("y",&nova::Vec3::y).property("z",&nova::Vec3::z);
 if(!r.find<nova::Transform>())r.registerType<nova::Transform>("Transform").property("position",&nova::Transform::position).property("rotation",&nova::Transform::rotation).property("scale",&nova::Transform::scale);
 if(!r.find<nova::Color>())r.registerType<nova::Color>("Color").property("r",&nova::Color::r).property("g",&nova::Color::g).property("b",&nova::Color::b).property("a",&nova::Color::a);
 if(!r.find<nova::Material>())r.registerType<nova::Material>("Material").property("baseColor",&nova::Material::baseColor).property("roughness",&nova::Material::roughness).property("metallic",&nova::Material::metallic);
 if(!r.find<nova::Camera>())r.registerType<nova::Camera>("Camera").property("position",&nova::Camera::position).property("target",&nova::Camera::target).property("yaw",&nova::Camera::yaw).property("pitch",&nova::Camera::pitch).property("fieldOfView",&nova::Camera::fieldOfView).property("nearPlane",&nova::Camera::nearPlane).property("farPlane",&nova::Camera::farPlane).property("movementSpeed",&nova::Camera::movementSpeed);
 if(!r.find<nova::Mesh>())r.registerType<nova::Mesh>("Mesh").readOnlyProperty<std::size_t>("vertexCount",[](const nova::Mesh&m){return m.vertexCount();}).readOnlyProperty<std::size_t>("indexCount",[](const nova::Mesh&m){return m.indexCount();}).readOnlyProperty<std::size_t>("triangleCount",[](const nova::Mesh&m){return m.triangleCount();}).readOnlyProperty<std::uint64_t>("revision",[](const nova::Mesh&m){return m.revision();}).readOnlyProperty<std::uint64_t>("topologyRevision",[](const nova::Mesh&m){return m.topologyRevision();}).readOnlyProperty<bool>("valid",[](const nova::Mesh&m){return m.isValid();});
 if(!r.find<nova::SceneObject>())r.registerType<nova::SceneObject>("SceneObject").property("id",&nova::SceneObject::id).property("name",&nova::SceneObject::name).property("primitive",&nova::SceneObject::primitive).property("transform",&nova::SceneObject::transform).property("color",&nova::SceneObject::color).property("material",&nova::SceneObject::material).property("visible",&nova::SceneObject::visible).property("castsShadow",&nova::SceneObject::castsShadow).property("isStatic",&nova::SceneObject::isStatic);
 if(!r.find<SceneObjectLinkComponent>())r.registerType<SceneObjectLinkComponent>("SceneObjectLink").property("legacyId",&SceneObjectLinkComponent::legacyId).property("name",&SceneObjectLinkComponent::name).property("primitive",&SceneObjectLinkComponent::primitive).property("order",&SceneObjectLinkComponent::order).property("visible",&SceneObjectLinkComponent::visible).property("castsShadow",&SceneObjectLinkComponent::castsShadow).property("isStatic",&SceneObjectLinkComponent::isStatic).property("selected",&SceneObjectLinkComponent::selected);
 if(!r.find<TransformComponent>())r.registerType<TransformComponent>("TransformComponent").property("value",&TransformComponent::value);
 if(!r.find<MaterialResourceHandle>())r.registerType<MaterialResourceHandle>("MaterialResourceHandle").property("assetId",&MaterialResourceHandle::assetId).property("revision",&MaterialResourceHandle::revision);
 if(!r.find<MaterialComponent>())r.registerType<MaterialComponent>("MaterialComponent").property("resource",&MaterialComponent::resource).property("color",&MaterialComponent::color).property("material",&MaterialComponent::material);
 if(!r.find<MeshResourceHandle>())r.registerType<MeshResourceHandle>("MeshResourceHandle").property("assetId",&MeshResourceHandle::assetId).property("revision",&MeshResourceHandle::revision).property("topologyRevision",&MeshResourceHandle::topologyRevision);
 if(!r.find<MeshComponent>())r.registerType<MeshComponent>("MeshComponent").property("resource",&MeshComponent::resource).property("customGeometry",&MeshComponent::customGeometry).readOnlyProperty<std::size_t>("vertexCount",[](const MeshComponent&m){return m.vertexCount;}).readOnlyProperty<std::size_t>("indexCount",[](const MeshComponent&m){return m.indexCount;});
 if(!r.find<CameraComponent>())r.registerType<CameraComponent>("CameraComponent").property("value",&CameraComponent::value).property("active",&CameraComponent::active);
 if(!r.find<HierarchyComponent>())r.registerType<HierarchyComponent>("HierarchyComponent").property("parent",&HierarchyComponent::parent).property("children",&HierarchyComponent::children);
 if(!r.find<WorldTransformComponent>())r.registerType<WorldTransformComponent>("WorldTransformComponent").property("matrix",&WorldTransformComponent::matrix);
}
} // namespace nova::core
