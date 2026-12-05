#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Reflection/StrictText.h>
#include <BECore/Reflection/TypeDesc.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <EASTL/sort.h>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>

namespace BECore {

    /// How a diff and a patch see a value of a reflected field: a `Leaf` is only written and replaced whole, every other shape is also walked into
    CORE_ENUM(ValueShape, uint8_t, Leaf, Object, Pointer, Sequence, Map, Optional, Pair, Variant)

    /// The key under which the text of a patch value holds it
    inline constexpr StringView kPatchValueKey = "v";

    /// A value of a type its holder does not name, in storage of its own
    class OwnedValue {
    public:
        OwnedValue() = default;

        OwnedValue(const OwnedValue&) = delete;
        OwnedValue& operator=(const OwnedValue&) = delete;

        OwnedValue(OwnedValue&& other) noexcept : _value(std::exchange(other._value, nullptr)), _destroy(other._destroy) {}

        OwnedValue& operator=(OwnedValue&& other) noexcept {
            if (this != &other) {
                Reset();
                _value = std::exchange(other._value, nullptr);
                _destroy = other._destroy;
            }
            return *this;
        }

        ~OwnedValue() {
            Reset();
        }

        /// Takes @p value over by move
        template <typename T>
        static OwnedValue Of(T&& value) {
            using Plain = std::remove_cvref_t<T>;
            OwnedValue owned;
            owned._value = MakeUnique<Plain>(std::forward<T>(value)).release();
            owned._destroy = [](void* raw) { const UniquePtr<Plain> last(static_cast<Plain*>(raw)); };
            return owned;
        }

        [[nodiscard]] void* Get() const {
            return _value;
        }

        explicit operator bool() const {
            return _value != nullptr;
        }

    private:
        void Reset() {
            if (_value != nullptr) {
                _destroy(std::exchange(_value, nullptr));
            }
        }

        void* _value = nullptr;
        void (*_destroy)(void*) = nullptr;
    };

    struct ValueAccess;

    /// The elements of a `Sequence`
    struct SequenceAccess {
        size_t (*size)(const void* list) = nullptr;
        void* (*at)(void* list, size_t index) = nullptr;
        /// False for a full fixed container
        bool (*hasRoom)(const void* list) = nullptr;
        /// Moves the element at @p element in before the position @p index. Null, as `take` is, for a list whose number of elements is fixed
        void (*insert)(void* list, size_t index, void* element) = nullptr;
        OwnedValue (*take)(void* list, size_t index) = nullptr;
        /// Writes @p element as the list writes it inside the scope of one of its array elements
        void (*saveElement)(const void* element, ISerializer& serializer) = nullptr;
    };

    /// The entries of a `Map`; a key is named by the path segment that selects it
    struct MapAccess {
        /// In the order a save writes the entries
        Vector<PathSegment> (*keys)(const void* map) = nullptr;
        /// Whether the segment spells a key of this map's key type
        bool (*isKey)(const PathSegment& segment) = nullptr;
        /// The value under the key; null when there is none. Never interns
        void* (*find)(void* map, const PathSegment& key) = nullptr;
        /// False for a full fixed container
        bool (*hasRoom)(const void* map) = nullptr;
        /// Moves the value at @p value in under a key that is not there. Interns the text of a `PoolString` key. Null, as `take` is, for a value that cannot be moved
        void (*insert)(void* map, const PathSegment& key, void* value) = nullptr;
        OwnedValue (*take)(void* map, const PathSegment& key) = nullptr;
        /// Writes @p value as the map writes it inside the scope of one of its entries, after the key
        void (*saveValue)(const void* value, ISerializer& serializer) = nullptr;
    };

