// Miune — observable state (mutableStateOf) with dependency tracking.
#pragma once

#include <any>
#include <atomic>
#include <concepts>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace miune { inline namespace v1 {

class Composer;

namespace detail {
// Set while a composition/recomposition pass is running.
inline thread_local Composer* tlsCurrentComposer = nullptr;
} // namespace detail

// Base class of all observable state. Tracks which composer groups read it,
// so writes can schedule exactly those groups for recomposition.
//
// The subscription is recorded on both sides (readers_ here, Group::deps in
// the Composer), and whichever side dies first removes itself from the other.
// A State may therefore outlive its Composer, and the other way around.
class StateBase {
public:
    StateBase() = default;
    virtual ~StateBase();

    // Subscriptions belong to one object; copies share storage through
    // State<T> instead.
    StateBase(const StateBase&) = delete;
    StateBase& operator=(const StateBase&) = delete;

    // Called by MutableState::get() during a composition pass.
    void recordRead(int groupId) const;

    // Called when a group recomposes and no longer reads this state.
    void forgetReader(Composer* composer, int groupId) const;

    // Throws when a section on another thread shows this state.
    void checkWriter() const;

    // Mark every reading group dirty and request a recomposition pass.
    void notifyChanged() const;

    bool hasReaders() const { return !readers_.empty(); }

private:
    // composer -> set of group ids currently reading this state.
    mutable std::unordered_map<Composer*, std::unordered_set<int>> readers_;
    // The thread of the sections that read this, or none. Atomic, as the thread
    // that must not write here asks for it.
    mutable std::atomic<std::thread::id> readBy_{};

    friend class Composer;
};

template <typename T>
class MutableState : public StateBase {
public:
    explicit MutableState(T v) : value_(std::move(v)) {}

    // Read the current value. Inside a composition pass this also records a
    // dependency from the currently executing group to this state.
    const T& get() const {
        if (detail::tlsCurrentComposer) {
            recordRead(currentGroupId());
        }
        return value_;
    }

    // Write a new value and invalidate every group that read this state.
    void set(T v) {
        checkWriter();
        value_ = std::move(v);
        notifyChanged();
    }

    // Changes the value in place and invalidates every group that read it.
    template <typename F>
    void update(F&& change) {
        checkWriter();
        std::forward<F>(change)(value_);
        notifyChanged();
    }

    const T& operator*() const { return get(); }

private:
    int currentGroupId() const;
    T value_;
};

// ---------------------------------------------------------------------------
// State<T> — the ergonomic handle to observable state returned by
// mutableStateOf() / watch(). Cheap to copy (copies share the same
// underlying storage), so it is safe to capture in composables and callbacks
// by value. Reads are implicit, writes are assignment:
//
//   static State<int> count = mutableStateOf(0);
//   Text(std::format("{}", count));   // read
//   const Track& now = track;         // read, no copy; good until the next write
//   count = count + 1;                // write
//   count += 1;                       // write
//
// Only for the UI thread. Other threads write a SharedState, or use App::post.
//
// Like a pointer, a const State can still be written: what is const is the
// handle, not the value. A lambda that captured it needs no `mutable`:
//
//   Button("+1", Modifier{}.clickable([count] { count = count + 1; }))
// ---------------------------------------------------------------------------
template <typename T>
class State {
public:
    // A fresh, valid state initialized to a default value.
    State() : inner_(std::make_shared<MutableState<T>>(T{})) {}

    explicit State(std::shared_ptr<MutableState<T>> inner)
        : inner_(std::move(inner)) {}

    State(const State&) = default;
    State& operator=(const State&) = default;

    // ---- with words ----
    // Looks at the value, without a copy. The reference is good until the next
    // write:   Text(std::to_string(count.value()))
    [[nodiscard]] const T& value() const { return inner_->get(); }
    // A copy of the value, to keep or to change apart from the state.
    [[nodiscard]] T copy() const { return inner_->get(); }
    // Changes the value in place:   choice.update([](Choice& c) { c.speed = 5; });
    template <typename F>
        requires std::invocable<F, T&>
    void update(F&& change) const {
        inner_->update(std::forward<F>(change));
    }

    // ---- read ----
    // Looks at the value, as value() does. A state that is a temporary may take
    // its value with it, so it gives a copy.
    operator const T&() const& { return inner_->get(); }
    operator T() const&& { return inner_->get(); }
    T get() const { return inner_->get(); }
    T operator*() const { return inner_->get(); }

