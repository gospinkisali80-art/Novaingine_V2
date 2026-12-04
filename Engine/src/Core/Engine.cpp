#include "Engine.h"
#include <algorithm>
#include <cmath>
#include <thread>
namespace nova::core{
Engine::~Engine(){shutdown();}
bool Engine::registerSubsystem(std::unique_ptr<ISubsystem>s){if(!s||state_!=EngineState::Stopped||s->name().empty())return false;for(const auto&x:systems_)if(x->name()==s->name())return false;systems_.push_back(std::move(s));return true;}
std::size_t Engine::defaultWorkerCount()const noexcept{auto n=std::thread::hardware_concurrency();return n<=2U?1U:std::min<std::size_t>(4,n-1U);}
bool Engine::initialize(std::size_t workers){if(state_==EngineState::Running)return true;if(state_!=EngineState::Stopped)return false;state_=EngineState::Initializing;if(!jobs_.start(workers?workers:defaultWorkerCount())){state_=EngineState::Stopped;return false;}SubsystemContext context{events_,jobs_,world_,reflection_};for(std::size_t i=0;i<systems_.size();++i){bool ok=false;try{ok=systems_[i]->initialize(context);}catch(...){ok=false;}if(!ok){systems_[i]->shutdown();jobs_.stop();while(initialized_)systems_[--initialized_]->shutdown();world_.clear();events_.clear();state_=EngineState::Stopped;return false;}++initialized_;}state_=EngineState::Running;return true;}
bool Engine::update(float dt){if(state_!=EngineState::Running||!std::isfinite(dt))return false;const float safe=std::clamp(dt,0.0f,0.25f);try{for(std::size_t i=0;i<initialized_;++i)systems_[i]->update(safe);}catch(...){shutdown();return false;}return true;}
void Engine::shutdown()noexcept{if(state_==EngineState::Stopped)return;state_=EngineState::ShuttingDown;jobs_.stop();while(initialized_)systems_[--initialized_]->shutdown();world_.clear();events_.clear();state_=EngineState::Stopped;}
} // namespace nova::core
