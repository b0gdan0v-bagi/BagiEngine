#pragma once

#include <BECore/Control/JsonWriteMath.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Reflection/TypeDesc.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <concepts>
#include <utility>
#include <variant>

/**
 * @file JsonWriteReflect.h
 * @brief What the generated `WriteJson` of a `BE_CLASS` / `BE_EVENT` calls: one reflected field written straight into a JsonWriter.
 *
 * The text is what `Serialize` saves for the same value (keys sorted, the shapes of Reflection/CLAUDE.md, "JSON shapes of
 * the reflection pair"); the generator sorts the keys, these helpers write the values.
 *
 * **Native** (nothing allocates beyond the growth of the caller's String, the sorted scratch of a large hash map aside): numbers and `bool`, strings (`String`, `FixedString`, any
 * `eastl::basic_string<char>`, `PoolString`), reflected enums (the name), an object that has `WriteJson` (a `JsonPayload`, the foreign JSON value of an answer, is one: JsonPayload.h), the `Math`
 * types (`JsonWriteMath.h`), a single `IntrusivePtr` of such an object (null writes no member; a factory pointer merges the member `type` into the sorted keys of the object), `Optional` of a native
 * type (an empty one writes no member), a `Pair`, a `Variant`, a map whose key is a scalar and whose value is a scalar or a `BE_CLASS`, and a `Vector` / `SmallVector` / `FixedVector` / `Array` of
 * numbers, strings, `Math` values or objects that have `WriteJson` and at least two fields. **Bridged** (`Ser::Save` into a `JsonStreamSerializer`, taped and written sorted: same bytes, allocates):
 * every other field type.
 *
 * A hash map is written in the sorted order of its accessor: the entries are sorted through pointers in a `SmallVector` of 16, which allocates only past 16 entries.
 * A map entry is the object `{key, value}`; when the value is a `BE_CLASS` its members sit in the entry itself, the `key` merged in (the object's own member `key` wins).
 * A map with another kind of value (a `Math` type, a variant, a pointer, an event) bridges.
 *
 * Sequences of pointers bridge as well: an element may carry `type` and `enabled`, and only an `Array` writes a (blank) element for a null one. So do sequences of pairs, variants and maps, and a
 * sequence of one-field objects: the bridge writes an element that holds only a scalar `value` as that scalar (`[1,2,3]`), and the native writer cannot take a written object back. An element with two
 * or more fields never collapses. Known gap: an element with a field `value` whose other fields are all absent (an empty `Optional`, a null pointer) collapses in the bridge and is written as an
 * object here.
 *
 * A class with a reflected parent is native: its members merge with its parent's (MemberMerge). A member that writes nothing (an empty `Optional`, a null
 * pointer) hides a member of the same key in a parent, and in a factory object the `type` the pointer writes, where the bridge keeps that one.
 *
 * This header must stay light, it is included by every generated file: the bridge's tape and serializer live in JsonWriteReflect.cpp, never include them here.
 */

namespace BECore::JsonWrite {

    class MemberMerge;

    /// The object writes itself into a JsonWriter (a generated `WriteJson`)
    template <typename T>
    concept HasWriteJson = requires(const T& value, JsonWriter& writer) {
        value.WriteJson(writer);
    };

    /// The class writes its members into an open object (a `BE_CLASS`; a `BE_EVENT` has none)
    template <typename T>
    concept HasWriteJsonMembers = requires(const T& value, JsonWriter& writer, MemberMerge* outer) {
        value.WriteJsonMembers(writer, outer);
    };

    /// The class declares how many fields it has (BE_CLASS and BE_EVENT do)
    template <typename T>
    concept HasStaticFieldCount = requires {
        {T::GetStaticFieldCount()}->std::convertible_to<size_t>;
    };

    /// The members of the Write set of `Serialize`. A type outside it (a `char`, a `long` on a platform where it is no `int64_t`) does not compile through
    /// the bridge either, so it is not widened here
    template <typename T>
    concept IsJsonNumber = std::same_as<T, bool> || std::same_as<T, int8_t> || std::same_as<T, uint8_t> || std::same_as<T, int16_t> || std::same_as<T, uint16_t> || std::same_as<T, int32_t> ||
                           std::same_as<T, uint32_t> || std::same_as<T, int64_t> || std::same_as<T, uint64_t> || std::same_as<T, float> || std::same_as<T, double>;

    namespace Detail {

        /// An object of fewer fields may serialize to the single member `value`, which the bridge writes as a scalar
        inline constexpr size_t kFieldsThatNeverCollapse = 2;

