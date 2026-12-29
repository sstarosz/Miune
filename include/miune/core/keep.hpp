// Miune - what a part of the screen keeps between two times it is built.
//
//   const auto page = watch(Page::Map);           // a change redraws
//   const auto items = keepResultOf(loadItems);   // called once, only read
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
#include <memory>
#include <ranges>
#include <source_location>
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

private:
    std::shared_ptr<const T> m_result;
};

// Calls make once, and keeps what it returned, only to read.
template <typename F>
[[nodiscard]] auto keepResultOf(F&& make,
                                detail::CallInSection call = std::source_location::current()) {
    static_assert(std::invocable<F&>,
                  "miune: pass the function itself, keepResultOf(load). With load() the work "
                  "would be done again on every redraw.");
    if constexpr (std::invocable<F&>) {
        using T = std::remove_cvref_t<std::invoke_result_t<F&>>;
        static_assert(!detail::borrowsData<T>,
                      "miune: the function returns a type that only points at data. Return the "
                      "data itself, such as std::string or std::vector.");
        return KeptResult<T>(detail::keepInSection<KeptResult<T>>(
            [&] { return KeptResult<T>(std::make_shared<const T>(make())); }, call.where));
    }
}

} // namespace v1
} // namespace miune