    // ---- write ----
    State& operator=(const T& v) {
        inner_->set(v);
        return *this;
    }
    State& operator=(T&& v) {
        inner_->set(std::move(v));
        return *this;
    }
    const State& operator=(const T& v) const {
        inner_->set(v);
        return *this;
    }
    const State& operator=(T&& v) const {
        inner_->set(std::move(v));
        return *this;
    }
    // Changes in place, for a value that has the same operator.
    template <typename V>
        requires requires(T& value, const V& by) { value += by; }
    const State& operator+=(const V& by) const {
        inner_->update([&by](T& value) { value += by; });
        return *this;
    }
    template <typename V>
        requires requires(T& value, const V& by) { value -= by; }
    const State& operator-=(const V& by) const {
        inner_->update([&by](T& value) { value -= by; });
        return *this;
    }
    const State& operator++() const
        requires requires(T& value) { ++value; }
    {
        inner_->update([](T& value) { ++value; });
        return *this;
    }
    const State& operator--() const
        requires requires(T& value) { --value; }
    {
        inner_->update([](T& value) { --value; });
        return *this;
    }
    void set(const T& v) const { inner_->set(v); }
    void set(T&& v) const { inner_->set(std::move(v)); }

    // Classic access to the underlying MutableState (get()/set()).
    MutableState<T>* operator->() const { return inner_.get(); }

private:
    std::shared_ptr<MutableState<T>> inner_;
};

// Creates an observable state holder, e.g.:
//   auto count = mutableStateOf(0);
//   count += 1;                        // write
//   Text(std::format("{}", count));    // read
template <typename T>
State<T> mutableStateOf(T v) {
    return State<T>(std::make_shared<MutableState<T>>(std::move(v)));
}

// ---------------------------------------------------------------------------
// Named state store — Compose ViewModel / CompositionLocal analog.
//
// state() returns the same State everywhere it is called, so shared state can
// be reached from any composable or app-loop callback without threading it
// through parameters. Prefer a typed key so the type and name are written
// once:
//
//   static constexpr auto kPasses = key<long long>("telemetry.passes");
//
//   static Element TelemetryRow() {
//       auto passes = state(kPasses);                    // read side
//       ...
//   }
//   // elsewhere, e.g. from the host loop:
//   state(kPasses) = 42;                                 // write side
//
// (The plain form `state<T>("name", initial)` works too for one-offs.)
//
// The initial value is only used the first time a key is accessed; later
// calls return the existing state (a copy that shares the same storage). A
// key must always map to the same type. Reads/writes behave exactly like any
// other State: reads inside a composable record a dependency, writes mark the
// reading groups dirty. The store lives for the lifetime of the app
// (single-threaded UI loop — no locking needed).
// ---------------------------------------------------------------------------
namespace detail {
inline std::unordered_map<std::string, std::any>& namedStates() {
    static std::unordered_map<std::string, std::any> reg;
    return reg;
}

// Shared core of the store: get the named state or create it from initial.
template <typename T>
State<T> getOrCreateNamedState(std::string_view name, T initial) {
    std::string k(name);
    auto& reg = namedStates();
    auto it = reg.find(k);
    if (it != reg.end()) {
        return std::any_cast<State<T>>(it->second);
    }
    State<T> s(std::make_shared<MutableState<T>>(std::move(initial)));
    reg.emplace(std::move(k), s);
    return s;
}
} // namespace detail

// A typed key for the named state store. constexpr: a compile-time descriptor
// (name + type), never mutable state itself.
template <typename T>
struct StateKey {
    std::string_view name;
};

// Define a named state key once, then access it anywhere via state(key).
template <typename T>
constexpr StateKey<T> key(std::string_view name) {
    return StateKey<T>{name};
}

// Access a named state through its typed key.
template <typename T>
State<T> state(const StateKey<T>& k) {
    return detail::getOrCreateNamedState<T>(k.name, T{});
}
template <typename T>
State<T> state(const StateKey<T>& k, T initial) {
    return detail::getOrCreateNamedState<T>(k.name, std::move(initial));
}

// Get or create a named state by string name. The initial value is only used
// the first time the name is accessed.
template <typename T>
State<T> state(std::string_view key, T initial = T{}) {
    return detail::getOrCreateNamedState<T>(key, std::move(initial));
}

} // namespace v1
} // namespace miune

// A State formats as its value: std::format("{:.1f} kn", speed).
template <typename T>
struct std::formatter<miune::State<T>> : std::formatter<T> {
    template <typename Context>
    auto format(const miune::State<T>& state, Context& context) const {
        return std::formatter<T>::format(state.value(), context);
    }
};
