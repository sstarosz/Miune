// Miune â€” reading the command line into a plain struct. Each field is an
// option, named after the field (listScenarios is --list-scenarios), with its
// initial value as the default. The standard library only.
//
//   enum class Fit { width, height, both };
//
//   struct Options {
//       bool fullscreen = false;              // a flag: --fullscreen
//       int zoom = 100;                       // --zoom N, 100 when not given
//       Fit fit = Fit::both;                  // --fit width|height|both
//       std::optional<std::string> file;      // --file TEXT, empty when not given
//   };
//
//   Options o;
//   miune::Arguments args(o, "viewer", "Shows a picture.");
//   args.describe(o.fullscreen, "start in full screen")
//       .describe(o.file, "PATH", "the picture to open");
//
//   const auto parsed = args.parse(argc, argv);
//   if (!parsed) { std::println(stderr, "{}", parsed.error()); return 2; }
//   if (*parsed == miune::Parsed::Help) { std::print("{}", args.help()); return 0; }
//
// A field is a bool (a flag), an integer, a floating-point number, a
// std::string, an enum class (its enumerators, valued 0 to 63, are the words
// it takes), or a std::optional or std::variant of those. A value follows its
// option as --name value or --name=value. --help is always there, unless the
// struct has a field called help.
//
// The struct is an aggregate: public fields, no constructors, no base classes,
// at most 32 fields. The names are read from the compiler's name of a template
// instantiated for each field, so this needs MSVC, GCC or Clang.
#pragma once

#include <array>
#include <charconv>
#include <concepts>
#include <cstddef>
#include <expected>
#include <format>
#include <functional>
#include <initializer_list>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace miune {
inline namespace v1 {

// What the program should do after a successful parse.
enum class Parsed {
    Run,  // the struct holds what was given
    Help, // --help was given: show Arguments::help() and stop
};

namespace detail::arguments {

// ---- the fields of an aggregate ---------------------------------------------

// Converts to any field type, to count the fields by initializing the struct.
struct AnyField {
    template <class F>
    constexpr operator F&() const&& noexcept;
};

template <class T, std::size_t... I>
constexpr bool initializableWith(std::index_sequence<I...>) {
    return requires { T{(void(I), AnyField{})...}; };
}

template <class T, std::size_t N = 0>
constexpr std::size_t fieldCount() {
    if constexpr (N <= 32 && initializableWith<T>(std::make_index_sequence<N + 1>{}))
        return fieldCount<T, N + 1>();
    else
        return N;
}

inline constexpr std::size_t maxFields = 32;

// Pointers to the fields of `object`, in order.
template <std::size_t N, class T>
constexpr auto fieldPointers(T& object) {
    // clang-format off
    if constexpr (N == 0) {
        return std::tuple<>{};
    } else if constexpr (N == 1) {
        auto& [f0] = object;
        return std::tuple{&f0};
    } else if constexpr (N == 2) {
        auto& [f0, f1] = object;
        return std::tuple{&f0, &f1};
    } else if constexpr (N == 3) {
        auto& [f0, f1, f2] = object;
        return std::tuple{&f0, &f1, &f2};
    } else if constexpr (N == 4) {
        auto& [f0, f1, f2, f3] = object;
        return std::tuple{&f0, &f1, &f2, &f3};
    } else if constexpr (N == 5) {
        auto& [f0, f1, f2, f3, f4] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4};
    } else if constexpr (N == 6) {
        auto& [f0, f1, f2, f3, f4, f5] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5};
    } else if constexpr (N == 7) {
        auto& [f0, f1, f2, f3, f4, f5, f6] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6};
    } else if constexpr (N == 8) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7};
    } else if constexpr (N == 9) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8};
    } else if constexpr (N == 10) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9};
    } else if constexpr (N == 11) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10};
    } else if constexpr (N == 12) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11};
    } else if constexpr (N == 13) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12};
    } else if constexpr (N == 14) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13};
    } else if constexpr (N == 15) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14};
    } else if constexpr (N == 16) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15};
    } else if constexpr (N == 17) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16};
    } else if constexpr (N == 18) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17};
    } else if constexpr (N == 19) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18};
    } else if constexpr (N == 20) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19};
    } else if constexpr (N == 21) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19, &f20};
    } else if constexpr (N == 22) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19, &f20, &f21};
    } else if constexpr (N == 23) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19, &f20, &f21, &f22};
    } else if constexpr (N == 24) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19, &f20, &f21, &f22, &f23};
    } else if constexpr (N == 25) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23, f24] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19, &f20, &f21, &f22, &f23, &f24};
    } else if constexpr (N == 26) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23, f24, f25] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19, &f20, &f21, &f22, &f23, &f24, &f25};
    } else if constexpr (N == 27) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23, f24, f25, f26] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19, &f20, &f21, &f22, &f23, &f24, &f25, &f26};
    } else if constexpr (N == 28) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23, f24, f25, f26, f27] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19, &f20, &f21, &f22, &f23, &f24, &f25, &f26, &f27};
    } else if constexpr (N == 29) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23, f24, f25, f26, f27, f28] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19, &f20, &f21, &f22, &f23, &f24, &f25, &f26, &f27, &f28};
    } else if constexpr (N == 30) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23, f24, f25, f26, f27, f28, f29] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19, &f20, &f21, &f22, &f23, &f24, &f25, &f26, &f27, &f28, &f29};
    } else if constexpr (N == 31) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23, f24, f25, f26, f27, f28, f29, f30] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19, &f20, &f21, &f22, &f23, &f24, &f25, &f26, &f27, &f28, &f29, &f30};
    } else if constexpr (N == 32) {
        auto& [f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23, f24, f25, f26, f27, f28, f29, f30, f31] = object;
        return std::tuple{&f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f8, &f9, &f10, &f11, &f12, &f13, &f14, &f15, &f16, &f17, &f18, &f19, &f20, &f21, &f22, &f23, &f24, &f25, &f26, &f27, &f28, &f29, &f30, &f31};
    }
    // clang-format on
}