    /**
     * @brief Type-erased access to a value of a reflected field, built from the C++ type (`FieldDesc::access`); static storage
     *
     * Every shape has `save` and `write`. A walkable shape is one whose `Ser::DataAccessor` is the generic one (`kWalkable`): the value of a
     * hand-written accessor is a `Leaf`, since what it writes need not be what its C++ shape holds. A function takes the address of a value of
     * the type the access was built from.
     */
    struct ValueAccess {
        ValueShape shape = ValueShape::Leaf;
        /// Writes the value under @p key, as a field, a pair member, an `Optional` value and a variant alternative are written
        void (*save)(const void* value, ISerializer& serializer, StringView key) = nullptr;
        /// Writes the value into the current scope as a patch holds it: under `kPatchValueKey`, a pointer in the form of a list element, which names its type
        void (*write)(const void* value, ISerializer& serializer) = nullptr;
        /// A default-made value that loaded what `write` wrote; the errors are those of @p deserializer. Null, as `exchange`, for a type that cannot be replaced
        OwnedValue (*read)(IDeserializer& deserializer) = nullptr;
        /// Swaps two values of the type
        void (*exchange)(void* value, void* other) = nullptr;
        /// Object: its class. Pointer: the declared class of the pointee, null when that is no `BE_CLASS`
        const ClassMeta& (*objectMeta)() = nullptr;
        /// Pointer with `objectMeta`: the class of the object it points to, which is not null
        const ClassMeta& (*pointeeMeta)(const void* value) = nullptr;
        /// Pointer: the pointee as its declared class. Optional: the engaged value. Variant: the active alternative. Null when there is none
        void* (*held)(void* value) = nullptr;
        /// Sequence, Map and Optional: of an element, of a mapped value, of the value
        const ValueAccess* item = nullptr;
        /// Pair: of `first` and `second`. Variant: of the alternatives, in index order
        Span<const ValueAccess* const> parts{};
        /// Pair: the member `index` of `parts`
        void* (*part)(void* value, size_t index) = nullptr;
        /// Variant: the index of the active alternative
        size_t (*activePart)(const void* value) = nullptr;
        const SequenceAccess* sequence = nullptr;
        const MapAccess* map = nullptr;
    };

    namespace Detail {

        template <typename T>
        struct ValueAccessHolder;

        template <typename T>
        concept IsWalkableType = requires {
            Ser::DataAccessor<T>::kWalkable;
        };

        /// A value that can be loaded aside and moved in: what a patch replaces and takes back
        template <typename T>
        concept IsReplaceableType = !std::is_same_v<T, TextView> && std::is_default_constructible_v<T> && std::is_move_constructible_v<T> && std::is_move_assignable_v<T>;

        template <typename T>
        concept IsMovableItem = std::is_move_constructible_v<T> && std::is_move_assignable_v<T>;

        template <typename T>
        struct ValueThunks {
            static void Save(const void* value, ISerializer& serializer, StringView key) {
                Ser::Save(serializer, *static_cast<const T*>(value), key);
            }

            static void Write(const void* value, ISerializer& serializer) {
                const T& typed = *static_cast<const T*>(value);
                if constexpr (IsPointerType<T>) {
                    // The element form carries `type`; a null pointer is a text with no key
                    if (typed && serializer.BeginObject(kPatchValueKey)) {
                        Ser::Detail::SaveElement(serializer, typed);
                        serializer.EndObject();
                    }
                } else {
                    Ser::Save(serializer, typed, kPatchValueKey);
                }
            }

            static OwnedValue Read(IDeserializer& deserializer) {
                T value{};
                if constexpr (IsPointerType<T>) {
                    if (deserializer.HasKey(kPatchValueKey)) {
                        if (deserializer.BeginObject(kPatchValueKey)) {
                            Ser::Detail::LoadElement(deserializer, value);
                            deserializer.EndObject();
                        } else {
                            deserializer.ReportError(kPatchValueKey, "Not an object");
                        }
                    }
                } else {
                    Ser::Load(deserializer, value, kPatchValueKey);
                }
                return OwnedValue::Of(std::move(value));
            }

            static void Exchange(void* value, void* other) {
                T& left = *static_cast<T*>(value);
                T& right = *static_cast<T*>(other);
                T held = std::move(left);
                left = std::move(right);
                right = std::move(held);
            }
        };

