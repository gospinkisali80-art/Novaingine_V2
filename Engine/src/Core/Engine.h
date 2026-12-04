#pragma once
#include "EventBus.h"
#include "JobSystem.h"
#include "Reflection.h"
#include "Subsystem.h"
#include "World.h"
#include <cstddef>
#include <memory>
#include <vector>
namespace nova::core{
enum class EngineState{Stopped,Initializing,Running,ShuttingDown};
class Engine{
public:
 Engine()=default;Engine(const Engine&)=delete;Engine&operator=(const Engine&)=delete;~Engine();
 bool registerSubsystem(std::unique_ptr<ISubsystem>);
 bool initialize(std::size_t workerCount=0);bool update(float);void shutdown()noexcept;
 EngineState state()const noexcept{return state_;}bool running()const noexcept{return state_==EngineState::Running;}
 EventBus&events()noexcept{return events_;}JobSystem&jobs()noexcept{return jobs_;}
 World&world()noexcept{return world_;}const World&world()const noexcept{return world_;}
 ReflectionRegistry&reflection()noexcept{return reflection_;}
 std::size_t subsystemCount()const noexcept{return systems_.size();}
private:
 std::size_t defaultWorkerCount()const noexcept;
 std::vector<std::unique_ptr<ISubsystem>>systems_;std::size_t initialized_=0;
 EventBus events_;JobSystem jobs_;World world_;ReflectionRegistry reflection_;
 EngineState state_=EngineState::Stopped;
};
}