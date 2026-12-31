#include "qwen4_native.hpp"
#include "basalt/program/options.hpp"
#include "basalt/program/gpu_select.hpp"
#include "qwen4_allocations.hpp"
#define NOMINMAX
#include <windows.h>
#include <filesystem>
#include <cstdio>

namespace {
thread_local helix::Qwen4Native* owner = nullptr;
}

namespace helix {
void Qwen4Native::stop() {
    if (!worker.joinable()) return;
    {
        std::lock_guard lock(mu);
        closing = true;
    }
    cv.notify_one();
    worker.join();
    session_ = nullptr;
}

std::string Qwen4Native::start(const basalt::model::ModelAdapter& adapter,
                               const basalt::model::LoadRequest& req, int32_t image_pad) {
    stop();
    if (req.gpus.cards.size() != 1 || req.gpus.cards.front().device != 0)
        return "Native Qwen4 requires CUDA device 0";
    wchar_t self[32768]{};
    auto n = GetModuleFileNameW(nullptr, self, 32768);
    if (!n || n >= 32768) return "Cannot locate application";
    auto profile = std::filesystem::path(self).parent_path() / "qwen4exp-40x256.prof";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(profile, ec)) return "Missing qwen4exp-40x256.prof";
    capacity_ = 0;
    closing = false;
    ready = {};
    auto startup = ready.get_future();
    worker = std::thread([this, &adapter, req, profile, image_pad] {
        owner = this;
        std::string error = "Qwen4 initialization failed before session handoff";
        try {
            auto o = adapter.make_options();
            o->serve = true;
            o->vision = req.vision;
            o->vision_in_engine = req.vision;
            if (req.vision) {
                o->image_pad_id = image_pad;
                o->image_pad_given = true;
            }
            o->model = req.paths.front();
            o->gpus = req.gpus;
            o->max_context = req.max_context;
            o->kv = req.kv;
            o->kv_floor = req.kv_floor;
            o->spec = req.spec;
            o->spec_given = true;
            o->vram_reserve_mib = req.vram_reserve_mib;
            o->vram_reserve_given = true;
            auto path = profile.u8string();
            o->expert_profile.assign(path.begin(), path.end());
            std::vector<basalt::program::GpuCard> cards{req.gpus.cards.front().info};
            if (cudaSetDevice(0) != cudaSuccess) error = "Cannot select CUDA device";
            else if (adapter.finish_flags(*o)) error = "Invalid Qwen4 flags";
            else {
                Qwen4Allocations allocations;
                if (auto rc = adapter.run(*o, cards)) error += " (code " + std::to_string(*rc) + ")";
            }
        } catch (const std::exception& e) { error = e.what(); }
        owner = nullptr;
        if (!session_) ready.set_value(error);
    });
    auto error = startup.get();
    if (!error.empty()) stop();
    return error;
}

int Qwen4Native::serve(basalt::model::Started& started, int64_t capacity) {
    if (started.sessions.size() != 1 || capacity <= 0) return 1;
    auto& sess = *started.sessions.front();
    auto result = sess.prepare();
    if (!result.ok()) {
        std::fprintf(stderr, "Qwen4 session prepare failed: %s\n", result.message.c_str());
        return 1;
    }
    session_ = &sess;
    capacity_ = capacity;
    ready.set_value({});
    for (;;) {
        std::unique_lock lock(mu);
        cv.wait(lock, [&]{ return closing || pending; });
        if (closing) break;
        auto work = std::exchange(pending, {});
        lock.unlock();
        work();
    }
    sess.end_serving();
    return 0;
}
}

// Supply the session driver before the static serve_shared archive is searched.
namespace basalt::program::serve {
int run_session(CommonOptions& o, basalt::core::ModelFile&, const basalt::model::ModelAdapter&,
                basalt::model::Started& started) {
    return owner ? owner->serve(started, o.max_context) : 1;
}
}