        template <typename T>
        struct PointerThunks {
            using Pointee = typename PointerTraits<T>::Pointee;

            static void* Held(void* value) {
                return const_cast<std::remove_const_t<Pointee>*>(static_cast<T*>(value)->Get());
            }

            static const ClassMeta& PointeeMeta(const void* value) {
                return (*static_cast<const T*>(value))->GetTypeMeta();
            }
        };

        template <typename T>
        struct OptionalThunks {
            static void* Held(void* value) {
                T& optional = *static_cast<T*>(value);
                return optional.has_value() ? std::addressof(*optional) : nullptr;
            }
        };

        template <typename T>
        struct PairThunks {
            static void* Part(void* value, size_t index) {
                T& pair = *static_cast<T*>(value);
                return index == 0 ? static_cast<void*>(std::addressof(pair.first)) : static_cast<void*>(std::addressof(pair.second));
            }
        };

        template <typename T>
        struct VariantThunks {
            static void* Held(void* value) {
                return std::visit([](auto& active) -> void* { return std::addressof(active); }, *static_cast<T*>(value));  //-NoStd: the visit of a Variant, which has no alias
            }

            static size_t ActivePart(const void* value) {
                return static_cast<const T*>(value)->index();
            }
        };

        /// The accesses of the members of a pair or of the alternatives of a variant
        template <typename... Ts>
        struct PartsTable {
            static constexpr const ValueAccess* kParts[] = {&ValueAccessHolder<Ts>::kValue...};

            static constexpr Span<const ValueAccess* const> Get() {
                return Span<const ValueAccess* const>(kParts, sizeof...(Ts));
            }
        };

        template <typename T>
        struct PartsOf;

        template <typename A, typename B>
        struct PartsOf<Pair<A, B>> : PartsTable<A, B> {};

        template <typename... Ts>
        struct PartsOf<Variant<Ts...>> : PartsTable<Ts...> {};

        template <typename List>
        struct SequenceThunks {
            using Element = typename ListTraits<List>::Element;

            static size_t Size(const void* list) {
                return static_cast<const List*>(list)->size();
            }

            static void* At(void* list, size_t index) {
                return std::addressof((*static_cast<List*>(list))[index]);
            }

            static bool HasRoom(const void* list) {
                return !Ser::Detail::IsFull(*static_cast<const List*>(list));
            }

            static void Insert(void* list, size_t index, void* element) {
                List& typed = *static_cast<List*>(list);
                typed.insert(typed.begin() + index, std::move(*static_cast<Element*>(element)));
            }

            static OwnedValue Take(void* list, size_t index) {
                List& typed = *static_cast<List*>(list);
                OwnedValue taken = OwnedValue::Of(std::move(typed[index]));
                typed.erase(typed.begin() + index);
                return taken;
            }

            static void SaveElement(const void* element, ISerializer& serializer) {
                Ser::Detail::SaveElement(serializer, *static_cast<const Element*>(element));
            }

            static constexpr SequenceAccess Make() {
                SequenceAccess access;
                access.size = &Size;
                access.at = &At;
                access.hasRoom = &HasRoom;
                access.saveElement = &SaveElement;
                if constexpr (ListTraits<List>::kResizable && IsMovableItem<Element>) {
                    access.insert = &Insert;
                    access.take = &Take;
                }
                return access;
            }
        };

        template <typename K>
        concept IsMapKey = std::is_arithmetic_v<K> || IsTextType<K>;

