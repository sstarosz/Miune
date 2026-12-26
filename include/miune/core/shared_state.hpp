// Miune — SharedState: observable state that any thread can write.
#pragma once

#include <cstddef>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

#include "miune/core/composer.hpp"
#include "miune/core/post_queue.hpp"
#include "miune/core/state.hpp"
#include "miune/core/store.hpp"

namespace miune { inline namespace v1 {

// Like State<T>, but every function here may be called on any thread. A write
// wakes the window, which recomposes what read the value:
//
//   static Element Speed(SharedState<float> knots) {
//       return Text(std::to_string(knots.get()));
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
class SharedState {
public:
    SharedState() : SharedState(T{}) {}
    explicit SharedState(T v) : data_(std::make_shared<Data>(std::move(v))) {}

    SharedState(const SharedState&) = default;
    SharedState& operator=(const SharedState&) = default;

    // The newest value. Only a composable and onDraw get the one that belongs
    // to the frame they are part of, the same at every read.
    T get() const {
        Composer* c = detail::tlsCurrentComposer;
        if (c && c->activeGroupId() >= 0) return data_->shownBy(*c)->get();
        const std::lock_guard lock(data_->mutex);
        return data_->value;
    }
    operator T() const { return get(); }
    T operator*() const { return get(); }

    // Looks at the value of this frame, without a copy. Only while a section is
    // built or drawn, where the value stays the same; anywhere else another
    // thread may write it, so this throws std::logic_error. Use copy() there.
    [[nodiscard]] const T& value() const {
        Composer* c = detail::tlsCurrentComposer;
        if (!c || c->activeGroupId() < 0) {
            throw std::logic_error(
                "miune: value() of a state that other threads write works only while a section "
                "is built or drawn. Use copy() here.");
        }
        return data_->shownBy(*c)->get();
    }
    // A copy of the newest value, on any thread.
    [[nodiscard]] T copy() const { return get(); }

    // As with State, what is const is the handle, not the value.
    void set(T v) const {
        // Swapped, so the old value is destroyed outside of the lock.
        const std::lock_guard lock(data_->mutex);
        std::swap(data_->value, v);
        data_->changed(data_);
    }
    SharedState& operator=(T v) {
        set(std::move(v));
        return *this;
    }
    const SharedState& operator=(T v) const {
        set(std::move(v));
        return *this;
    }

    // Changes the value in place, with no other write in between:
    //   hits.update([](int& n) { ++n; });
    // (hits = hits + 1 could lose a step that another thread took meanwhile.)
    // fn must not use this SharedState.
    template <typename F>
    void update(F&& fn) const {
        const std::lock_guard lock(data_->mutex);
        std::forward<F>(fn)(data_->value);
        data_->changed(data_);
    }

private:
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
SharedState<T> sharedStateOf(T v) {
    return SharedState<T>(std::move(v));
}

// watch() for a value that any thread may write: a part keeps it, and what reads
// it is redrawn when it changes.
template <typename T>
[[nodiscard]] SharedState<T> watchAcrossThreads(T value) {
    detail::checkWatched<T>();
    return detail::tlsCurrentComposer->template keep<SharedState<T>>(
        [&] { return SharedState<T>(std::move(value)); });
}

} // namespace v1
} // namespace miune