// ---- names, from the signature of a template instantiated for them ----------

// An object of T that is never constructed: only the addresses of its fields
// are used, at compile time. A union, so it works for any T, also one in an
// anonymous namespace or in a function.
template <class T>
union Unconstructed {
    char none;
    T object;
    constexpr Unconstructed() : none() {}
    constexpr ~Unconstructed() {}
};

template <class T>
inline constexpr Unconstructed<T> unconstructed{};

template <class F>
struct FieldAddress {
    const F* pointer;
};

// A const char*, not a std::string_view: GCC would add the alias of the return
// type to the signature ("; std::string_view = ...").
template <auto V>
consteval const char* signature() {
#if defined(_MSC_VER) && !defined(__clang__)
    return __FUNCSIG__;
#else
    return __PRETTY_FUNCTION__;
#endif
}

// The template argument at the end of a signature():
//   MSVC         const char *__cdecl miune::...::signature<ARGUMENT>(void)
//   GCC, Clang   ... signature() [with auto V = ARGUMENT]   or   [V = ARGUMENT]
consteval std::string_view templateArgument(std::string_view s) {
#if defined(_MSC_VER) && !defined(__clang__)
    constexpr std::string_view end = ">(void)";
#else
    constexpr std::string_view end = "]";
#endif
    if (s.ends_with(end)) s.remove_suffix(end.size());
    return s;
}

constexpr bool isIdentifierChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// The identifier at the end of `s`, and the character before it (or '\0').
consteval std::pair<std::string_view, char> trailingIdentifier(std::string_view s) {
    std::size_t begin = s.size();
    while (begin > 0 && isIdentifierChar(s[begin - 1])) --begin;
    return {s.substr(begin), begin > 0 ? s[begin - 1] : '\0'};
}

// "headless" from MSVC's `{const bool*:&...unconstructed<struct Options>.object->headless}`,
// GCC's `{(& ...unconstructed<Options>.object.Options::headless)}` or Clang's
// `{&unconstructed.object.headless}`.
consteval std::string_view fieldNameIn(std::string_view s) {
    s = templateArgument(s);
    while (!s.empty() && (s.back() == '}' || s.back() == ')' || s.back() == ' '))
        s.remove_suffix(1);
    return trailingIdentifier(s).first;
}

// "fastest" from `Pace::fastest` or `fastest`; "" from `(enum Pace)0x5` or
// `(Pace)5`, a value without a name.
consteval std::string_view enumeratorNameIn(std::string_view s) {
    const auto [name, before] = trailingIdentifier(templateArgument(s));
    if (name.empty() || before == ')' || before == '-' || (name[0] >= '0' && name[0] <= '9'))
        return {};
    return name;
}