        template <typename K>
        PathSegment SegmentOfKey(const K& key) {
            PathSegment segment;
            segment.kind = PathSegmentKind::Key;
            if constexpr (std::is_same_v<K, PoolString>) {
                segment.text = String(key.ToStringView());
            } else if constexpr (std::is_same_v<K, bool>) {
                segment.text = key ? "true" : "false";
            } else if constexpr (std::is_integral_v<K>) {
                if (key >= K{0} && static_cast<uint64_t>(key) <= PropertyPathLimits::kMaxIndex) {
                    segment.kind = PathSegmentKind::Index;
                    segment.index = static_cast<uint32_t>(key);
                } else if constexpr (std::is_signed_v<K>) {
                    segment.text = Format("{}", static_cast<int64_t>(key));
                } else {
                    segment.text = Format("{}", static_cast<uint64_t>(key));
                }
            } else if constexpr (std::is_floating_point_v<K>) {
                segment.text = Format("{}", key);
            } else {
                segment.text = String(key.data(), key.size());
            }
            return segment;
        }

        /// The key @p segment spells, for a key type that is no `PoolString` (which is looked up, never made here)
        template <typename K>
        Optional<K> KeyOfSegment(const PathSegment& segment) {
            if constexpr (std::is_integral_v<K> && !std::is_same_v<K, bool>) {
                if (segment.kind == PathSegmentKind::Index) {
                    if (static_cast<uint64_t>(segment.index) > static_cast<uint64_t>(std::numeric_limits<K>::max())) {
                        return {};
                    }
                    return static_cast<K>(segment.index);
                }
            }
            if (segment.kind != PathSegmentKind::Key) {
                return {};
            }
            if constexpr (std::is_arithmetic_v<K>) {
                K key{};
                if (StrictText::Parse(StringView(segment.text), key) != StrictText::Status::Ok) {
                    return {};
                }
                return key;
            } else {
                return K(segment.text.data(), segment.text.size());
            }
        }

        template <typename Map>
        struct MapThunks {
            using Key = typename MapTraits<Map>::Key;
            using Value = typename MapTraits<Map>::Value;

            static bool IsKey(const PathSegment& segment) {
                if constexpr (std::is_same_v<Key, PoolString>) {
                    return segment.kind == PathSegmentKind::Key;
                } else {
                    return KeyOfSegment<Key>(segment).has_value();
                }
            }

            static auto Locate(Map& map, const PathSegment& segment) {
                if constexpr (std::is_same_v<Key, PoolString>) {
                    // A text the pool does not hold is the key of no map
                    const Optional<PoolString> key = segment.kind == PathSegmentKind::Key ? PoolString::Find(StringView(segment.text)) : Optional<PoolString>{};
                    return key.has_value() ? map.find(*key) : map.end();
                } else {
                    const Optional<Key> key = KeyOfSegment<Key>(segment);
                    return key.has_value() ? map.find(*key) : map.end();
                }
            }

            static Vector<PathSegment> Keys(const void* map) {
                const Map& typed = *static_cast<const Map*>(map);
                Vector<const Key*> ordered;
                ordered.reserve(typed.size());
                for (const auto& entry : typed) {
                    ordered.push_back(&entry.first);
                }
                // A hash map saves its keys sorted; the others save in their own order
                if constexpr (requires { typed.bucket_count(); }) {
                    eastl::sort(ordered.begin(), ordered.end(), [](const Key* a, const Key* b) { return Ser::Detail::IsKeyBefore(*a, *b); });
                }
                Vector<PathSegment> segments;
                segments.reserve(ordered.size());
                for (const Key* key : ordered) {
                    segments.push_back(SegmentOfKey(*key));
                }
                return segments;
            }

            static void* Find(void* map, const PathSegment& segment) {
                Map& typed = *static_cast<Map*>(map);
                const auto found = Locate(typed, segment);
                return found != typed.end() ? std::addressof(found->second) : nullptr;
            }

            static bool HasRoom(const void* map) {
                return !Ser::Detail::IsFull(*static_cast<const Map*>(map));
            }

            static void Insert(void* map, const PathSegment& segment, void* value) {
                Map& typed = *static_cast<Map*>(map);
                if constexpr (std::is_same_v<Key, PoolString>) {
                    typed.emplace(PoolString::Intern(StringView(segment.text)), std::move(*static_cast<Value*>(value)));
                } else {
                    typed.emplace(*KeyOfSegment<Key>(segment), std::move(*static_cast<Value*>(value)));
                }
            }

