#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
#include "../Scene/Scene.h"
namespace nova {
enum class AnimationInterpolation : int { Linear=0, Smooth=1, Step=2 };
struct AnimationKeyframe { float time=0.0f; Transform value; AnimationInterpolation interpolation=AnimationInterpolation::Linear; };
struct AnimationTrack { uint32_t objectId=0; std::vector<AnimationKeyframe> keyframes; };
struct AnimationClip { std::string name="Animation"; float duration=5.0f; float framesPerSecond=30.0f; bool loop=true; std::vector<AnimationTrack> tracks; };
struct AnimationPlayer { int clipIndex=0; float time=0.0f; bool playing=false; };
class AnimationSystem {
public:
 std::vector<AnimationClip> clips; int activeClip=0;
 void clear(){clips.clear();activeClip=0;}
 bool addClip(const std::string& name,float duration,float fps,bool loop){
  if(clips.size()>=128||!std::isfinite(duration)||!std::isfinite(fps)||duration<0.1f||duration>3600.0f||fps<1.0f||fps>240.0f)return false;
  AnimationClip c;c.name=name.empty()?"Animation":name.substr(0,80);c.duration=duration;c.framesPerSecond=fps;c.loop=loop;clips.push_back(std::move(c));activeClip=(int)clips.size()-1;return true;
 }
 AnimationClip* currentClip(){return activeClip<0||(size_t)activeClip>=clips.size()?nullptr:&clips[(size_t)activeClip];}
 const AnimationClip* currentClip()const{return activeClip<0||(size_t)activeClip>=clips.size()?nullptr:&clips[(size_t)activeClip];}
 static bool finiteTransform(const Transform&t){return std::isfinite(t.position.x)&&std::isfinite(t.position.y)&&std::isfinite(t.position.z)&&std::isfinite(t.rotation.x)&&std::isfinite(t.rotation.y)&&std::isfinite(t.rotation.z)&&std::isfinite(t.scale.x)&&std::isfinite(t.scale.y)&&std::isfinite(t.scale.z);}
 bool setKeyframe(uint32_t id,float time,const Transform&v,AnimationInterpolation mode=AnimationInterpolation::Linear){
  AnimationClip*c=currentClip();if(!c||!id||!std::isfinite(time)||!finiteTransform(v)||c->tracks.size()>=10000)return false;time=std::clamp(time,0.0f,c->duration);
  AnimationTrack*t=nullptr;for(auto&x:c->tracks)if(x.objectId==id){t=&x;break;}if(!t){c->tracks.push_back(AnimationTrack{});t=&c->tracks.back();t->objectId=id;}
  auto it=std::lower_bound(t->keyframes.begin(),t->keyframes.end(),time,[](const AnimationKeyframe&k,float v){return k.time<v;});
  if(it!=t->keyframes.end()&&std::fabs(it->time-time)<0.0005f){it->value=v;it->interpolation=mode;return true;}
  if(t->keyframes.size()>=100000)return false;t->keyframes.insert(it,AnimationKeyframe{time,v,mode});return true;
 }
 bool removeKeyframe(uint32_t id,float time,float tolerance){
  AnimationClip*c=currentClip();if(!c||!id||!std::isfinite(time))return false;
  for(auto ti=c->tracks.begin();ti!=c->tracks.end();++ti)if(ti->objectId==id){auto&keys=ti->keyframes;auto bestIt=keys.end();float best=std::max(0.0005f,tolerance);for(auto it=keys.begin();it!=keys.end();++it){float d=std::fabs(it->time-time);if(d<=best){best=d;bestIt=it;}}if(bestIt==keys.end())return false;keys.erase(bestIt);if(keys.empty())c->tracks.erase(ti);return true;}return false;
 }
 static float mix(float a,float b,float t){return a+(b-a)*t;}
 static float mixAngle(float a,float b,float t){return a+(std::fmod(b-a+540.0f,360.0f)-180.0f)*t;}
 static Transform sample(const AnimationTrack&t,float time){
  if(t.keyframes.empty())return Transform();if(time<=t.keyframes.front().time)return t.keyframes.front().value;if(time>=t.keyframes.back().time)return t.keyframes.back().value;
  auto b=std::upper_bound(t.keyframes.begin(),t.keyframes.end(),time,[](float x,const AnimationKeyframe&k){return x<k.time;});const auto&a=*(b-1);if(a.interpolation==AnimationInterpolation::Step)return a.value;
  float u=std::clamp((time-a.time)/std::max(0.000001f,b->time-a.time),0.0f,1.0f);if(a.interpolation==AnimationInterpolation::Smooth)u=u*u*(3.0f-2.0f*u);Transform r;
  r.position=Vec3(mix(a.value.position.x,b->value.position.x,u),mix(a.value.position.y,b->value.position.y,u),mix(a.value.position.z,b->value.position.z,u));
  r.rotation=Vec3(mixAngle(a.value.rotation.x,b->value.rotation.x,u),mixAngle(a.value.rotation.y,b->value.rotation.y,u),mixAngle(a.value.rotation.z,b->value.rotation.z,u));
  r.scale=Vec3(mix(a.value.scale.x,b->value.scale.x,u),mix(a.value.scale.y,b->value.scale.y,u),mix(a.value.scale.z,b->value.scale.z,u));return r;
 }
 void evaluate(Scene&s,const AnimationPlayer&p)const{if(p.clipIndex<0||(size_t)p.clipIndex>=clips.size())return;const auto&c=clips[(size_t)p.clipIndex];float time=std::clamp(p.time,0.0f,c.duration);for(const auto&t:c.tracks)if(!t.keyframes.empty())if(auto*o=s.find(t.objectId))o->transform=sample(t,time);}
 void advance(AnimationPlayer&p,float dt)const{if(!p.playing||!std::isfinite(dt)||p.clipIndex<0||(size_t)p.clipIndex>=clips.size())return;const auto&c=clips[(size_t)p.clipIndex];p.time+=std::clamp(dt,0.0f,0.1f);if(c.loop&&c.duration>0.0001f)p.time=std::fmod(p.time,c.duration);else if(p.time>=c.duration){p.time=c.duration;p.playing=false;}}
};
} // namespace nova
