// Miune — CrossThreadState: observable state that any thread can write.
#pragma once

#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <source_location>
#include <type_traits>
#include <utility>
#include <vector>

#include "miune/core/composer.hpp"
#include "miune/core/post_queue.hpp"
#include "miune/core/state.hpp"
#include "miune/core/keep.hpp"

namespace miune { inline namespace v1 {

// Like State<T>, but every function here may be called on any thread. A write
// wakes the window, which recomposes what read the value:
//
//   static Element Speed(CrossThreadState<float> knots) {
//       return Text(std::to_string(knots.copy()));
//   }
//   // on a worker thread:
//   knots = sensor.read();
//
// Only the newest value is shown: a thread that writes a thousand times a
// second costs one recomposition per frame. To see every one of them, collect
// them in the value (update), or use App::post.
//
// Copies share the value, and may outlive the window and the App. Reading and
// writing copy T while other threads wait, so make a large one a
// std::shared_ptr<const T>.
template <typename T>
class CrossThreadState {
public:
    CrossThreadState() : CrossThreadState(T{}) {}
    explicit CrossThreadState(T v) : data_(std::make_shared<Data>(std::move(v))) {}

    CrossThreadState(const CrossThreadState&) = default;
    CrossThreadState& operator=(const CrossThreadState&) = default;

    // A copy of the newest value. A section and onDraw get the one that belongs to the
    // frame they are part of, the same at every read. Nothing looks at the value without
    // a copy, because another thread may write it at any moment.
    [[nodiscard]] T copy() const {
        Composer* c = detail::tlsCurrentComposer;
        if (c && c->activeGroupId() >= 0) return data_->shownBy(*c)->get();
        const std::lock_guard lock(data_->mutex);
        return data_->value;
    }

    // As with State, what is const is the handle, not the value.
    void set(T v) const {
        // Swapped, so the old value is destroyed outside of the lock.
        const std::lock_guard lock(data_->mutex);
        std::swap(data_->value, v);
        data_->changed(data_);
    }
    CrossThreadState& operator=(T v) {
        set(std::move(v));
        return *this;
    }
    const CrossThreadState& operator=(T v) const {
        set(std::move(v));
        return *this;
    }

    // As in a std::atomic: each reads and writes in one step, so no step of another thread
    // is lost, and returns the value it wrote. After total++, it is the value before.
    // A type that is not cheap to copy returns nothing.
    template <typename V>
        requires requires(T& value, const V& by) { value += by; }
    auto operator+=(const V& by) const {
        return changed([&by](T& value) { value += by; });
    }
    template <typename V>
        requires requires(T& value, const V& by) { value -= by; }
    auto operator-=(const V& by) const {
        return changed([&by](T& value) { value -= by; });
    }
    auto operator++() const
        requires requires(T& value) { ++value; }
    {
        return changed([](T& value) { ++value; });
    }
    auto operator--() const
        requires requires(T& value) { --value; }
    {
        return changed([](T& value) { --value; });
    }
    T operator++(int) const
        requires requires(T& value) { ++value; }
    {
        std::optional<T> before;
        update([&before](T& value) {
            before = value;
            ++value;
        });
        return *before;
    }
    T operator--(int) const
        requires requires(T& value) { --value; }
    {
        std::optional<T> before;
        update([&before](T& value) {
            before = value;
            --value;
        });
        return *before;
    }

    // Changes a part of a larger value, with no other write in between:
    //   log.update([&](std::vector<Line>& lines) { lines.push_back(line); });
    // fn must not use this CrossThreadState.
    template <typename F>
    void update(F&& fn) const {
        const std::lock_guard lock(data_->mutex);
        std::forward<F>(fn)(data_->value);
        data_->changed(data_);
    }

    // These only say what to write instead.
    template <typename V>
    friend T operator+(const CrossThreadState&, const V&) {
        static_assert(!sizeof(V), "miune: total = total + 1 can lose a step of another thread. "
                                  "Write total += 1, or read with total.copy() + 1.");
    }
    template <typename V>
    friend T operator-(const CrossThreadState&, const V&) {
        static_assert(!sizeof(V), "miune: total = total - 1 can lose a step of another thread. "
                                  "Write total -= 1, or read with total.copy() - 1.");
    }

    // Whether both are handles of one state, whatever its value is.
    [[nodiscard]] bool isSameState(const CrossThreadState& other) const {
        return data_ == other.data_;
    }

private:
    // Changes the value with fn, and returns it when a copy is cheap.
    template <typename F>
    auto changed(F&& fn) const {
        if constexpr (std::is_trivially_copyable_v<T>) {
            std::optional<T> after;
            update([&](T& value) {
                fn(value);
                after = value;
            });
            return *after;
        } else {
            update(std::forward<F>(fn));
        }
    }

    // One Composer that shows the value. `shown` belongs to its thread, and is
    // an ordinary state there: it has the readers, and it changes only between
    // frames.
    struct Viewer {
        std::shared_ptr<detail::PostQueue> ui;
        std::shared_ptr<MutableState<T>> shown;
        bool told = false;   // a refresh is on its way
    };

    struct Data {
        std::mutex mutex;
        T value;
        std::vector<Viewer> viewers;

        explicit Data(T v) : value(std::move(v)) {}
        // The last copy may go away on any thread; `shown` has to on its own.
        ~Data() {
            for (Viewer& v : viewers) v.ui->post([s = std::move(v.shown)] { (void)s; });
        }

        // On the thread of c, while it composes or draws.
        std::shared_ptr<MutableState<T>> shownBy(Composer& c) {
            const std::lock_guard lock(mutex);
            for (Viewer& v : viewers)
                if (v.ui == c.postQueue()) return v.shown;
            viewers.push_back({c.postQueue(), std::make_shared<MutableState<T>>(value)});
            return viewers.back().shown;
        }

        // With the mutex held.
        void changed(const std::shared_ptr<Data>& self) {
            for (Viewer& v : viewers)
                if (!v.told)
                    v.told = v.ui->post([self, ui = v.ui.get()] { self->refresh(ui); });
            // Not told means that its Composer is gone.
            std::erase_if(viewers, [](const Viewer& v) { return !v.told; });
        }

        // On the thread of the viewer, between frames.
        void refresh(detail::PostQueue* ui) {
            std::shared_ptr<MutableState<T>> shown;
            std::unique_lock lock(mutex);
            for (std::size_t i = 0; i < viewers.size(); ++i) {
                if (viewers[i].ui.get() != ui) continue;
                viewers[i].told = false;
                shown = viewers[i].shown;
                // Not on the screen any more: let it sleep until it is again.
                if (!shown->hasReaders())
                    viewers.erase(viewers.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
            if (!shown || !shown->hasReaders()) return;
            T v = value;
            lock.unlock();
            shown->set(std::move(v));
        }
    };

    std::shared_ptr<Data> data_;
};

template <typename T>
CrossThreadState<T> sharedStateOf(T v) {
    return CrossThreadState<T>(std::move(v));
}

// watch() for a value that any thread may write: a part keeps it, and what reads
// it is redrawn when it changes.
template <typename T>
[[nodiscard]] CrossThreadState<T>
watchAcrossThreads(T value, detail::CallInSection call = std::source_location::current()) {
    detail::checkWatched<T>();
    return detail::keepInSection<CrossThreadState<T>>(
        [&] { return CrossThreadState<T>(std::move(value)); }, call.where);
}

} // namespace v1
} // namespace miune
