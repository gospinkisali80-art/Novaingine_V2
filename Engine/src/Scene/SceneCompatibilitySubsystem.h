#pragma once
#include "../Core/Subsystem.h"
#include "Scene.h"
#include "../Geometry/Mesh.h"
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
namespace nova::core{
struct SceneObjectLinkComponent{std::uint32_t legacyId=0;std::string name;nova::PrimitiveType primitive=nova::PrimitiveType::Cube;bool visible=true,castsShadow=true,isStatic=true,selected=false;};
struct TransformComponent{nova::Transform value;};
struct MaterialComponent{nova::Color color;nova::Material material;};
struct MeshComponent{std::uint32_t sourceObjectId=0;bool customGeometry=false;std::size_t vertexCount=0,indexCount=0;};
class SceneCompatibilityAdapter{
public:
 struct SyncStats{std::size_t created=0,updated=0,removed=0,unchanged=0;};
 SyncStats synchronize(const nova::Scene&scene,const std::unordered_map<std::uint32_t,nova::Mesh>&meshes,World&world){
  SyncStats stats;std::unordered_set<std::uint32_t>seen;seen.reserve(scene.objectCount());const auto selected=scene.selectedId();
  for(const auto&o:scene.getObjects()){
   seen.insert(o.id);auto m=meshes.find(o.id);const bool custom=m!=meshes.end();const std::size_t vc=custom?m->second.vertexCount():0,ic=custom?m->second.indexCount():0;
   const auto fp=fingerprint(o,selected==o.id,custom,vc,ic);auto it=entities_.find(o.id);
   if(it==entities_.end()){Record r;r.entity=world.create();it=entities_.emplace(o.id,r).first;++stats.created;}
   if(it->second.fingerprint==fp){++stats.unchanged;continue;}
   const Entity e=it->second.entity;
   world.set<SceneObjectLinkComponent>(e,{o.id,o.name,o.primitive,o.visible,o.castsShadow,o.isStatic,selected==o.id});
   world.set<TransformComponent>(e,{o.transform});
   world.set<MaterialComponent>(e,{o.color,o.material});
   world.set<MeshComponent>(e,{o.id,custom,vc,ic});
   it->second.fingerprint=fp;++stats.updated;
  }
  for(auto it=entities_.begin();it!=entities_.end();){if(!seen.count(it->first)){world.destroy(it->second.entity);it=entities_.erase(it);++stats.removed;}else ++it;}
  return stats;
 }
 Entity entityForLegacyId(std::uint32_t id)const noexcept{auto i=entities_.find(id);return i==entities_.end()?Entity{}:i->second.entity;}
 void clear(World&world){for(const auto&e:entities_)world.destroy(e.second.entity);entities_.clear();}
private:
 struct Record{Entity entity;std::uint64_t fingerprint=0;};
 template<class T>static void mix(std::uint64_t&h,const T&v)noexcept{static_assert(std::is_trivially_copyable<T>::value,"Fingerprint type must be trivial");unsigned char b[sizeof(T)];std::memcpy(b,&v,sizeof(T));for(unsigned char x:b){h^=x;h*=1099511628211ULL;}}
 static void mixString(std::uint64_t&h,const std::string&s)noexcept{for(unsigned char x:s){h^=x;h*=1099511628211ULL;}h^=0xff;h*=1099511628211ULL;}
 static std::uint64_t fingerprint(const nova::SceneObject&o,bool selected,bool custom,std::size_t vc,std::size_t ic)noexcept{
  std::uint64_t h=1469598103934665603ULL;mix(h,o.id);mixString(h,o.name);const int p=static_cast<int>(o.primitive);mix(h,p);
  mix(h,o.transform.position.x);mix(h,o.transform.position.y);mix(h,o.transform.position.z);
  mix(h,o.transform.rotation.x);mix(h,o.transform.rotation.y);mix(h,o.transform.rotation.z);
  mix(h,o.transform.scale.x);mix(h,o.transform.scale.y);mix(h,o.transform.scale.z);
  mix(h,o.color.r);mix(h,o.color.g);mix(h,o.color.b);mix(h,o.color.a);
  mix(h,o.material.baseColor.x);mix(h,o.material.baseColor.y);mix(h,o.material.baseColor.z);mix(h,o.material.roughness);mix(h,o.material.metallic);
  mix(h,o.visible);mix(h,o.castsShadow);mix(h,o.isStatic);mix(h,selected);mix(h,custom);mix(h,vc);mix(h,ic);return h;
 }
 std::unordered_map<std::uint32_t,Record>entities_;
};
class SceneCompatibilitySubsystem final:public ISubsystem{
public:
 SceneCompatibilitySubsystem(nova::Scene&s,const std::unordered_map<std::uint32_t,nova::Mesh>&m):scene_(s),meshes_(m){}
 std::string_view name()const noexcept override{return "LegacySceneCompatibility";}
 bool initialize(SubsystemContext&c)override{world_=&c.world;adapter_.synchronize(scene_,meshes_,*world_);return true;}
 void update(float)override{if(world_)adapter_.synchronize(scene_,meshes_,*world_);}
 void shutdown()noexcept override{if(world_)adapter_.clear(*world_);world_=nullptr;}
 const SceneCompatibilityAdapter&adapter()const noexcept{return adapter_;}
private:nova::Scene&scene_;const std::unordered_map<std::uint32_t,nova::Mesh>&meshes_;World*world_=nullptr;SceneCompatibilityAdapter adapter_;
};
} // namespace nova::core
