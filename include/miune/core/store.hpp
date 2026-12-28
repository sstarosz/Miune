// Miune - what a part of the screen keeps between two times it is built.
//
//   const auto page = watch(Page::Map);           // a change redraws
//   const auto items = storeResultOf(loadItems);  // called once, only read
//   auto& engine = store<Engine>(items.value());  // changes freely, never redraws
//
// Everything is kept while the part is on the screen, and destroyed when it
// leaves: the last one made goes first, so an object may use the ones above it.
// A value that another thread writes: watchAcrossThreads() in shared_state.hpp.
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

// Made in place, so T needs neither a copy nor a move.
template <typename T, typename Call>
struct ObjectOf {
    T value;
};

template <typename T>
constexpr void checkWatched() {
    static_assert(std::copy_constructible<T>,
                  "miune: a watched value must be copyable. Keep this object with "
                  "store<Type>(...).");
    static_assert(!borrowsData<T>,
                  "miune: this type only points at data that something else owns. Watch a type "
                  "that holds the data, such as std::string.");
}

} // namespace detail

// Keeps a value, and redraws what reads it when it changes.
template <typename T>
[[nodiscard]] State<T> watch(T value,
                             detail::CallInSection call = std::source_location::current()) {
    detail::checkWatched<T>();
    return detail::keepInSection<State<T>>(
        [&] { return State<T>(std::make_shared<MutableState<T>>(std::move(value))); }, call.where);
}

// Keeps an object made from args. Changing it redraws nothing.
template <typename T, typename Call = decltype([] {}), typename... Args>
T& store(Args&&... args) {
    static_assert(std::is_object_v<T> && !std::is_const_v<T>,
                  "miune: store keeps an object. For one that is only read, write "
                  "const auto& object = store<Type>(...).");
    static_assert(!detail::borrowsData<T>,
                  "miune: this type only points at data that something else owns. Store the data "
                  "itself, such as std::string or std::vector.");
    static_assert(std::is_constructible_v<T, Args...>,
                  "miune: the object cannot be made from these arguments.");
    // Call is another type for each call in the code, which tells them apart.
    return detail::keepInSection<detail::ObjectOf<T, Call>>(
        [&] { return detail::ObjectOf<T, Call>{T(std::forward<Args>(args)...)}; }).value;
}

// What storeResultOf() returns. Copies share the one value.
template <typename T>
class StoredResult {
public:
    explicit StoredResult(std::shared_ptr<const T> result) : m_result(std::move(result)) {}

    [[nodiscard]] const T& value() const { return *m_result; }

private:
    std::shared_ptr<const T> m_result;
};

// Calls make once, and keeps what it returned, only to read.
template <typename F>
[[nodiscard]] auto storeResultOf(F&& make,
                                 detail::CallInSection call = std::source_location::current()) {
    static_assert(std::invocable<F&>,
                  "miune: pass the function itself, storeResultOf(load). With load() the work "
                  "would be done again on every redraw.");
    if constexpr (std::invocable<F&>) {
        using T = std::remove_cvref_t<std::invoke_result_t<F&>>;
        static_assert(!detail::borrowsData<T>,
                      "miune: the function returns a type that only points at data. Return the "
                      "data itself, such as std::string or std::vector.");
        return StoredResult<T>(detail::keepInSection<StoredResult<T>>(
            [&] { return StoredResult<T>(std::make_shared<const T>(make())); }, call.where));
    }
}

} // namespace v1
} // namespace miune