template <class T, std::size_t I>
consteval std::string_view fieldNameView() {
    constexpr auto pointer = std::get<I>(fieldPointers<fieldCount<T>()>(unconstructed<T>.object));
    using F = std::remove_cvref_t<decltype(*pointer)>;
    return fieldNameIn(signature<FieldAddress<F>{pointer}>());
}

// Kept in an array of its own, so a name does not hold on to the signature.
template <std::string_view const& view>
inline constexpr auto stored = [] {
    std::array<char, view.size()> chars{};
    for (std::size_t i = 0; i < view.size(); ++i) chars[i] = view[i];
    return chars;
}();

template <class T, std::size_t I>
inline constexpr std::string_view fieldNameStorage = fieldNameView<T, I>();

template <class T, std::size_t I>
constexpr std::string_view fieldName() {
    constexpr auto& chars = stored<fieldNameStorage<T, I>>;
    return {chars.data(), chars.size()};
}

template <class E, std::size_t V>
inline constexpr std::string_view enumeratorStorage =
    enumeratorNameIn(signature<static_cast<E>(V)>());

template <class E, std::size_t V>
constexpr std::string_view enumeratorName() {
    constexpr auto& chars = stored<enumeratorStorage<E, V>>;
    return {chars.data(), chars.size()};
}

// The enumerators of the enum class E with the values 0 to 63, as (name, value).
template <class E>
std::vector<std::pair<std::string_view, E>> enumerators() {
    return []<std::size_t... V>(std::index_sequence<V...>) {
        std::vector<std::pair<std::string_view, E>> found;
        ((enumeratorName<E, V>().empty()
              ? void()
              : void(found.emplace_back(enumeratorName<E, V>(), static_cast<E>(V)))),
         ...);
        return found;
    }(std::make_index_sequence<64>{});
}

// "listScenarios" -> "list-scenarios", "speed_limit" -> "speed-limit".
inline std::string optionName(std::string_view field) {
    std::string name;
    for (std::size_t i = 0; i < field.size(); ++i) {
        const char c = field[i];
        if (c == '_') {
            if (!name.empty()) name += '-';
        } else if (c >= 'A' && c <= 'Z') {
            if (i > 0 && field[i - 1] != '_' && !(field[i - 1] >= 'A' && field[i - 1] <= 'Z'))
                name += '-';
            name += static_cast<char>(c - 'A' + 'a');
        } else {
            name += c;
        }
    }
    return name;
}

// ---- the field types --------------------------------------------------------

template <class T>
inline constexpr bool isOptional = false;
template <class T>
inline constexpr bool isOptional<std::optional<T>> = true;

template <class T>
inline constexpr bool isVariant = false;
template <class... T>
inline constexpr bool isVariant<std::variant<T...>> = true;

template <class T>
concept Single = std::same_as<T, std::string> || (std::integral<T> && !std::same_as<T, bool>) ||
                 std::floating_point<T> || std::is_scoped_enum_v<T>;

template <class T>
inline constexpr bool isValue = Single<T>;
template <Single... T>
inline constexpr bool isValue<std::variant<T...>> = true;
template <class T>
    requires isValue<T>
inline constexpr bool isValue<std::optional<T>> = true;

template <class T>
concept Value = isValue<T>;

template <class T>
concept Field = std::same_as<T, bool> || Value<T>;

// What a value takes, for an error: {"a number", "\"fastest\""}.
template <Value T>
std::vector<std::string> takes() {
    if constexpr (isOptional<T>) {
        return takes<typename T::value_type>();
    } else if constexpr (isVariant<T>) {
        std::vector<std::string> all;
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            (
                [&] {
                    const auto more = takes<std::variant_alternative_t<I, T>>();
                    all.insert(all.end(), more.begin(), more.end());
                }(),
                ...);
        }(std::make_index_sequence<std::variant_size_v<T>>{});
        return all;
    } else if constexpr (std::is_enum_v<T>) {
        std::vector<std::string> all;
        for (const auto& [name, value] : enumerators<T>())
            all.push_back(std::format("\"{}\"", name));
        return all;
    } else if constexpr (std::same_as<T, std::string>) {
        return {"text"};
    } else if constexpr (std::floating_point<T>) {
        return {"a number"};
    } else if constexpr (std::unsigned_integral<T>) {
        return {"a whole number of 0 or more"};
    } else {
        return {"a whole number"};
    }
}

