// Miune - what a part of the screen keeps between two times it is built.
//
//   const auto page = watch(Page::Map);           // a change redraws
//   const auto items = keepResultOf(loadItems);   // called once, only read
//   const auto chart = keepResultOf(loadChart, file);   // called again for another file
//   auto& engine = keep<Engine>(items.value());   // changes freely, never redraws
//
// Everything is kept while the part is on the screen, and destroyed when it
// leaves: the last one made goes first, so an object may use the ones above it.
// A value that another thread writes: watchAcrossThreads() in cross_thread_state.hpp.
//
// An object belongs to its call, the place in the code. So a call may be in an `if`, and
// what it keeps is destroyed after a run that does not reach it. The same call twice in one
// run, and a call outside of a section, throw a std::logic_error.

#pragma once

#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <source_location>
#include <tuple>
#include <type_traits>
#include <utility>

#include "miune/core/composer.hpp"
#include "miune/core/state.hpp"

namespace miune { inline namespace v1 {

namespace detail {

// Points at data that something else owns, which may be gone at the next redraw.
template <typename T>
inline constexpr bool borrowsData =
    std::ranges::view<T> || std::is_same_v<T, const char*> || std::is_same_v<T, char*>;

template <typename T, typename Call>
struct ObjectOf {
    T value;
};
// For the elements of Miune that take their children last, so no place of the call: Call is
// another type for each call in the code, which tells them apart.
template <typename T, typename Call, typename Arg>
T& keepForCall(const Arg& arg) {
    using Kept = ObjectOf<T, Call>;
    return keepInSection<Kept>([&] { return Kept{T(arg)}; }).value;
}

template <typename T>
constexpr void checkWatched() {
    static_assert(std::copy_constructible<T>,
                  "miune: a watched value must be copyable. Keep this object with "
                  "keep<Type>(...).");
    static_assert(!borrowsData<T>,
                  "miune: this type only points at data that something else owns. Watch a type "
                  "that holds the data, such as std::string.");
}

template <typename T, typename... Args>
T& keepObject(const std::source_location& where, Args&&... args) {
    static_assert(std::is_object_v<T> && !std::is_const_v<T>,
                  "miune: keep<Type>() keeps an object. For one that is only read, write "
                  "const auto& object = keep<Type>(...).");
    static_assert(!borrowsData<T>,
                  "miune: this type only points at data that something else owns. Store the data "
                  "itself, such as std::string or std::vector.");
    static_assert(std::is_constructible_v<T, Args...>,
                  "miune: the object cannot be made from these arguments.");
    return keepInSection<T>([&] { return T(std::forward<Args>(args)...); }, where);
}

// The first argument of a keep() call and the place of that call, which cannot follow the
// arguments. It lives only during the call, and refers to the argument.
template <typename T, typename... Rest>
class FirstArgument {
public:
    // Not explicit: the call makes it from the argument.
    template <typename A>
        requires(!std::is_same_v<std::remove_cvref_t<A>, FirstArgument>)
    FirstArgument(A&& argument, CallInSection call = std::source_location::current())
        : m_address(reinterpret_cast<const void*>(std::addressof(argument))), m_where(call.where) {
        m_keep = [](const FirstArgument& self, Rest&&... rest) -> T& {
            using Argument = std::remove_reference_t<A>;
            auto* argument = reinterpret_cast<Argument*>(const_cast<void*>(self.m_address));
            return keepObject<T>(self.m_where, std::forward<A>(*argument),
                                 std::forward<Rest>(rest)...);
        };
    }

    T& keep(Rest&&... rest) const { return m_keep(*this, std::forward<Rest>(rest)...); }

private:
    const void* m_address;
    T& (*m_keep)(const FirstArgument&, Rest&&...) = nullptr;
    std::source_location m_where;
};

} // namespace detail

// Keeps a value, and redraws what reads it when it changes.
template <typename T>
[[nodiscard]] State<T> watch(T value,
                             detail::CallInSection call = std::source_location::current()) {
    detail::checkWatched<T>();
    return detail::keepInSection<State<T>>(
        [&] { return State<T>(std::move(value)); }, call.where);
}

// Keeps an object made from args. Changing it redraws nothing. Does not compile in a function
// that returns no Element.
template <typename T>
T& keep(detail::CallInSection call = std::source_location::current()) {
    return detail::keepObject<T>(call.where);
}
template <typename T, typename... Rest>
T& keep(detail::FirstArgument<T, std::type_identity_t<Rest>...> first, Rest&&... rest) {
    return first.keep(std::forward<Rest>(rest)...);
}

// What keepResultOf() returns. Copies share the one value.
template <typename T>
class KeptResult {
public:
    explicit KeptResult(std::shared_ptr<const T> result) : m_result(std::move(result)) {}

