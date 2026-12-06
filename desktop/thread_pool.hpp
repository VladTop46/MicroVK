#pragma once
#include <atomic>
#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>
namespace mvk { namespace portable {
// Single synchronous submitter. Caller participates; workers live until destruction.
class ThreadPool {
    std::vector<std::thread> threads;
    std::mutex mutex;
    std::condition_variable wake, done;
    bool stop=false;
    size_t generation=0, pending=0, count=0;
    std::atomic<size_t> next{0};
    std::function<void(size_t)> job;
    std::exception_ptr failure;
    void work() {
        try { for(size_t i; (i=next.fetch_add(1,std::memory_order_relaxed))<count;) job(i); }
        catch(...) { std::lock_guard<std::mutex> lock(mutex); if(!failure)failure=std::current_exception(); }
    }
    void worker() {
        size_t seen=0;
        std::unique_lock<std::mutex> lock(mutex);
        for(;;) {
            wake.wait(lock,[&]{return stop||generation!=seen;});
            if(stop)return;
            seen=generation; lock.unlock(); work(); lock.lock();
            if(--pending==0)done.notify_one();
        }
    }
    void shutdown() {
        {std::lock_guard<std::mutex> lock(mutex);stop=true;}
        wake.notify_all();for(auto &t:threads)t.join();
    }
public:
    explicit ThreadPool(unsigned workers) {
        try {for(unsigned i=1;i<workers;++i)threads.emplace_back([this]{worker();});}
        catch(...) {shutdown();throw;}
    }
    ~ThreadPool(){shutdown();}
    ThreadPool(const ThreadPool&)=delete;
    ThreadPool& operator=(const ThreadPool&)=delete;
    template<class F> void run(size_t jobs,F fn) {
        if(!jobs)return;
        if(threads.empty()||jobs==1){for(size_t i=0;i<jobs;++i)fn(i);return;}
        {std::lock_guard<std::mutex> lock(mutex);job=fn;count=jobs;next.store(0,std::memory_order_relaxed);pending=threads.size();failure=nullptr;++generation;}
        wake.notify_all();work();
        std::unique_lock<std::mutex> lock(mutex);done.wait(lock,[&]{return pending==0;});job=nullptr;
        if(failure)std::rethrow_exception(failure);
    }
};
}}
