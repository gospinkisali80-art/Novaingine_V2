#pragma once
#include <condition_variable>
#include <cstddef>
#include <future>
#include <functional>
#include <mutex>
#include <queue>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>
namespace nova::core {
class JobSystem{
public:
 JobSystem()=default;JobSystem(const JobSystem&)=delete;JobSystem&operator=(const JobSystem&)=delete;~JobSystem(){stop();}
 bool start(std::size_t count){std::unique_lock<std::mutex>l(mutex_);if(started_||!workers_.empty()||count==0)return false;stopping_=false;started_=true;try{workers_.reserve(count);for(std::size_t i=0;i<count;++i)workers_.emplace_back([this]{loop();});}catch(...){stopping_=true;l.unlock();cv_.notify_all();for(auto&t:workers_)if(t.joinable())t.join();l.lock();workers_.clear();started_=false;stopping_=false;return false;}return true;}
 template<class F>auto submit(F&&f)->std::future<typename std::invoke_result<F>::type>{using R=typename std::invoke_result<F>::type;auto task=std::make_shared<std::packaged_task<R()>>(std::forward<F>(f));auto future=task->get_future();{std::lock_guard<std::mutex>l(mutex_);if(!started_||stopping_)throw std::logic_error("JobSystem is not accepting work");queue_.emplace([task]{(*task)();});}cv_.notify_one();return future;}
 void stop()noexcept{{std::lock_guard<std::mutex>l(mutex_);if(!started_)return;stopping_=true;}cv_.notify_all();for(auto&t:workers_)if(t.joinable())t.join();{std::lock_guard<std::mutex>l(mutex_);workers_.clear();while(!queue_.empty())queue_.pop();started_=false;stopping_=false;}}
 bool running()const noexcept{std::lock_guard<std::mutex>l(mutex_);return started_&&!stopping_;}
 std::size_t pendingCount()const noexcept{std::lock_guard<std::mutex>l(mutex_);return queue_.size();}
private:
 void loop()noexcept{for(;;){std::function<void()>task;{std::unique_lock<std::mutex>l(mutex_);cv_.wait(l,[this]{return stopping_||!queue_.empty();});if(stopping_&&queue_.empty())return;task=std::move(queue_.front());queue_.pop();}try{task();}catch(...){/* Keep worker alive; packaged tasks transport exceptions via futures. */}}}
 mutable std::mutex mutex_;std::condition_variable cv_;std::queue<std::function<void()>>queue_;std::vector<std::thread>workers_;bool started_=false,stopping_=false;
};
}