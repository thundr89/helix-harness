#pragma once
#include "basalt/model/adapter.hpp"
#include <condition_variable>
#include <functional>
#include <future>
#include <mutex>
#include <thread>
#include <utility>
#include <memory>

namespace helix {
// run_engine owns the backing allocations on its stack. All session calls
// stay on that thread until run_session returns. The backend serializes
// callers with op_mu. Cancellation remains a direct atomic store.
class Qwen4Native {
    std::mutex mu;
    std::condition_variable cv;
    std::function<void()> pending;
    std::thread worker;
    bool closing = false;
    std::promise<std::string> ready;
    basalt::model::ModelSession* session_ = nullptr;
    int64_t capacity_ = 0;
public:
    ~Qwen4Native() { stop(); }
    void stop();
    std::string start(const basalt::model::ModelAdapter&, const basalt::model::LoadRequest&, int32_t image_pad);
    int serve(basalt::model::Started&, int64_t capacity);
    bool active() const { return session_ != nullptr; }
    basalt::model::ModelSession& session() const { return *session_; }
    int64_t capacity() const { return capacity_; }

    template<class F> auto invoke(F fn) -> std::invoke_result_t<F> {
        if (!active()) return fn();
        auto task = std::make_shared<std::packaged_task<std::invoke_result_t<F>()>>(std::move(fn));
        auto done = task->get_future();
        {
            std::lock_guard lock(mu);
            pending = [task] { (*task)(); };
        }
        cv.notify_one();
        return done.get();
    }
};
}
