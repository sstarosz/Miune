// Miune — the way into the UI thread: functions any thread can hand over.
#pragma once

#include <functional>
#include <mutex>
#include <utility>
#include <vector>

namespace miune { inline namespace v1 { namespace detail {

// Owned by a Composer, and shared with every CrossThreadState it shows. All of it
// may be called on any thread.
class PostQueue {
public:
    PostQueue() = default;
    PostQueue(const PostQueue&) = delete;
    PostQueue& operator=(const PostQueue&) = delete;

    // False once the Composer is gone; fn is dropped then.
    bool post(std::function<void()> fn) {
        const std::lock_guard lock(mutex_);
        if (closed_) return false;
        waiting_.push_back(std::move(fn));
        wake();
        return true;
    }

    // Everything posted so far, oldest first.
    std::vector<std::function<void()>> take() {
        std::vector<std::function<void()>> out;
        const std::lock_guard lock(mutex_);
        out.swap(waiting_);
        if (out.empty()) awake_ = false;
        return out;
    }

    // Called inside the lock, so the old callback is not running any more once
    // this returns.
    void setWake(std::function<void()> fn) {
        const std::lock_guard lock(mutex_);
        wake_ = std::move(fn);
        awake_ = false;
        if (!waiting_.empty()) wake();
    }

    void close() {
        std::vector<std::function<void()>> dropped;   // destroyed after the lock
        const std::lock_guard lock(mutex_);
        closed_ = true;
        wake_ = nullptr;
        dropped.swap(waiting_);
    }

private:
    std::mutex mutex_;
    std::vector<std::function<void()>> waiting_;
    std::function<void()> wake_;
    bool awake_ = false;   // told, and has not found the queue empty since
    bool closed_ = false;

    void wake() {
        if (awake_ || !wake_) return;
        awake_ = true;
        wake_();
    }
};

}}} // namespace miune::v1::detail