        /// Written as one bare value: a number, a bool, a string of any kind (`TextTraits` is the list of the accessors, `PoolString` included), a reference
        template <typename T>
        concept IsScalar = IsJsonNumber<T> || ::BECore::Detail::TextTraits<T>::kMatch || IsObjectReference<T>;

        template <typename T>
        concept IsObjectElement = HasWriteJson<T> && HasStaticFieldCount<T>;

        template <typename T>
        void WriteScalar(JsonWriter& w, const T& value) {
            if constexpr (IsJsonNumber<T> || std::same_as<T, PoolString>) {
                w.Value(value);
            } else if constexpr (IsObjectReference<T>) {
                w.Value(value.GetText());
            } else {
                w.Value(StringView(value.data(), value.size()));
            }
        }

        inline constexpr StringView kFirstLiteral = "\"first\":";
        inline constexpr StringView kSecondLiteral = "\"second\":";
        inline constexpr StringView kIndexLiteral = "\"index\":";
        inline constexpr StringView kValueLiteral = "\"value\":";
        inline constexpr StringView kKeyLiteral = "\"key\":";
        inline constexpr StringView kKeyName = "key";

        /// The scratch of a sorted hash map lives on the stack up to this many entries
        inline constexpr size_t kInlineMapEntries = 16;

        /// A map the writer takes natively: a scalar key and a scalar or a `BE_CLASS` value (`SaveElement` puts a `Serialize` of any other value into the entry itself)
        template <typename Map>
        concept IsNativeMap = ::BECore::Detail::IsMapType<Map> && IsScalar<typename ::BECore::Detail::MapTraits<Map>::Key> &&
                              (IsScalar<typename ::BECore::Detail::MapTraits<Map>::Value> || HasWriteJsonMembers<typename ::BECore::Detail::MapTraits<Map>::Value>);

        template <typename Map>
        concept IsHashMap = requires {
            typename Map::hasher;
        };

    }  // namespace Detail

    /// A key that a level and the level that asks have both: whose member is written
    CORE_ENUM(MergeTie, uint8_t, ThisLevel, Caller)

    /**
     * @brief The members of one derived level of a class chain, waiting to be written between those of the classes above it.
     *
     * `Serialize` of a class with a reflected parent saves one object: the parent's members first, then the child's, by key, so the keys come out
     * sorted over the whole chain and a key that child and parent both have holds the child's value. A streaming writer cannot sort, so the
     * generated `WriteJsonMembers` of the root class (the one with no reflected parent) writes its sorted members, and before each one asks its
     * @c outer (the level just below it) to write what sorts before that key. The level of a derived class holds its sorted keys and a
     * function that writes member `i`; it passes itself up the chain by a qualified call of the parent's `WriteJsonMembers`.
     *
     * The root level asks about its keys in increasing order, so each level walks its members once. The merge lives on the stack of the call: nothing allocates.
     * Known gap: a member that writes nothing (an empty `Optional`, a null pointer) still hides the same key of a parent,
     * where the bridge keeps the parent's.
     */
    class MemberMerge {
    public:
        using WriteMember = FunctionRef<void(JsonWriter&, size_t)>;

        /// @p keys are the bare names of this level, sorted and unique; @p write writes member `i` of them as `SaveField` does. A derived class's level
        /// keeps its ties; the `type` of a factory pointer yields them (a member of the object itself named `type` wins over it)
        MemberMerge(const StringView* keys, size_t count, WriteMember write, MemberMerge* outer, MergeTie tie = MergeTie::ThisLevel)
            : _keys(keys), _count(count), _write(write), _outer(outer), _tie(tie) {}

        MemberMerge(const MemberMerge&) = delete;
        MemberMerge& operator=(const MemberMerge&) = delete;

        /**
         * @brief Writes every pending member of this level and of the levels below it whose key sorts before @p limit.
         *
         * @return false when a pending member has exactly @p limit: it was written here (the most derived one) and the caller skips its own
         */
        bool Before(JsonWriter& w, StringView limit);

        /// Writes what is left of this level and of the levels below it, in key order
        void Finish(JsonWriter& w);

    private:
        /// Writes member `_next` unless a level below holds the same key, which wins; the keys below it that sort first are written either way
        void WriteNext(JsonWriter& w);

        const StringView* _keys;
        size_t _count;
        WriteMember _write;
        MemberMerge* _outer;
        MergeTie _tie;
        size_t _next = 0;
    };

