#include "Core/Engine.h"
#include "Core/World.h"
#include <any>
#include <cassert>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
struct TransformComponent{float x=0,y=0;};
struct TestEvent{int value=0;};
class TestSubsystem final:public nova::core::ISubsystem{
 int&updates_;int&shutdowns_;
public:TestSubsystem(int&u,int&s):updates_(u),shutdowns_(s){}
 std::string_view name()const noexcept override{return "TestSubsystem";}
 bool initialize(nova::core::SubsystemContext&)override{return true;}
 void update(float dt)override{assert(dt>=0&&dt<=0.25f);++updates_;}
 void shutdown()noexcept override{++shutdowns_;}
};
int main(){
 nova::core::World world;auto e=world.create();assert(world.valid(e));auto&t=world.emplace<TransformComponent>(e);t.x=3;assert(world.get<TransformComponent>(e)->x==3);auto stale=e;assert(world.destroy(e));assert(!world.valid(stale));auto e2=world.create();assert(e2.index==stale.index&&e2.generation!=stale.generation);
 nova::core::ReflectionRegistry reflection;reflection.registerType<TransformComponent>("Transform").property("x",&TransformComponent::x).property("y",&TransformComponent::y);TransformComponent value{1,2};auto*d=reflection.find<TransformComponent>();assert(d&&d->findProperty("x"));auto*p=d->findProperty("x");assert(std::any_cast<float>(p->get(&value))==1);assert(p->set(&value,std::any(8.0f))&&value.x==8);assert(!p->set(&value,std::any(std::string("bad"))));
 nova::core::EventBus events;int received=0;auto token=events.subscribe<TestEvent>([&](const TestEvent&x){received+=x.value;});events.publish(TestEvent{4});assert(received==4);assert(events.unsubscribe<TestEvent>(token));
 nova::core::JobSystem jobs;assert(jobs.start(2));auto future=jobs.submit([]{return 42;});assert(future.get()==42);jobs.stop();assert(!jobs.running());
 nova::core::Engine engine;int updates=0,shutdowns=0;assert(engine.registerSubsystem(std::make_unique<TestSubsystem>(updates,shutdowns)));assert(!engine.registerSubsystem(std::make_unique<TestSubsystem>(updates,shutdowns)));assert(engine.initialize(2));assert(engine.update(0.016f)&&updates==1);assert(!engine.update(std::nanf("")));engine.shutdown();assert(engine.state()==nova::core::EngineState::Stopped&&shutdowns==1);
 std::cout<<"Novaingine core foundation tests passed\n";return 0;
}