            static OwnedValue Take(void* map, const PathSegment& segment) {
                Map& typed = *static_cast<Map*>(map);
                const auto found = Locate(typed, segment);
                OwnedValue taken = OwnedValue::Of(std::move(found->second));
                typed.erase(found);
                return taken;
            }

            static void SaveValue(const void* value, ISerializer& serializer) {
                Ser::Detail::SaveElement(serializer, *static_cast<const Value*>(value));
            }

            static constexpr MapAccess Make() {
                MapAccess access;
                access.keys = &Keys;
                access.isKey = &IsKey;
                access.find = &Find;
                access.hasRoom = &HasRoom;
                access.saveValue = &SaveValue;
                if constexpr (IsMovableItem<Value>) {
                    access.insert = &Insert;
                    access.take = &Take;
                }
                return access;
            }
        };

        template <typename List>
        inline constexpr SequenceAccess kSequenceAccess = SequenceThunks<List>::Make();

        template <typename Map>
        inline constexpr MapAccess kMapAccess = MapThunks<Map>::Make();

        template <typename T>
        constexpr ValueAccess MakeValueAccess() {
            ValueAccess access;
            access.save = &ValueThunks<T>::Save;
            access.write = &ValueThunks<T>::Write;
            if constexpr (IsReplaceableType<T>) {
                access.read = &ValueThunks<T>::Read;
                access.exchange = &ValueThunks<T>::Exchange;
            }
            if constexpr (!IsWalkableType<T>) {
                return access;
            } else if constexpr (IsPointerType<T>) {
                using Pointee = typename PointerTraits<T>::Pointee;
                access.shape = ValueShape::Pointer;
                access.held = &PointerThunks<T>::Held;
                if constexpr (HasStaticMeta<Pointee> && requires(const Pointee& pointee) { pointee.GetTypeMeta(); }) {
                    access.objectMeta = &Pointee::GetStaticTypeMeta;
                    access.pointeeMeta = &PointerThunks<T>::PointeeMeta;
                }
            } else if constexpr (IsListType<T>) {
                access.shape = ValueShape::Sequence;
                access.sequence = &kSequenceAccess<T>;
                access.item = &ValueAccessHolder<typename ListTraits<T>::Element>::kValue;
            } else if constexpr (IsMapType<T>) {
                if constexpr (IsMapKey<typename MapTraits<T>::Key>) {
                    access.shape = ValueShape::Map;
                    access.map = &kMapAccess<T>;
                    access.item = &ValueAccessHolder<typename MapTraits<T>::Value>::kValue;
                }
            } else if constexpr (IsOptionalType<T>) {
                access.shape = ValueShape::Optional;
                access.held = &OptionalThunks<T>::Held;
                access.item = &ValueAccessHolder<typename OptionalTraits<T>::Value>::kValue;
            } else if constexpr (IsPairType<T>) {
                access.shape = ValueShape::Pair;
                access.part = &PairThunks<T>::Part;
                access.parts = PartsOf<T>::Get();
            } else if constexpr (IsVariantType<T>) {
                access.shape = ValueShape::Variant;
                access.held = &VariantThunks<T>::Held;
                access.activePart = &VariantThunks<T>::ActivePart;
                access.parts = PartsOf<T>::Get();
            } else if constexpr (HasStaticMeta<T>) {
                access.shape = ValueShape::Object;
                access.objectMeta = &T::GetStaticTypeMeta;
            }
            return access;
        }

        template <typename T>
        struct ValueAccessHolder {
            static constexpr ValueAccess kValue = MakeValueAccess<T>();
        };

    }  // namespace Detail

    /// The access to a value of type @p T, which has a `Ser::DataAccessor`; static storage
    template <typename T>
    constexpr const ValueAccess& ValueAccessOf() {
        return Detail::ValueAccessHolder<std::remove_cv_t<T>>::kValue;
    }

}  // namespace BECore
