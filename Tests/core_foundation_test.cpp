#include "Core/Engine.h"
#include "Core/NativeTypeRegistration.h"
#include "Scene/SceneCompatibilitySubsystem.h"
#include <any>
#include <cassert>
#include <cmath>
#include <iostream>
#include <memory>
#include <string_view>
#include <unordered_map>
struct TestEvent{int value=0;};
class TestSubsystem final:public nova::core::ISubsystem{
 int&updates_;int&shutdowns_;
public:TestSubsystem(int&u,int&s):updates_(u),shutdowns_(s){}
 std::string_view name()const noexcept override{return "TestSubsystem";}
 bool initialize(nova::core::SubsystemContext&c)override{auto e=c.world.create();c.world.emplace<nova::core::TransformComponent>(e);return c.reflection.find<nova::Camera>()!=nullptr;}
 void update(float dt)override{assert(dt>=0&&dt<=0.25f);++updates_;}
 void shutdown()noexcept override{++shutdowns_;}
};
static void testReflection(){
 nova::core::ReflectionRegistry r;nova::core::registerNovaEngineTypes(r);
 assert(r.find<nova::Transform>()&&r.find<nova::Mesh>()&&r.find<nova::Material>()&&r.find<nova::Camera>());
 nova::Transform t;auto*p=r.find<nova::Transform>()->findProperty("position");assert(p&&p->set(&t,std::any(nova::Vec3(1,2,3)))&&t.position.x==1.0f);
 nova::Mesh m;auto*c=r.find<nova::Mesh>()->findProperty("vertexCount");assert(c&&c->isReadOnly()&&std::any_cast<std::size_t>(c->get(&m))==0U);
}
static void testSceneAdapter(){
 nova::Scene s;nova::Transform t;auto id=s.addObject("Adapter Cube",nova::PrimitiveType::Cube,t,nova::Color(.2f,.4f,.6f,1));
 std::unordered_map<std::uint32_t,nova::Mesh>meshes;nova::Mesh m;
 m.addVertex(nova::Vertex(nova::Vec3(0,0,0),nova::Vec3(0,1,0),0,0));m.addVertex(nova::Vertex(nova::Vec3(1,0,0),nova::Vec3(0,1,0),1,0));m.addVertex(nova::Vertex(nova::Vec3(0,1,0),nova::Vec3(0,1,0),0,1));m.addTriangle(0,1,2);meshes.emplace(id,m);
 nova::core::World w;nova::core::SceneCompatibilityAdapter a;auto first=a.synchronize(s,meshes,w);assert(first.created==1&&first.updated==1);
 auto e=a.entityForLegacyId(id);assert(w.valid(e)&&w.get<nova::core::TransformComponent>(e)&&w.get<nova::core::MeshComponent>(e)->customGeometry&&w.get<nova::core::MeshComponent>(e)->vertexCount==3);
 auto same=a.synchronize(s,meshes,w);assert(same.unchanged==1&&same.updated==0);
 nova::Transform moved=t;moved.position.x=5;assert(s.setTransform(id,moved));auto changed=a.synchronize(s,meshes,w);assert(changed.updated==1&&w.get<nova::core::TransformComponent>(e)->value.position.x==5);
 assert(s.removeObject(id));auto removed=a.synchronize(s,meshes,w);assert(removed.removed==1&&!w.valid(e));
}
static void testEventsAndJobs(){
 nova::core::EventBus events;int received=0;auto token=events.subscribe<TestEvent>([&](const TestEvent&e){received+=e.value;});events.publish(TestEvent{5});assert(received==5&&events.unsubscribe<TestEvent>(token));events.publish(TestEvent{10});assert(received==5);
 nova::core::JobSystem jobs;assert(jobs.start(2));auto result=jobs.submit([]{return 42;});assert(result.get()==42);jobs.stop();assert(!jobs.running());
}
static void testEngine(){
 nova::core::Engine e;nova::core::registerNovaEngineTypes(e.reflection());int updates=0,stops=0;
 assert(e.registerSubsystem(std::make_unique<TestSubsystem>(updates,stops)));assert(!e.registerSubsystem(std::make_unique<TestSubsystem>(updates,stops)));
 assert(e.initialize(2)&&e.world().entityCount()==1);assert(e.update(.016f)&&updates==1);assert(!e.update(std::nanf("")));
 e.shutdown();assert(e.state()==nova::core::EngineState::Stopped&&e.world().entityCount()==0&&stops==1);
}
int main(){testReflection();testSceneAdapter();testEventsAndJobs();testEngine();std::cout<<"Novaingine core architecture integration tests passed\n";return 0;}
