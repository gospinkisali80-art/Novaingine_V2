#pragma once
#include "World.h"
#include "../Camera/Camera.h"
#include <cstdint>
#include <cmath>
#include <unordered_map>
#include <vector>
namespace nova::core {
struct TransformComponent { nova::Transform value; };
struct HierarchyComponent { Entity parent; std::vector<Entity> children; };
struct WorldTransformComponent { nova::Mat4 matrix; };
inline nova::Mat4 multiplyTransformMatrices(const nova::Mat4& a,const nova::Mat4& b) {
 nova::Mat4 r;
 for(int c=0;c<4;++c) for(int row=0;row<4;++row)
  r.m[c*4+row]=a.m[row]*b.m[c*4]+a.m[4+row]*b.m[c*4+1]+a.m[8+row]*b.m[c*4+2]+a.m[12+row]*b.m[c*4+3];
 return r;
}
inline nova::Mat4 makeLocalTransformMatrix(const nova::Transform& t) {
 constexpr float d=0.017453292519943295f;
 const float rx=t.rotation.x*d,ry=t.rotation.y*d,rz=t.rotation.z*d;
 const float cx=std::cos(rx),sx=std::sin(rx),cy=std::cos(ry),sy=std::sin(ry),cz=std::cos(rz),sz=std::sin(rz);
 nova::Mat4 x,y,z,s,tr;
 x.m[5]=cx;x.m[6]=sx;x.m[9]=-sx;x.m[10]=cx;
 y.m[0]=cy;y.m[2]=-sy;y.m[8]=sy;y.m[10]=cy;
 z.m[0]=cz;z.m[1]=sz;z.m[4]=-sz;z.m[5]=cz;
 s.m[0]=t.scale.x;s.m[5]=t.scale.y;s.m[10]=t.scale.z;
 tr.m[12]=t.position.x;tr.m[13]=t.position.y;tr.m[14]=t.position.z;
 return multiplyTransformMatrices(tr,multiplyTransformMatrices(z,multiplyTransformMatrices(y,multiplyTransformMatrices(x,s))));
}
inline nova::Vec3 transformPoint(const nova::Mat4& m,const nova::Vec3& p) {
 const float x=m.m[0]*p.x+m.m[4]*p.y+m.m[8]*p.z+m.m[12];
 const float y=m.m[1]*p.x+m.m[5]*p.y+m.m[9]*p.z+m.m[13];
 const float z=m.m[2]*p.x+m.m[6]*p.y+m.m[10]*p.z+m.m[14];
 const float w=m.m[3]*p.x+m.m[7]*p.y+m.m[11]*p.z+m.m[15];
 return std::fabs(w)>0.000001f&&std::fabs(w-1.0f)>0.000001f?nova::Vec3(x/w,y/w,z/w):nova::Vec3(x,y,z);
}
inline nova::Vec3 transformAxisScale(const nova::Mat4& m) {
 auto length=[&](int c){float x=m.m[c*4],y=m.m[c*4+1],z=m.m[c*4+2];return std::sqrt(x*x+y*y+z*z);};
 return nova::Vec3(length(0),length(1),length(2));
}

// Convert a world-space direction/translation delta into the local coordinate
// system defined by an affine parent matrix. Translation is deliberately ignored.
inline bool inverseTransformVector(
    const nova::Mat4& matrix, const nova::Vec3& value, nova::Vec3& local) noexcept {
 const float a=matrix.m[0], b=matrix.m[4], c=matrix.m[8];
 const float d=matrix.m[1], e=matrix.m[5], f=matrix.m[9];
 const float g=matrix.m[2], h=matrix.m[6], i=matrix.m[10];
 const float determinant=a*(e*i-f*h)-b*(d*i-f*g)+c*(d*h-e*g);
 if(!std::isfinite(determinant)||std::fabs(determinant)<1e-8f)return false;
 const float inv=1.0f/determinant;
 local.x=((e*i-f*h)*value.x+(c*h-b*i)*value.y+(b*f-c*e)*value.z)*inv;
 local.y=((f*g-d*i)*value.x+(a*i-c*g)*value.y+(c*d-a*f)*value.z)*inv;
 local.z=((d*h-e*g)*value.x+(b*g-a*h)*value.y+(a*e-b*d)*value.z)*inv;
 return std::isfinite(local.x)&&std::isfinite(local.y)&&std::isfinite(local.z);
}
class TransformHierarchySystem {
public:
 static bool update(World& world) {
  std::vector<Entity> nodes;
  world.each<TransformComponent>([&](Entity e,TransformComponent&){nodes.push_back(e);});
  std::unordered_map<Entity,std::uint8_t,EntityHash> state;state.reserve(nodes.size());
  for(Entity e:nodes)if(!compute(e,world,state))return false;
  return true;
 }
private:
 static bool compute(Entity e,World& world,std::unordered_map<Entity,std::uint8_t,EntityHash>& state) {
  if(!world.valid(e))return false;
  const auto* local=world.get<TransformComponent>(e);if(!local)return false;
  auto it=state.find(e);if(it!=state.end()){if(it->second==1U)return false;if(it->second==2U)return true;}
  state[e]=1U;
  nova::Mat4 result=makeLocalTransformMatrix(local->value);
  const auto* h=world.get<HierarchyComponent>(e);
  if(h&&h->parent){
   if(!world.valid(h->parent)||!world.has<TransformComponent>(h->parent)||!compute(h->parent,world,state))return false;
   const auto* parent=world.get<WorldTransformComponent>(h->parent);if(!parent)return false;
   result=multiplyTransformMatrices(parent->matrix,result);
  }
  world.set<WorldTransformComponent>(e,WorldTransformComponent{result});state[e]=2U;return true;
 }
};
} // namespace nova::core
