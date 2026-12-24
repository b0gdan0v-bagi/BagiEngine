#pragma once

#include <BECore/Memory/EngineAllocator.h>
#include <EASTL/fixed_string.h>
#include <EASTL/functional.h>
#include <EASTL/iterator.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <fmt/format.h>
#include <string>
#include <string_view>
#include <type_traits>

// The string types of the engine (Types/CLAUDE.md).
namespace BECore {

    /// The owning string. Its allocator is EngineAllocator (Memory/CLAUDE.md), so it is not `eastl::string`: the type only converts by copy.
    using String = eastl::basic_string<char, EngineAllocator>;

    /// The EASTL allocator of the arenas (Memory/ArenaAllocator.h); only declared here, so these headers stay light.
    class ArenaAllocator;

    /// A string whose memory comes from an arena (Memory/CLAUDE.md, "ArenaAllocator"); include <BECore/Memory/ArenaAllocator.h> to use it.
    using ArenaString = eastl::basic_string<char, ArenaAllocator>;

    /// The non-owning view of characters.
    using StringView = eastl::string_view;

    /// A copy of @p text in the calling thread's ScratchArena; include <BECore/Memory/ArenaAllocator.h>, as for ArenaString. A template only so
    /// that the copy is made where the allocator is complete.
    template <typename TString = ArenaString>
    [[nodiscard]] TString ToArenaString(StringView text) {
        return TString(text.data(), text.size());
    }

    /// A string with N characters inside the object; with Overflow it moves to the heap when longer, without it the length is capped at N.
    template <size_t N, bool Overflow = true>
    using FixedString = eastl::fixed_string<char, N, Overflow, EngineAllocator>;

    /// Hash of a string key that takes a String, a StringView or a const char* without making a String (`map.find("name")`). The value is
    /// the one eastl::hash<eastl::string> gives for a string without a NUL character, so the iteration order of a map does not depend on
    /// which of the two hashes it.
    struct StringHash {
        using is_transparent = void;

        size_t operator()(StringView text) const noexcept {
            return eastl::hash<StringView>{}(text);
        }

        size_t operator()(const char* text) const noexcept {
            return (*this)(StringView{text});
        }
    };

    /// Equality of a string key and a String, StringView or const char* (see StringHash).
    struct StringEqual {
        using is_transparent = void;

        constexpr bool operator()(StringView lhs, StringView rhs) const noexcept {
            return lhs == rhs;
        }
    };

    /// Order of a string key and a String, StringView or const char* (the transparent comparison of an ordered map of Strings).
    struct StringLess {
        using is_transparent = void;

        constexpr bool operator()(StringView lhs, StringView rhs) const noexcept {
            return lhs < rhs;
        }
    };

    /// The number as text, as std::to_string writes it (an integer: its digits; a floating-point value: `%f`). Characters and bool
    /// are not numbers here: they have no overload, so a call with one does not compile.
    template <typename T>
    requires(std::is_arithmetic_v<T> && !std::is_same_v<T, bool> && !std::is_same_v<T, char> && !std::is_same_v<T, wchar_t> && !std::is_same_v<T, char8_t> && !std::is_same_v<T, char16_t> &&
             !std::is_same_v<T, char32_t>) [[nodiscard]] String ToString(T value) {
        if constexpr (std::is_integral_v<T>) {
            char digits[24];
            const auto result = std::to_chars(digits, digits + sizeof(digits), value);
            return String{digits, static_cast<size_t>(result.ptr - digits)};
        } else {
            // The sign of a NaN carries no meaning and printf and fmt disagree on it (-nan); it is "nan" here on every platform
            if (std::isnan(value)) {
                return String{"nan"};
            }
            // {:f} writes the text std::to_string does (it widens a float to double), straight into the string's own buffer
            String text;
            using Widened = std::conditional_t<std::is_same_v<T, long double>, long double, double>;
            fmt::format_to(eastl::back_inserter(text), "{:f}", Widened{value});
            return text;
        }
    }

    // The boundary with std:: and third-party APIs: the views copy nothing; the pair that makes a string copies and is named so.

    /// The same characters as a std::string_view (for std::from_chars, SDL wrappers, ...).
    [[nodiscard]] constexpr std::string_view ToStd(StringView view) noexcept {
        return std::string_view{view.data(), view.size()};
    }

    /// The same characters as a StringView.
    [[nodiscard]] constexpr StringView FromStd(std::string_view view) noexcept {
        return StringView{view.data(), view.size()};
    }

    /// A copy as a std::string.
    [[nodiscard]] inline std::string ToStdString(StringView view) {
        return std::string{view.data(), view.size()};
    }

    /// A copy as a String.
    [[nodiscard]] inline String FromStdString(std::string_view view) {
        return String{view.data(), view.size()};
    }

}  // namespace BECore
