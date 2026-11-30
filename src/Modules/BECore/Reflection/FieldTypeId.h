#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/StringUtils.h>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

namespace BECore {

    namespace Detail {

        /// The name of `T` as the compiler spells it, cut out of the signature text of this function (`BECore::Vec2`)
        template <typename T>
        consteval auto CompilerTypeNameText() {
#if defined(__clang__)
            // auto BECore::Detail::CompilerTypeNameText() [T = BECore::Vec2]
            constexpr std::string_view sv{__PRETTY_FUNCTION__};  //-NoStd: eastl::string_view::find_last_of is not constexpr
            constexpr size_t last = sv.find_last_of(']');
            constexpr size_t first = sv.find("T = ") + 4;
#elif defined(_MSC_VER)
            // auto __cdecl BECore::Detail::CompilerTypeNameText<struct BECore::Vec2>(void)
            constexpr std::string_view sv{__FUNCSIG__};  //-NoStd: as above  // NOLINT(clang-diagnostic-language-extension-token)
            constexpr size_t last = sv.find_last_of('>');
            constexpr size_t first = sv.find("NameText<") + 9;
#else
            // consteval auto BECore::Detail::CompilerTypeNameText() [with T = BECore::Vec2]
            constexpr std::string_view sv{__PRETTY_FUNCTION__};  //-NoStd: as above
            constexpr size_t last = sv.find_last_of(']');
            constexpr size_t first = sv.find("T = ") + 4;
#endif
            Array<char, last - first + 1> buf{};  // +1 '\0' terminated
            for (size_t i = 0; i < last - first; ++i) {
                buf[i] = sv[first + i];
            }
            return buf;
        }

        template <typename T>
        inline constexpr auto kCompilerTypeName{CompilerTypeNameText<T>()};

        /// The name of `T`, in static storage
        template <typename T>
        constexpr StringView CompilerTypeName() {
            return StringView{kCompilerTypeName<T>.data(), kCompilerTypeName<T>.size() - 1};
        }

    }  // namespace Detail

    /**
     * @brief Which C++ type a value is, for code that learns it only at run time (`IPropertyVisitor::VisitCustom`); `const` and `volatile` do not count
     *
     * A hash of the compiler's spelling of the type, made at compile time. It holds within one program and is never saved or sent: another compiler spells a type differently. Types the compiler
     * spells alike share an id, such as two of one name in the anonymous namespaces of two source files.
     */
    struct FieldTypeId {
        uint64_t hash = 0;

        template <typename T>
        static consteval FieldTypeId Of() {
            return FieldTypeId{StringUtils::GetHash(Detail::CompilerTypeName<std::remove_cv_t<T>>())};
        }

        constexpr bool operator==(const FieldTypeId&) const = default;
    };

}  // namespace BECore