    [[nodiscard]] const T& value() const { return *m_result; }

    // Whether both are handles of one result, whatever its value is.
    [[nodiscard]] bool isSameResult(const KeptResult& other) const {
        return m_result == other.m_result;
    }

private:
    std::shared_ptr<const T> m_result;
};

namespace detail {

// A State or a CrossThreadState.
template <typename T>
concept StateHandle = requires(const T& state) { state.isSameState(state); };

// Whether an argument is still the same one. For a state or a kept result that is the handle,
// not the value in it.
template <typename T>
bool sameArgument(const T& a, const T& b) {
    if constexpr (StateHandle<T>) {
        return a.isSameState(b);
    } else if constexpr (requires { a.isSameResult(b); }) {
        return a.isSameResult(b);
    } else {
        static_assert(std::equality_comparable<T>,
                      "miune: the function runs again when an argument changes, so each argument "
                      "needs ==. Give its type one: bool operator==(const Ship&) const = "
                      "default;");
        if constexpr (std::equality_comparable<T>) {
            return a == b;
        } else {
            return false;
        }
    }
}
// Bs may be references to As.
template <typename... As, typename... Bs>
bool sameArguments(const std::tuple<As...>& a, const std::tuple<Bs...>& b) {
    return [&]<std::size_t... I>(std::index_sequence<I...>) {
        return (sameArgument<As>(std::get<I>(a), std::get<I>(b)) && ...);
    }(std::index_sequence_for<As...>{});
}

// The parameters of a function that runs again when an argument changes. A section keeps each
// argument as the type of its parameter, so a State<int> for an int is its value now.
template <typename Function>
struct KeptParameters {
    static constexpr bool valid = false;
    using Result = void;
};
template <typename R, typename... Ps>
struct KeptParameters<std::function<R(Ps...)>> {
    static constexpr bool valid = true;
    static constexpr bool owned = (!borrowsData<std::decay_t<Ps>> && ...);
    static constexpr bool shared =
        ((std::is_lvalue_reference_v<Ps> && !std::is_const_v<std::remove_reference_t<Ps>>) || ...);
    static constexpr bool copied = (std::copy_constructible<std::decay_t<Ps>> && ...);
    static constexpr bool takesState = (StateHandle<std::decay_t<Ps>> || ...);
    using Result = R;
    using Kept = std::tuple<std::decay_t<Ps>...>;
    template <typename... Args>
    static consteval bool accepts() {
        if constexpr (sizeof...(Args) == sizeof...(Ps)) {
            return (std::is_convertible_v<Args, std::decay_t<Ps>> && ...);
        } else {
            return false;
        }
    }
};
template <typename F>
consteval auto keptParameters() {
    if constexpr (requires(F f) { std::function{std::move(f)}; }) {
        return KeptParameters<decltype(std::function{std::declval<F>()})>{};
    } else {
        return KeptParameters<void>{};
    }
}

template <typename T>
constexpr void checkResult() {
    static_assert(!borrowsData<T>,
                  "miune: the function returns a type that only points at data. Return the "
                  "data itself, such as std::string or std::vector.");
}

// What a function returned for these arguments.
template <typename T, typename Arguments>
class ResultForArguments;
template <typename T, typename... Ps>
class ResultForArguments<T, std::tuple<Ps...>> {
public:
    // Calls make the first time and when an argument is another one.
    template <typename F>
    const KeptResult<T>& update(F& make, const Ps&... now) {
        if (!m_arguments || !sameArguments(*m_arguments, std::tuple<const Ps&...>(now...))) {
            // Nothing is replaced when make throws, so the next run tries again.
            std::tuple<Ps...> arguments(now...);
            m_result.emplace(
                std::make_shared<const T>(std::apply(make, std::as_const(arguments))));
            m_arguments.emplace(std::move(arguments));
        }
        return *m_result;
    }

private:
    std::optional<std::tuple<Ps...>> m_arguments;
    std::optional<KeptResult<T>> m_result;
};

template <typename F, typename... Args>
auto keepResultFor(const std::source_location& where, F&& make, Args&&... args) {
    using Parameters = decltype(keptParameters<std::decay_t<F>>());
    static_assert(Parameters::valid,
                  "miune: pass the function itself and then its arguments: "
                  "keepResultOf(loadChart, file). A lambda needs the types of its parameters.");
    if constexpr (Parameters::valid) {
        constexpr bool accepted = Parameters::template accepts<Args...>();
        static_assert(accepted,
                      "miune: these arguments do not fit the parameters of the function. The "
                      "value of a KeptResult is value(), and of a CrossThreadState copy().");
        static_assert(Parameters::owned,
                      "miune: this type only points at data that something else owns, which may be "
                      "gone at the next redraw. Use a type that holds the data, such as "
                      "std::string.");
        static_assert(!Parameters::shared,
                      "miune: the function gets its own copy of each argument, so a change "
                      "through T& would be lost. Take it by value or as const T&.");
        static_assert(!Parameters::takesState,
                      "miune: the function would not run again when the value of this state "
                      "changes. Take the value: Chart loadChart(const std::string& file).");
        static_assert(Parameters::copied,
                      "miune: the section keeps a copy of each argument, to see when one "
                      "changes.");
        using T = std::remove_cvref_t<typename Parameters::Result>;
        static_assert(!std::is_void_v<T>, "miune: the function returns nothing to keep.");
        checkResult<T>();
        if constexpr (accepted && Parameters::owned && !Parameters::shared &&
                      !Parameters::takesState && Parameters::copied && !std::is_void_v<T>) {
            using Kept = ResultForArguments<T, typename Parameters::Kept>;
            return KeptResult<T>(keepInSection<Kept>([] { return Kept(); }, where)
                                     .update(make, std::forward<Args>(args)...));
        }
    }
}

} // namespace detail

// Calls make once, and keeps what it returned, only to read.
template <typename F>
[[nodiscard]] auto keepResultOf(F&& make,
                                detail::CallInSection call = std::source_location::current()) {
    static_assert(std::invocable<F&>,
                  "miune: pass the function itself, keepResultOf(load), and its arguments after "
                  "it, keepResultOf(load, file). With load() the work would be done again on "
                  "every redraw.");
    if constexpr (std::invocable<F&>) {
        using T = std::remove_cvref_t<std::invoke_result_t<F&>>;
        detail::checkResult<T>();
        return KeptResult<T>(detail::keepInSection<KeptResult<T>>(
            [&] { return KeptResult<T>(std::make_shared<const T>(make())); }, call.where));
    }
}

// Calls make with these arguments, and again when one of them changes. It keeps a copy of each
// argument, as the type of its parameter: a State<int> for an int is its value now.
//
// One for each number of arguments: the place of the call can't follow a pack.
template <typename F, typename A>
[[nodiscard]] auto keepResultOf(F&& make, A&& a,
                                detail::CallInSection call = std::source_location::current()) {
    return detail::keepResultFor(call.where, std::forward<F>(make), std::forward<A>(a));
}
template <typename F, typename A, typename B>
[[nodiscard]] auto keepResultOf(F&& make, A&& a, B&& b,
                                detail::CallInSection call = std::source_location::current()) {
    return detail::keepResultFor(call.where, std::forward<F>(make), std::forward<A>(a),
                                 std::forward<B>(b));
}
template <typename F, typename A, typename B, typename C>
[[nodiscard]] auto keepResultOf(F&& make, A&& a, B&& b, C&& c,
                                detail::CallInSection call = std::source_location::current()) {
    return detail::keepResultFor(call.where, std::forward<F>(make), std::forward<A>(a),
                                 std::forward<B>(b), std::forward<C>(c));
}
template <typename F, typename A, typename B, typename C, typename D>
[[nodiscard]] auto keepResultOf(F&& make, A&& a, B&& b, C&& c, D&& d,
                                detail::CallInSection call = std::source_location::current()) {
    return detail::keepResultFor(call.where, std::forward<F>(make), std::forward<A>(a),
                                 std::forward<B>(b), std::forward<C>(c), std::forward<D>(d));
}
template <typename F, typename A, typename B, typename C, typename D, typename E, typename... More>
void keepResultOf(F&&, A&&, B&&, C&&, D&&, E&&, More&&...) {
    static_assert(sizeof(F) == 0,
                  "miune: keepResultOf passes on up to four arguments. Put them in a struct.");
}

} // namespace v1
} // namespace miune