    /// Writes the member @p key of the open object from what @p save writes with `Ser::Save` into a `JsonStreamSerializer`: the document is taped
    /// and the member copied with `WriteJsonSorted` (keys in byte order); nothing when the member is absent (an empty `Optional`, a null pointer).
    /// @p key is the bare name. A writer that is not valid is not asked again. The bridge allocates (a scratch text and a tape per call): the
    /// path of the types that have no native writer, never a hot path. A name written twice in one object keeps its first value.
    void WriteSerializedMember(JsonWriter& w, StringView key, FunctionRef<void(ISerializer&)> save);

    /// Writes the object @p serialize saves (`Serialize(s)` of a class) as the next value, the same way (and allocating the same)
    void WriteSerializedObject(JsonWriter& w, FunctionRef<void(ISerializer&)> serialize);

    namespace Detail {

        /// A single `IntrusivePtr`: nothing for null; the object of the dynamic type (`WriteJson` is virtual); for a factory pointer the same with the member
        /// `type` merged into the sorted keys, as `DataAccessor` writes it. A pointee with no writer of its own is bridged.
        template <typename Ptr>
        void SavePointer(JsonWriter& w, StringView keyLiteral, StringView key, const Ptr& ptr) {
            using Pointee = typename ::BECore::Detail::IntrusivePtrPointeeType<Ptr>::type;
            if constexpr (::BECore::Detail::HasInnerFactory<Ptr> && HasWriteJsonMembers<Pointee>) {
                if (ptr) {
                    static constexpr StringView kTypeKey = "type";
                    const StringView typeName = ptr->GetTypeMeta().typeName;
                    const auto writeType = [typeName](JsonWriter& writer, size_t) {
                        writer.KeyLiteral("\"type\":");
                        writer.Value(typeName);
                    };
                    MemberMerge typeMerge(&kTypeKey, 1, writeType, nullptr, MergeTie::Caller);
                    w.KeyLiteral(keyLiteral);
                    w.BeginObject();
                    ptr->WriteJsonMembers(w, &typeMerge);
                    w.EndObject();
                }
            } else if constexpr (!::BECore::Detail::HasInnerFactory<Ptr> && HasWriteJson<Pointee>) {
                if (ptr) {
                    w.KeyLiteral(keyLiteral);
                    ptr->WriteJson(w);
                }
            } else {
                WriteSerializedMember(w, key, [&](ISerializer& s) { Ser::Save(s, ptr, key); });
            }
        }

    }  // namespace Detail

    template <typename T>
    void SaveField(JsonWriter& w, StringView keyLiteral, StringView key, const T& value);

    namespace Detail {

        /// `{first, second}`, each member written as a field of that name (an empty `Optional` member writes nothing)
        template <typename P>
        void SavePair(JsonWriter& w, StringView keyLiteral, const P& pair) {
            w.KeyLiteral(keyLiteral);
            w.BeginObject();
            SaveField(w, kFirstLiteral, "first", pair.first);
            SaveField(w, kSecondLiteral, "second", pair.second);
            w.EndObject();
        }

        /// `{index, value}`; the active alternative is the `value` (a `monostate` writes no `value`)
        template <typename Var, size_t... I>
        void SaveVariantAlternative(JsonWriter& w, const Var& variant, std::index_sequence<I...> /*indices*/) {
            const size_t active = variant.index();
            static_cast<void>(((active == I ? (SaveField(w, kValueLiteral, "value", std::get<I>(variant)), true) : false) || ...));
        }

        template <typename... Ts>
        void SaveVariant(JsonWriter& w, StringView keyLiteral, const Variant<Ts...>& variant) {
            w.KeyLiteral(keyLiteral);
            w.BeginObject();
            w.KeyLiteral(kIndexLiteral);
            w.Value(static_cast<int32_t>(variant.index()));
            SaveVariantAlternative(w, variant, std::index_sequence_for<Ts...>{});
            w.EndObject();
        }

        /// One entry of a map: `{key, value}`, or the `key` merged into the members of a `BE_CLASS` value
        template <typename K, typename V>
        void SaveMapEntry(JsonWriter& w, const K& key, const V& value) {
            w.BeginObject();
            if constexpr (IsScalar<V>) {
                w.KeyLiteral(kKeyLiteral);
                WriteScalar(w, key);
                w.KeyLiteral(kValueLiteral);
                WriteScalar(w, value);
            } else {
                const auto writeKey = [&key](JsonWriter& writer, size_t) {
                    writer.KeyLiteral(kKeyLiteral);
                    WriteScalar(writer, key);
                };
                MemberMerge keyMerge(&kKeyName, 1, writeKey, nullptr, MergeTie::Caller);
                value.WriteJsonMembers(w, &keyMerge);
            }
            w.EndObject();
        }