// The value in the help: "N", "NUMBER|fastest".
template <Value T>
std::string placeholder() {
    if constexpr (isOptional<T>) {
        return placeholder<typename T::value_type>();
    } else if constexpr (isVariant<T>) {
        std::string all;
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            ((all += (I == 0 ? "" : "|") + placeholder<std::variant_alternative_t<I, T>>()), ...);
        }(std::make_index_sequence<std::variant_size_v<T>>{});
        return all;
    } else if constexpr (std::is_enum_v<T>) {
        std::string all;
        for (const auto& [name, value] : enumerators<T>()) {
            if (!all.empty()) all += '|';
            all += name;
        }
        return all;
    } else if constexpr (std::same_as<T, std::string>) {
        return "TEXT";
    } else if constexpr (std::floating_point<T>) {
        return "NUMBER";
    } else {
        return "N";
    }
}

// A value as the help shows it as a default; "" shows none.
template <Value T>
std::string shown(const T& value) {
    if constexpr (isOptional<T>) {
        return value ? shown(*value) : std::string();
    } else if constexpr (isVariant<T>) {
        return std::visit([](const auto& v) { return shown(v); }, value);
    } else if constexpr (std::is_enum_v<T>) {
        for (const auto& [name, v] : enumerators<T>())
            if (v == value) return std::string(name);
        return {};
    } else if constexpr (std::same_as<T, std::string>) {
        return value;
    } else {
        return std::format("{}", value);
    }
}

// Reads `text` into `out`; false if it does not fit.
template <Value T>
bool read(std::string_view text, T& out) {
    if constexpr (isOptional<T>) {
        typename T::value_type value{};
        if (!read(text, value)) return false;
        out = std::move(value);
        return true;
    } else if constexpr (isVariant<T>) {
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            const auto alternative = [&]<std::size_t A>() {
                std::variant_alternative_t<A, T> value{};
                if (!read(text, value)) return false;
                out.template emplace<A>(std::move(value));
                return true;
            };
            return (alternative.template operator()<I>() || ...);
        }(std::make_index_sequence<std::variant_size_v<T>>{});
    } else if constexpr (std::is_enum_v<T>) {
        for (const auto& [name, value] : enumerators<T>()) {
            if (name == text) {
                out = value;
                return true;
            }
        }
        return false;
    } else if constexpr (std::same_as<T, std::string>) {
        out = std::string(text);
        return true;
    } else {
        T value{};
        const char* end = text.data() + text.size();
        const auto [stop, error] = std::from_chars(text.data(), end, value);
        if (text.empty() || error != std::errc{} || stop != end) return false;
        out = value;
        return true;
    }
}

// "a", "a or b", "a, b or c".
inline std::string oneOf(const std::vector<std::string>& items) {
    std::string text;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) text += i + 1 == items.size() ? " or " : ", ";
        text += items[i];
    }
    return text;
}

} // namespace detail::arguments

