#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Types/Types.h>
#include <EASTL/map.h>
#include <EASTL/unordered_map.h>
#include <cstddef>

namespace eastl {

    template <BECore::Details::StringLiteral Str>
    struct hash<BECore::StaticPoolString<Str>> {
        constexpr size_t operator()(const BECore::StaticPoolString<Str>& sps) const noexcept {
            return static_cast<size_t>(sps.HashValue());
        }
    };

    template <>
    struct hash<BECore::PoolString> {
        size_t operator()(const BECore::PoolString& ps) const noexcept {
            return static_cast<size_t>(ps.HashValue());
        }
    };

}  // namespace eastl

namespace BECore {

    struct PoolStringHasher {
        size_t operator()(const PoolString& s) const {
            return eastl::hash<StringView>{}(s.ToStringView());
        }
        size_t operator()(const StringView& s) const {
            return eastl::hash<StringView>{}(s);
        }
    };

    struct PoolStringEquality {
        bool operator()(const PoolString& a, const PoolString& b) const {
            return a.ToStringView() == b.ToStringView();
        }
        bool operator()(const PoolString& a, const StringView& b) const {
            return a.ToStringView() == b;
        }
        bool operator()(const StringView& a, const PoolString& b) const {
            return a == b.ToStringView();
        }
    };

    template <typename T>
    class UnorderedPoolMap : public HashMap<PoolString, T, PoolStringHasher, PoolStringEquality> {
    public:
        using Base = HashMap<PoolString, T, PoolStringHasher, PoolStringEquality>;
        using Base::Base;

        // Heterogeneous lookup: the caller does not name the hasher and the equality
        template <typename K>
        auto Find(const K& key) const {
            if constexpr (eastl::is_same_v<K, PoolString>) {
                return this->find(key);
            } else {
                return this->find_as(key, PoolStringHasher(), PoolStringEquality());
            }
        }
    };

    template <typename T>
    class [[deprecated("use UnorderedPoolMap, or Map<PoolString, T> for a sorted order")]] PoolMap : public Map<PoolString, T, eastl::less<PoolString>> {
    public:
        using Base = Map<PoolString, T, eastl::less<PoolString>>;
        using Base::Base;

        // Heterogeneous lookup: the caller does not name the comparator
        template <typename K>
        auto Find(const K& key) const {
            return this->find(key);
        }
    };

}  // namespace BECore

namespace eastl {

    template <>
    struct equal_to<BECore::PoolString> {
        using is_transparent = void;

        constexpr bool operator()(const BECore::PoolString& lhs, const BECore::PoolString& rhs) const noexcept {
            return lhs == rhs;
        }
        constexpr bool operator()(const BECore::PoolString& lhs, const BECore::StringView& rhs) const noexcept {
            return lhs.ToStringView() == rhs;
        }
        constexpr bool operator()(const BECore::StringView& lhs, const BECore::PoolString& rhs) const noexcept {
            return lhs == rhs.ToStringView();
        }
    };

    template <>
    struct less<BECore::PoolString> {
        using is_transparent = void;

        constexpr bool operator()(const BECore::PoolString& lhs, const BECore::PoolString& rhs) const noexcept {
            return lhs.ToStringView() < rhs.ToStringView();
        }
        constexpr bool operator()(const BECore::PoolString& lhs, const BECore::StringView& rhs) const noexcept {
            return lhs.ToStringView() < rhs;
        }
        constexpr bool operator()(const BECore::StringView& lhs, const BECore::PoolString& rhs) const noexcept {
            return lhs < rhs.ToStringView();
        }
    };

}  // namespace eastl