        template <typename Map>
        void SaveMap(JsonWriter& w, StringView keyLiteral, const Map& map) {
            using K = typename Map::key_type;
            using V = typename Map::mapped_type;
            w.KeyLiteral(keyLiteral);
            w.BeginArray();
            if constexpr (IsHashMap<Map> && requires(const K& a, const K& b) { {a < b}->std::convertible_to<bool>; }) {
                SmallVector<Ser::Detail::SortedEntry<K, V>, kInlineMapEntries> sorted;
                sorted.reserve(map.size());
                for (const auto& [k, v] : map) {
                    sorted.push_back({&k, &v});
                }
                eastl::sort(sorted.begin(), sorted.end(), [](const Ser::Detail::SortedEntry<K, V>& a, const Ser::Detail::SortedEntry<K, V>& b) { return *a.key < *b.key; });
                for (const Ser::Detail::SortedEntry<K, V>& entry : sorted) {
                    SaveMapEntry(w, *entry.key, *entry.value);
                }
            } else {
                for (const auto& [k, v] : map) {
                    SaveMapEntry(w, k, v);
                }
            }
            w.EndArray();
        }

    }  // namespace Detail

    /**
     * @brief Writes the member of the open object that holds @p value
     *
     * @param keyLiteral The ready key, the quoted name and its colon (`"count":`); a generator holds it as a constant
     * @param key The bare name, which only the bridge needs
     */
    template <typename T>
    void SaveField(JsonWriter& w, StringView keyLiteral, StringView key, const T& value) {
        if constexpr (Detail::IsScalar<T>) {
            w.KeyLiteral(keyLiteral);
            Detail::WriteScalar(w, value);
        } else if constexpr (IsReflectedEnum<T>) {
            w.KeyLiteral(keyLiteral);
            w.Value(EnumUtils<T>::ToString(value));
        } else if constexpr (HasWriteJson<T>) {
            w.KeyLiteral(keyLiteral);
            value.WriteJson(w);
        } else if constexpr (HasWriteMath<T>) {
            w.KeyLiteral(keyLiteral);
            WriteMath(w, value);
        } else if constexpr (std::same_as<T, std::monostate>) {
            // The empty alternative of a variant: its index alone says it is active
        } else if constexpr (::BECore::Detail::OptionalTraits<T>::kMatch) {
            if (value.has_value()) {
                SaveField(w, keyLiteral, key, *value);
            }
        } else if constexpr (::BECore::Detail::ListTraits<T>::kMatch) {
            using Element = typename ::BECore::Detail::ListTraits<T>::Element;
            const auto saveBridged = [&] { WriteSerializedMember(w, key, [&](ISerializer& s) { Ser::Save(s, value, key); }); };
            if constexpr (Detail::IsScalar<Element>) {
                w.KeyLiteral(keyLiteral);
                w.BeginArray();
                for (const Element& element : value) {
                    Detail::WriteScalar(w, element);
                }
                w.EndArray();
            } else if constexpr (HasWriteMath<Element>) {
                w.KeyLiteral(keyLiteral);
                w.BeginArray();
                for (const Element& element : value) {
                    WriteMath(w, element);
                }
                w.EndArray();
            } else if constexpr (Detail::IsObjectElement<Element>) {
                if (Element::GetStaticFieldCount() >= Detail::kFieldsThatNeverCollapse) {
                    w.KeyLiteral(keyLiteral);
                    w.BeginArray();
                    for (const Element& element : value) {
                        element.WriteJson(w);
                    }
                    w.EndArray();
                } else {
                    saveBridged();
                }
            } else {
                saveBridged();
            }
        } else if constexpr (::BECore::Detail::IsIntrusivePtr<T>) {
            Detail::SavePointer(w, keyLiteral, key, value);
        } else if constexpr (::BECore::Detail::IsPairType<T>) {
            Detail::SavePair(w, keyLiteral, value);
        } else if constexpr (::BECore::Detail::IsVariantType<T>) {
            Detail::SaveVariant(w, keyLiteral, value);
        } else if constexpr (Detail::IsNativeMap<T>) {
            Detail::SaveMap(w, keyLiteral, value);
        } else {
            WriteSerializedMember(w, key, [&](ISerializer& s) { Ser::Save(s, value, key); });
        }
    }

}  // namespace BECore::JsonWrite