// Reads the command line into `options`, a plain struct whose fields are the
// options. `options` must outlive the Arguments.
template <class T>
class Arguments {
    static_assert(std::is_aggregate_v<T> && !std::is_array_v<T>,
                  "miune::Arguments needs a struct with public fields and no constructors");
    static_assert(detail::arguments::fieldCount<T>() <= detail::arguments::maxFields,
                  "miune::Arguments reads at most 32 fields");

public:
    Arguments(T& options, std::string program, std::string summary = {})
        : m_program(std::move(program)), m_summary(std::move(summary)) {
        namespace d = detail::arguments;
        constexpr std::size_t count = d::fieldCount<T>();
        const auto pointers = d::fieldPointers<count>(options);
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            (add(d::optionName(d::fieldName<T, I>()), std::get<I>(pointers)), ...);
        }(std::make_index_sequence<count>{});
        if (!find("help"))
            m_options.push_back({"help", {}, "print this help and stop", {}, {}, nullptr, true});
    }

    // The help text of a field's option.
    template <class F>
    Arguments& describe(const F& field, std::string help) {
        at(&field).help = std::move(help);
        return *this;
    }

    // The help text of a field's option, and what stands for its value there,
    // such as "SECONDS".
    template <class F>
    Arguments& describe(const F& field, std::string placeholder, std::string help) {
        Option& o = at(&field);
        o.placeholder = std::move(placeholder);
        o.help = std::move(help);
        return *this;
    }

    // The words after the program name. Writes the fields of the options given,
    // in order; after an error some may be written already. With --help
    // anywhere it writes nothing and returns Parsed::Help.
    std::expected<Parsed, std::string> parse(std::span<const std::string_view> words) const {
        if (const Option* help = find("help"); help && help->builtinHelp) {
            for (std::string_view word : words)
                if (word == "--help") return Parsed::Help;
        }
        const auto fail = [&](const std::string& message) {
            return std::unexpected(message + ". Run " + m_program + " --help to see the options.");
        };
        for (std::size_t i = 0; i < words.size(); ++i) {
            const std::string_view word = words[i];
            if (!word.starts_with("--")) return fail(std::format("Unexpected \"{}\"", word));
            const std::string_view option = word.substr(2);
            const std::size_t eq = option.find('=');
            const std::string_view name = option.substr(0, eq);
            const Option* o = find(name);
            if (!o) return fail(std::format("Unknown option --{}", name));
            if (!o->read) {
                if (eq != std::string_view::npos)
                    return fail(std::format("--{} takes no value", name));
                if (o->flag) *o->flag = true;
                continue;
            }
            std::string_view text;
            if (eq != std::string_view::npos) {
                text = option.substr(eq + 1);
            } else if (i + 1 < words.size() && !words[i + 1].starts_with("--")) {
                text = words[++i];
            } else {
                return fail(std::format("--{} needs a value ({})", name, o->placeholder));
            }
            if (auto read = o->read(text); !read)
                return fail(std::format("--{} takes {}, got \"{}\"", name, read.error(), text));
        }
        return Parsed::Run;
    }

    std::expected<Parsed, std::string> parse(std::initializer_list<std::string_view> words) const {
        return parse(std::span<const std::string_view>(words.begin(), words.size()));
    }

    // From main: argv[0] is the program, so it is skipped.
    std::expected<Parsed, std::string> parse(int argc, const char* const* argv) const {
        std::vector<std::string_view> words;
        for (int i = 1; i < argc; ++i) words.emplace_back(argv[i]);
        return parse(std::span<const std::string_view>(words));
    }

    // Usage, the summary, then one aligned line per option, with the defaults.
    std::string help() const {
        std::vector<std::pair<std::string, std::string>> lines;
        std::size_t width = 0;
        for (const Option& o : m_options) {
            std::string left = "--" + o.name;
            if (o.read) left += " " + o.placeholder;
            std::string right = o.help;
            if (!o.defaultText.empty())
                right += (right.empty() ? "(default " : " (default ") + o.defaultText + ")";
            width = std::max(width, left.size());
            lines.emplace_back(std::move(left), std::move(right));
        }

        std::string text = "Usage: " + m_program + " [options]\n\n";
        if (!m_summary.empty()) text += m_summary + "\n\n";
        text += "Options:\n";
        for (const auto& [left, right] : lines) {
            std::string line = "  " + left;
            if (!right.empty()) line += std::string(width - left.size() + 2, ' ') + right;
            text += line + "\n";
        }
        return text;
    }

private:
    struct Option {
        std::string name;
        std::string placeholder;
        std::string help;
        std::string defaultText;
        // Reads a value; on failure returns what the option takes. Empty for a flag.
        std::function<std::expected<void, std::string>(std::string_view)> read;
        bool* flag = nullptr;
        bool builtinHelp = false;
        const void* field = nullptr;
    };

    template <class F>
    void add(std::string name, F* field) {
        namespace d = detail::arguments;
        static_assert(d::Field<F>,
                      "miune::Arguments: a field must be a bool, an integer, a "
                      "floating-point number, a std::string, an enum class, or a "
                      "std::optional or std::variant of those");
        Option o;
        o.name = std::move(name);
        o.field = field;
        if constexpr (std::same_as<F, bool>) {
            o.flag = field;
        } else {
            o.placeholder = d::placeholder<F>();
            o.defaultText = d::shown(*field);
            o.read = [field](std::string_view text) -> std::expected<void, std::string> {
                if (d::read(text, *field)) return {};
                return std::unexpected(d::oneOf(d::takes<F>()));
            };
        }
        m_options.push_back(std::move(o));
    }

    const Option* find(std::string_view name) const {
        for (const Option& o : m_options)
            if (o.name == name) return &o;
        return nullptr;
    }

    Option& at(const void* field) {
        for (Option& o : m_options)
            if (o.field == field) return o;
        throw std::invalid_argument("miune::Arguments::describe: not a field of the options");
    }

    std::string m_program;
    std::string m_summary;
    std::vector<Option> m_options;
};

} // namespace v1
} // namespace miune
