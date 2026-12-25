#pragma once

#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Reflection/Diff/ValueAccess.h>
#include <BECore/Reflection/EventFieldInfo.h>
#include <BECore/Reflection/EventOps.h>
#include <BECore/Reflection/FactoryTraits.h>
#include <BECore/Reflection/FieldAttributes.h>
#include <BECore/Reflection/MethodInfo.h>
#include <BECore/Reflection/ObjectEvent.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeDesc.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

namespace BECore {

    /**
     * @brief An object whose type the holder does not name (one made by `TypeInfo::create`): an erased pointer to it, and its ownership
     *
     * Holds one reference of an intrusive pointer family (`RefCountedAtomic` or `RefCountedNonAtomic`), or a plain object of its
     * own, and gives it back with the release thunk of the object's own type, so the object is deleted by its own class whatever
     * the caller knows of it. `Get()` is the address of the **made type** (the derived one); a base subobject is at
     * `TypeInfo::parentOffset` from it.
     */
    class OwnedObject {
    public:
        OwnedObject() = default;

        OwnedObject(const OwnedObject&) = delete;
        OwnedObject& operator=(const OwnedObject&) = delete;

        OwnedObject(OwnedObject&& other) noexcept : _object(std::exchange(other._object, nullptr)), _release(std::exchange(other._release, nullptr)) {}

        OwnedObject& operator=(OwnedObject&& other) noexcept {
            if (this != &other) {
                Reset();
                _object = std::exchange(other._object, nullptr);
                _release = std::exchange(other._release, nullptr);
            }
            return *this;
        }

        ~OwnedObject() {
            Reset();
        }

        /// Takes over the reference @p pointer holds
        template <typename Ptr>
        requires requires(Ptr& pointer) {
            pointer.Get()->AddRef();
            pointer.Reset();
        }
        static OwnedObject Adopt(Ptr pointer) {
            using Object = std::remove_pointer_t<decltype(pointer.Get())>;
            OwnedObject owned;
            if (Object* object = pointer.Get(); object != nullptr) {
                object->AddRef();
                pointer.Reset();
                owned._object = object;
                owned._release = [](void* raw) { static_cast<const Object*>(raw)->ReleaseRef(); };
            }
            return owned;
        }

        /// Takes over a plain object that no reference count owns
        template <typename T>
        static OwnedObject Adopt(UniquePtr<T> pointer) {
            OwnedObject owned;
            if (T* object = pointer.release(); object != nullptr) {
                owned._object = object;
                owned._release = [](void* raw) { const UniquePtr<T> last(static_cast<T*>(raw)); };
            }
            return owned;
        }

        [[nodiscard]] void* Get() const {
            return _object;
        }

        explicit operator bool() const {
            return _object != nullptr;
        }

        /// Gives the reference back; the object is deleted when it was the last one
        void Reset() {
            if (_object != nullptr) {
                _release(_object);
                _object = nullptr;
                _release = nullptr;
            }
        }

    private:
        void* _object = nullptr;
        void (*_release)(void*) = nullptr;
    };

    /// One parameter of a reflected method
    struct ParamDesc {
        StringView name;
        /// `Unknown` for a type that cannot be read from outside (an interface reference, a pointer that is no link)
        const TypeDesc* type = nullptr;
    };

    /**
     * @brief One reflected field of a type
     *
     * `offset` is the distance from the object's address to the field, taken once from the member pointer (`TypeInfo.h`,
     * `Detail::SubobjectOffset`); `address` finds the same field with well defined C++ and is the reference the offset is checked
     * against. A reader that needs speed uses the offset, nothing else may assume it.
     */
    struct FieldDesc {
        /// The name in a file: the C++ name without its leading underscore
        StringView name;
        StringView cppName;
        FieldAttributes attributes;
        const TypeDesc* type = nullptr;
        /// The value of the field as a diff walks it and a patch replaces it; null exactly when `save` is
        const ValueAccess* access = nullptr;
        /**
         * @brief `FactoryTraits<Base>::elementName` when the field is a pointer to, or a list of pointers to, a factory base; else empty
         *
         * Taken here, in the translation unit of the type that owns the field, because that is where its `.gen.hpp` has inlined the
         * traits: a derived type's own unit does not see them. `TypeRegistry::FactoryElementName` finds the name of a base from it.
         */
        StringView factoryElementName{};
        size_t offset = 0;
        void* (*address)(void* object) = nullptr;
        /// Writes the field of @p object (as `address` takes it) under `name`, as `Serialize` does; null for a type that cannot be written
        void (*save)(const void* object, ISerializer& serializer) = nullptr;
        /**
         * @brief Replaces the field of @p object by what @p deserializer, which holds no error yet, has under `name`; null for a type that cannot be read
         *
         * The value is read into a default-made one and moved in only when no error came of it, so a refused read keeps the field and
         * nothing of the old value survives an accepted one: a key that is not there (an empty `Optional`) gives the default-made value.
         * A type that is not default constructible and movable is read in place.
         */
        void (*load)(void* object, IDeserializer& deserializer) = nullptr;
    };

    /**
     * @brief One method marked `BE_FUNCTION`
     *
     * `callable`: every parameter can be default made and read through `Ser::Load` and the result is `void` or can be written through
     * `Ser::Save`, and none of them is or holds an intrusive pointer. A method that is not (an `IDeserializer&`, a pointer that is no
     * link, a non-const reference) is listed all the same. One non-const reference is taken: the **out list**, the last parameter of a
     * `void` method, a list (`Vector`, `SmallVector`, `FixedVector`, `Array`). The method fills it and it is the result of the call: a caller
     * does not pass it, `params` leaves it out and `result` is its descriptor. A list taken by reference keeps its buffer from call to
     * call, so a method keeps no pointer or view into one.
     */
    struct MethodDesc {
        StringView name;
        bool isConst = false;
        bool callable = false;
        Span<const ParamDesc> params{};
        /// `Void` for no result, `Unknown` for a result that cannot be written
        const TypeDesc* result = nullptr;
        /**
         * @brief Calls the method on @p object, the address of an object of the **declaring** type; null exactly when `callable` is false
         *
         * Makes every parameter by default and reads it from the current scope of @p args under its `ParamDesc::name`; a key that
         * is missing is the error `Argument is missing` under that name, except for an `Optional` parameter, which stays empty.
         * Then calls `args.FinishLoad()`, so a key that no parameter asked for is a finding too. The method runs only when
         * @p args holds no error then, so who wants a wrong argument refused (not defaulted, not ignored) turns on strict values and
         * the diagnostics `Error` first (`CallMethod` does). A virtual method goes through the member pointer of the declaring
         * class, so the override runs. A non-void result, or the out list, is written to @p result under the key `result`, also when it
         * is the default value. The buffer of a list taken by reference is kept for the next call (`Detail::KeptArgument`). Returns
         * whether the method ran. Never asserts on @p args.
         */
        bool (*invoke)(void* object, IDeserializer& args, ISerializer& result) = nullptr;
        /**
         * @brief Calls the method on @p object, as `invoke` takes it, with values the caller already holds, and discards the result
         *
         * `arguments[i]` is the address of a value of parameter i's type without `const` and reference. It is only read (a by-value
         * parameter gets a copy) and nothing checks its type: the caller has linked it against `params`. Non-null exactly when
         * `callable` and every parameter can be passed from a `const P&`, so not for a `P&&`, a move-only parameter taken by value or
         * a method with an out list. Allocates nothing of its own.
         */
        void (*invokeValues)(void* object, const void* const* arguments) = nullptr;
    };

    struct TypeInfo;

    /**
     * @brief One event member marked `BE_EVENT_FIELD`: an `ObjectEvent<Payload>` of a class
     *
     * `payload` is the `ClassMeta::typeHash` of `Payload`, not a `TypeInfo*`: the payload registers in its own translation unit, in no
     * defined order, so it is resolved with `TypeRegistry::Find(hash)` when it is used (null then means "not registered").
     */
    struct EventFieldDesc {
        /// The name in a file and for a subscriber: the C++ name without its leading underscore (the generator writes this one)
        StringView name;
        uint64_t payload = 0;
        /// The channel of the member in @p object, the address of an object of the **declaring** type; never null
        ObjectEventChannel* (*channel)(void* object) = nullptr;
        /**
         * @brief Makes a `Payload{}`, loads it from @p fields and publishes it to @p channel; returns whether it did
         *
         * @p payloadInfo is the registered `TypeInfo` of `Payload`, whose `deserialize` does the loading (null for a fieldless payload):
         * the payload's generated code is not visible where the owner is registered, so this thunk never names `Payload::Deserialize`.
         * Then it calls `fields.FinishLoad()` and publishes only when @p fields holds no error, so the caller makes the reader strict
         * first (`EmitByName` does). Null exactly when `Payload` has no default constructor. @p channel is the one `channel` gave.
         */
        bool (*emitFrom)(ObjectEventChannel& channel, const TypeInfo& payloadInfo, IDeserializer& fields) = nullptr;
        /// True when the payload declares `static constexpr bool kClientEmittable = true;` (`EventOps::clientEmit` reads the same flag, `ClientEmittable`).
        /// A payload may hold state the reflection does not see, so what a client makes from fields is limited to the payloads that opted in.
        /// It is a fact of the member's descriptor because the payload is not necessarily an `EventBase`, which has the `EventOps`.
        bool clientEmit = false;
    };

    /**
     * @brief What the engine knows of one reflected type (`BE_CLASS`, `BE_EVENT`) at run time
     *
     * Built once per type by `MakeTypeInfo<T>()`, static storage, found through `TypeRegistry`. It holds only the type's own fields
     * and methods; the parent is named by hash (registration order across translation units is not defined) and `TypeRegistry`
     * walks the chain. The thunks work on a pointer to the object of **this** type.
     */
    struct TypeInfo {
        ClassMeta meta;
        /// `ClassMeta::typeHash` of the reflected parent; 0 for a type with none
        uint64_t parentHash = 0;
        /// Where the parent subobject sits in this type (not 0 when another base comes first)
        size_t parentOffset = 0;
        /// `ClassMeta::typeHash` of the base of the `AbstractFactory` this type registers in; 0 when it registers in none
        uint64_t factoryBase = 0;
        bool isAbstract = false;
        Span<const FieldDesc> fields{};
        Span<const MethodDesc> methods{};
        /// The type's own `BE_EVENT_FIELD` members, in declaration order (a parent's are found through `TypeRegistry::FindEvent`)
        Span<const EventFieldDesc> eventFields{};
        /// Null for a type with no `AcceptPropertyVisitor` (a `BE_EVENT`)
        bool (*acceptVisitor)(void* object, IPropertyVisitor& visitor) = nullptr;
        void (*serialize)(const void* object, ISerializer& serializer) = nullptr;
        void (*deserialize)(void* object, IDeserializer& deserializer) = nullptr;
        /// Null for an abstract type and for a type that registers in no `AbstractFactory`
        OwnedObject (*create)() = nullptr;
        /// How to reach the channel of the event; null unless the type derives `EventBase<T>` (a data-only `BE_EVENT` has none)
        const EventOps* events = nullptr;

        [[nodiscard]] StringView Name() const {
            return meta.typeName;
        }

        [[nodiscard]] uint64_t Hash() const {
            return meta.typeHash;
        }
    };

    namespace Detail {

        /**
         * @brief The distance from the address of a `T` to the part of it that @p project picks (a member, a base subobject)
         *
         * The one place of the reflection that is formally not defined behaviour: @p project is called on an aligned address where no
         * object lives and only forms the address of a part, it never reads. Every compiler lays a non-virtual base and a member
         * out at a fixed distance, which is the thing wanted; the well defined twin is `FieldDesc::address`, and a test compares the
         * two on live objects. **Non-virtual bases only**: the part of a virtual base is found through the object's vtable, so on
         * the dummy address this would crash (at static initialization, since the registration calls it).
         */
        template <typename T, typename Project>
        size_t SubobjectOffset(Project project) {
            // A multiple of any alignment a type can ask for
            constexpr uintptr_t kDummyAddress = 0x100000;
            const T* fake = reinterpret_cast<const T*>(kDummyAddress);
            const void* part = project(fake);
            return static_cast<size_t>(reinterpret_cast<uintptr_t>(part) - kDummyAddress);
        }

        template <typename P>
        struct MemberPointerTraits;

        template <typename C, typename M>
        struct MemberPointerTraits<M C::*> {
            using Class = C;
            using Member = M;
        };

        /// The name a field has in a file (`Ser::Save` key): without the leading underscore
        constexpr StringView SerializedFieldName(StringView cppName) {
            return !cppName.empty() && cppName[0] == '_' ? cppName.substr(1) : cppName;
        }

        template <typename T, auto Ptr>
        void* FieldAddress(void* object) {
            return std::addressof(static_cast<T*>(object)->*Ptr);
        }

        /// The XML element name of the factory a field of type @p Member holds pointers of (a pointer, or a list of pointers); empty for any other field
        template <typename Member>
        constexpr StringView FactoryElementNameOf() {
            if constexpr (IsPointerType<Member>) {
                using Pointee = typename PointerTraits<Member>::Pointee;
                if constexpr (HasFactory<Pointee>) {
                    return FactoryTraits<Pointee>::elementName;
                }
            } else if constexpr (IsListType<Member>) {
                using Element = typename ListTraits<Member>::Element;
                if constexpr (IsPointerType<Element>) {
                    return FactoryElementNameOf<Element>();
                }
            }
            return {};
        }

        template <typename T, size_t I>
        void SaveFieldThunk(const void* object, ISerializer& serializer) {
            constexpr auto info = std::get<I>(ReflectionTraits<T>::fields);
            Ser::Save(serializer, static_cast<const T*>(object)->*(info.ptr), SerializedFieldName(info.name));
        }

        template <typename T, size_t I>
        void LoadFieldThunk(void* object, IDeserializer& deserializer) {
            constexpr auto info = std::get<I>(ReflectionTraits<T>::fields);
            constexpr auto ptr = info.ptr;
            using Member = typename MemberPointerTraits<std::remove_cv_t<decltype(ptr)>>::Member;
            Member& field = static_cast<T*>(object)->*ptr;
            if constexpr (std::is_default_constructible_v<Member> && std::is_move_assignable_v<Member>) {
                Member read{};
                Ser::Load(deserializer, read, SerializedFieldName(info.name));
                if (!deserializer.HasErrors()) {
                    field = std::move(read);
                }
            } else {
                Ser::Load(deserializer, field, SerializedFieldName(info.name));
            }
        }

        /// A link, or an `Optional` or a list of links: what a serializer of content writes of one holds nothing, so it is never read back
        template <typename T>
        consteval bool HoldsLinks() {
            if constexpr (IsLink<T>) {
                return true;
            } else if constexpr (IsOptionalType<T>) {
                return HoldsLinks<typename OptionalTraits<T>::Value>();
            } else if constexpr (IsListType<T>) {
                return HoldsLinks<typename ListTraits<T>::Element>();
            } else {
                return false;
            }
        }

        template <typename T, size_t I>
        FieldDesc MakeFieldDesc() {
            constexpr auto info = std::get<I>(ReflectionTraits<T>::fields);
            constexpr auto ptr = info.ptr;
            using Member = typename MemberPointerTraits<std::remove_cv_t<decltype(ptr)>>::Member;
            static_assert(Describable<Member>, "A reflected field needs a Ser::DataAccessor (Reflection/DataAccessor.h)");

            FieldDesc desc;
            desc.name = SerializedFieldName(info.name);
            desc.cppName = info.name;
            desc.attributes = info.attributes;
            desc.type = &DescribeType<Member>();
            desc.factoryElementName = FactoryElementNameOf<Member>();
            desc.offset = SubobjectOffset<T>([](const T* object) { return static_cast<const void*>(std::addressof(object->*ptr)); });
            desc.address = &FieldAddress<T, ptr>;
            if constexpr (Ser::HasDataAccessor<Member>) {
                desc.save = &SaveFieldThunk<T, I>;
                desc.access = &ValueAccessOf<Member>();
                // A load of a value that is never read back would leave the field as a default-made one
                if constexpr (!IsWriteOnlyValue<Member> && !HoldsLinks<Member>()) {
                    desc.load = &LoadFieldThunk<T, I>;
                }
            }
            return desc;
        }

        /// One parameter or result as `Ser` handles it: made by default, read by `Ser::Load`; a non-const reference could not carry the change back
        template <typename P>
        concept LoadableParam = (!std::is_lvalue_reference_v<P> || std::is_const_v<std::remove_reference_t<P>>) && Describable<std::remove_cvref_t<P>> &&
                                Ser::HasDataAccessor<std::remove_cvref_t<P>> && std::default_initializable<std::remove_cvref_t<P>>;

        /// Whether a type is, or holds as an element, an intrusive pointer (`TypeKind::Pointer`)
        constexpr bool HoldsPointer(const TypeDesc& desc) {
            if (desc.kind == TypeKind::Pointer) {
                return true;
            }
            if ((desc.element != nullptr && HoldsPointer(*desc.element)) || (desc.key != nullptr && HoldsPointer(*desc.key))) {
                return true;
            }
            for (const TypeDesc* alternative : desc.alternatives) {
                if (HoldsPointer(*alternative)) {
                    return true;
                }
            }
            return false;
        }

        /// A call by name neither takes nor gives objects through pointers: loading one would make an object, and the pointee may be an incomplete type here
        template <typename P>
        consteval bool CarriesPointer() {
            using Plain = std::remove_cvref_t<P>;
            if constexpr (Describable<Plain>) {
                return HoldsPointer(DescribeType<Plain>());
            } else {
                return false;
            }
        }

        template <typename R>
        concept SavableResult = std::is_void_v<R> || (Describable<std::remove_cvref_t<R>> && Ser::HasDataAccessor<std::remove_cvref_t<R>>);

        /// Whether a call by name can make and read an argument of parameter type @p P
        template <typename P>
        consteval bool IsTakenParam() {
            return LoadableParam<P> && !CarriesPointer<P>();
        }

        /// Whether @p P has the shape of an out list: a non-const lvalue reference to a list that can be made and written
        template <typename P>
        consteval bool IsOutListShape() {
            if constexpr (std::is_lvalue_reference_v<P> && !std::is_const_v<std::remove_reference_t<P>> && IsListType<std::remove_reference_t<P>>) {
                return IsTakenParam<std::remove_reference_t<P>>();
            } else {
                return false;
            }
        }

        /// Whether the last parameter is an out list, the method's result: the method returns nothing and every parameter before it is taken
        template <typename R, typename... A>
        consteval bool HasOutList() {
            if constexpr (std::is_void_v<R> && sizeof...(A) > 0) {
                const Array<bool, sizeof...(A)> taken = {{IsTakenParam<A>()...}};
                const Array<bool, sizeof...(A)> out = {{IsOutListShape<A>()...}};
                for (size_t i = 0; i + 1 < sizeof...(A); ++i) {
                    if (!taken[i]) {
                        return false;
                    }
                }
                return out[sizeof...(A) - 1];
            } else {
                return false;
            }
        }

        /// What a method's declaration tells the registry; @p Const is the `const` of the member function
        template <bool Const, typename R, typename... A>
        struct MethodSignatureOf {
            using Result = R;
            static constexpr bool kConst = Const;
            static constexpr bool kOutList = HasOutList<R, A...>();
            /// The parameters a caller passes: all of them but an out list
            static constexpr size_t kParamCount = sizeof...(A) - (kOutList ? 1 : 0);
            static constexpr bool kCallable = kOutList || ((IsTakenParam<A>() && ...) && SavableResult<R> && !CarriesPointer<R>());
            template <size_t I>
            using Param = std::tuple_element_t<I, Tuple<A...>>;
        };

        template <typename Info>
        struct MethodSignature;

        template <typename C, typename R, typename... A>
        struct MethodSignature<MethodInfo<C, R, A...>> : MethodSignatureOf<false, R, A...> {};

        template <typename C, typename R, typename... A>
        struct MethodSignature<ConstMethodInfo<C, R, A...>> : MethodSignatureOf<true, R, A...> {};

        /// The @p index-th name of the comma separated @p names; empty when there is none
        constexpr StringView ParamNameAt(StringView names, size_t index) {
            size_t start = 0;
            size_t current = 0;
            for (size_t i = 0; i <= names.size(); ++i) {
                if (i == names.size() || names[i] == ',') {
                    if (current == index) {
                        return names.substr(start, i - start);
                    }
                    ++current;
                    start = i + 1;
                }
            }
            return {};
        }

        /// `arg<Index>`, in static storage
        template <size_t Index>
        struct GeneratedArgName {
            static constexpr StringView kPrefix = "arg";
            static constexpr size_t kDigits = [] {
                size_t digits = 1;
                for (size_t rest = Index; rest >= 10; rest /= 10) {
                    ++digits;
                }
                return digits;
            }();
            static constexpr size_t kLength = kPrefix.size() + kDigits;
            static constexpr Array<char, kLength + 1> kText = [] {
                Array<char, kLength + 1> text{};
                for (size_t i = 0; i < kPrefix.size(); ++i) {
                    text.data()[i] = kPrefix[i];
                }
                size_t rest = Index;
                for (size_t position = kLength; position > kPrefix.size(); --position) {
                    text.data()[position - 1] = static_cast<char>('0' + rest % 10);
                    rest /= 10;
                }
                return text;
            }();
            static constexpr StringView kView{kText.data(), kLength};
        };

        template <size_t Index>
        constexpr StringView ParamName(StringView names) {
            const StringView named = ParamNameAt(names, Index);
            return named.empty() ? GeneratedArgName<Index>::kView : named;
        }

        /// Whether a `T` can be copied, looked at through containers: a container declares a copy constructor whatever its elements are, so asking it alone ends in a compile error
        template <typename T>
        consteval bool CopiesDeeply() {
            if constexpr (!std::is_convertible_v<const T&, T>) {
                return false;
            } else if constexpr (IsListType<T>) {
                return CopiesDeeply<typename ListTraits<T>::Element>();
            } else if constexpr (IsMapType<T>) {
                return CopiesDeeply<typename MapTraits<T>::Key>() && CopiesDeeply<typename MapTraits<T>::Value>();
            } else if constexpr (IsOptionalType<T>) {
                return CopiesDeeply<typename OptionalTraits<T>::Value>();
            } else if constexpr (IsPairType<T>) {
                return CopiesDeeply<typename PairTraits<T>::First>() && CopiesDeeply<typename PairTraits<T>::Second>();
            } else {
                return true;
            }
        }

        /// Whether a parameter of type @p P takes a `const` lvalue of its value type
        template <typename P>
        consteval bool PassableFromConst() {
            if constexpr (std::is_reference_v<P>) {
                return std::is_convertible_v<const std::remove_cvref_t<P>&, P>;
            } else {
                return CopiesDeeply<P>();
            }
        }

        template <typename Signature, size_t... Is>
        consteval bool TakesValues(std::index_sequence<Is...> /*indices*/) {
            if constexpr (Signature::kCallable && !Signature::kOutList) {
                return (PassableFromConst<typename Signature::template Param<Is>>() && ...);
            } else {
                return false;
            }
        }

        template <typename Signature, size_t... Is>
        constexpr Array<ParamDesc, sizeof...(Is)> BuildParams(StringView names, std::index_sequence<Is...> /*indices*/) {
            if constexpr (sizeof...(Is) == 0) {
                return {};
            } else {
                return {{ParamDesc{ParamName<Is>(names), &DescribeSignatureType<typename Signature::template Param<Is>>()}...}};
            }
        }

        template <typename T, size_t I>
        struct MethodTable {
            using Info = std::remove_cvref_t<std::tuple_element_t<I, std::remove_cvref_t<decltype(ReflectionTraits<T>::methods)>>>;
            using Signature = MethodSignature<Info>;
            static constexpr Array<ParamDesc, Signature::kParamCount> kParams =
                BuildParams<Signature>(std::get<I>(ReflectionTraits<T>::methods).paramNames, std::make_index_sequence<Signature::kParamCount>{});
        };

        /// The key under which `MethodDesc::invoke` writes the result
        inline constexpr StringView kMethodResultKey = "result";

        /// A list whose buffer may outlive a call. An arena list is bound to memory that goes back at the end of a frame
        template <typename List>
        concept KeepsBuffer = requires(List & list) {
            typename List::allocator_type;
            list.clear();
        }
        &&!std::is_same_v<typename List::allocator_type, ArenaAllocator>;

        /// The value of one argument of one call by name
        template <typename V>
        struct LocalArgument {
            V value{};

            V& Get() {
                return value;
            }
        };

        /**
         * @brief A list argument that keeps its buffer between the calls of a method: one list per parameter @p J of method @p I of @p T and per thread
         *
         * A call made while the list is in use (the method calls itself) takes a list of its own. The list is cleared when the call ends, so
         * no element, and no link in one, outlives it.
         */
        template <typename T, size_t I, size_t J, typename List>
        class KeptArgument {
        public:
            KeptArgument() : _kept(InUse() ? nullptr : &Storage()) {
                if (_kept != nullptr) {
                    InUse() = true;
                }
            }

            ~KeptArgument() {
                if (_kept != nullptr) {
                    _kept->clear();
                    InUse() = false;
                }
            }

            KeptArgument(const KeptArgument&) = delete;
            KeptArgument& operator=(const KeptArgument&) = delete;

            List& Get() {
                return _kept != nullptr ? *_kept : _own;
            }

        private:
            static List& Storage() {
                static thread_local List list;
                return list;
            }

            static bool& InUse() {
                static thread_local bool inUse = false;
                return inUse;
            }

            List* _kept;
            List _own;
        };

        /// How a call by name holds the argument of parameter type @p P. Only a list taken by reference keeps its buffer: by value or by
        /// `&&` the method takes the buffer away
        template <typename T, size_t I, size_t J, typename P>
        using ArgumentOf =
            std::conditional_t<std::is_lvalue_reference_v<P> && KeepsBuffer<std::remove_cvref_t<P>>, KeptArgument<T, I, J, std::remove_cvref_t<P>>, LocalArgument<std::remove_cvref_t<P>>>;

        /// A missing key is the error of its argument, but an `Optional` parameter may be left out
        template <typename V>
        void LoadArgument(IDeserializer& args, StringView name, V& value) {
            if (!args.HasKey(name)) {
                if constexpr (!Ser::Detail::IsOptionalType<V>::value) {
                    args.ReportError(name, "Argument is missing");
                }
                return;
            }
            const bool read = Ser::Load(args, value, name);
            // A reader with no links reads nothing and says nothing: the method must not run with a null that nobody gave it
            if constexpr (HoldsLinks<V>() && !IsListType<V>) {
                if (!read && !args.HasErrors()) {
                    args.ReportError(name, "The reader of this call carries no link");
                }
            }
        }

        template <typename T, size_t I, size_t... Js>
        bool InvokeThunk(void* object, IDeserializer& args, ISerializer& result, std::index_sequence<Js...> /*indices*/) {
            using Table = MethodTable<T, I>;
            using Signature = typename Table::Signature;
            using Result = typename Signature::Result;
            // Static: the lambda below uses it, and cl does not capture a local constant there (C2326)
            static constexpr auto ptr = std::get<I>(ReflectionTraits<T>::methods).ptr;

            Tuple<ArgumentOf<T, I, Js, typename Signature::template Param<Js>>...> arguments;
            (LoadArgument(args, Table::kParams[Js].name, std::get<Js>(arguments).Get()), ...);
            args.FinishLoad();
            if (args.HasErrors()) {
                return false;
            }

            T& self = *static_cast<T*>(object);
            const auto call = [&](auto&... out) -> decltype(auto) { return (self.*ptr)(std::forward<typename Signature::template Param<Js>>(std::get<Js>(arguments).Get())..., out...); };
            if constexpr (Signature::kOutList) {
                using Out = typename Signature::template Param<sizeof...(Js)>;
                ArgumentOf<T, I, sizeof...(Js), Out> out;
                call(out.Get());
                Ser::DataAccessor<std::remove_reference_t<Out>>::Save(result, out.Get(), kMethodResultKey);
            } else if constexpr (std::is_void_v<Result>) {
                call();
            } else {
                Ser::DataAccessor<std::remove_cvref_t<Result>>::Save(result, call(), kMethodResultKey);
            }
            return true;
        }

        template <typename T, size_t I>
        bool InvokeMethodDescThunk(void* object, IDeserializer& args, ISerializer& result) {
            return InvokeThunk<T, I>(object, args, result, std::make_index_sequence<MethodTable<T, I>::Signature::kParamCount>{});
        }

        template <typename T, size_t I, size_t... Js>
        void InvokeValuesThunk(void* object, [[maybe_unused]] const void* const* arguments, std::index_sequence<Js...> /*indices*/) {
            using Signature = typename MethodTable<T, I>::Signature;
            // Static for the same reason as in `InvokeThunk`
            static constexpr auto ptr = std::get<I>(ReflectionTraits<T>::methods).ptr;
            static_cast<void>((static_cast<T*>(object)->*ptr)(*static_cast<const std::remove_cvref_t<typename Signature::template Param<Js>>*>(arguments[Js])...));
        }

        template <typename T, size_t I>
        void InvokeMethodValuesThunk(void* object, const void* const* arguments) {
            InvokeValuesThunk<T, I>(object, arguments, std::make_index_sequence<MethodTable<T, I>::Signature::kParamCount>{});
        }

        template <typename T, size_t I>
        MethodDesc MakeMethodDesc() {
            using Table = MethodTable<T, I>;
            MethodDesc desc;
            desc.name = std::get<I>(ReflectionTraits<T>::methods).name;
            desc.isConst = Table::Signature::kConst;
            desc.callable = Table::Signature::kCallable;
            desc.params = Span<const ParamDesc>(Table::kParams.data(), Table::kParams.size());
            if constexpr (Table::Signature::kOutList) {
                desc.result = &DescribeSignatureType<typename Table::Signature::template Param<Table::Signature::kParamCount>>();
            } else {
                desc.result = &DescribeSignatureType<typename Table::Signature::Result>();
            }
            if constexpr (Table::Signature::kCallable) {
                desc.invoke = &InvokeMethodDescThunk<T, I>;
            }
            if constexpr (TakesValues<typename Table::Signature>(std::make_index_sequence<Table::Signature::kParamCount>{})) {
                desc.invokeValues = &InvokeMethodValuesThunk<T, I>;
            }
            return desc;
        }

        /// What a `BE_EVENT_FIELD` member needs of its payload: a reflected type (a complete one with generated meta)
        template <typename P>
        concept ReflectedPayload = requires {
            {P::GetStaticTypeMeta().typeHash}->std::convertible_to<uint64_t>;
        };

        template <typename T, size_t I>
        ObjectEventChannel* EventFieldChannel(void* object) {
            constexpr auto ptr = std::get<I>(ReflectionTraits<T>::eventFields).ptr;
            return &(static_cast<T*>(object)->*ptr).Channel();
        }

        template <typename P>
        bool EmitEventPayloadFrom(ObjectEventChannel& channel, const TypeInfo& payloadInfo, IDeserializer& fields) {
            P payload{};
            if (payloadInfo.deserialize != nullptr) {
                payloadInfo.deserialize(std::addressof(payload), fields);
            }
            if (!FinishEventLoad(fields)) {
                return false;
            }
            channel.Publish(std::addressof(payload));
            return true;
        }

        template <typename T, size_t I>
        EventFieldDesc MakeEventFieldDesc() {
            constexpr auto info = std::get<I>(ReflectionTraits<T>::eventFields);
            using Member = typename MemberPointerTraits<std::remove_cv_t<decltype(info.ptr)>>::Member;
            static_assert(IsObjectEvent<Member>::value, "BE_EVENT_FIELD goes on a member of type ObjectEvent<Payload> (Reflection/ObjectEvent.h)");
            using Payload = typename Member::Payload;
            static_assert(ReflectedPayload<Payload>, "The payload of a BE_EVENT_FIELD member must be a complete reflected type (BE_EVENT or BE_CLASS)");

            EventFieldDesc desc;
            desc.name = info.name;
            desc.payload = Payload::GetStaticTypeMeta().typeHash;
            desc.channel = &EventFieldChannel<T, I>;
            if constexpr (std::is_default_constructible_v<Payload>) {
                desc.emitFrom = &EmitEventPayloadFrom<Payload>;
            }
            desc.clientEmit = ClientEmittable<Payload>;
            return desc;
        }

        template <typename T>
        OwnedObject CreateObject() {
            return OwnedObject::Adopt(New<T>());
        }

        template <typename T>
        constexpr size_t FieldCountOf() {
            return std::tuple_size_v<std::remove_cvref_t<decltype(ReflectionTraits<T>::fields)>>;
        }

        template <typename T>
        constexpr size_t MethodCountOf() {
            if constexpr (HasMethodReflection<T>) {
                return std::tuple_size_v<std::remove_cvref_t<decltype(ReflectionTraits<T>::methods)>>;
            } else {
                return 0;
            }
        }

        template <typename T>
        constexpr size_t EventFieldCountOf() {
            if constexpr (HasEventFields<T>) {
                return std::tuple_size_v<std::remove_cvref_t<decltype(ReflectionTraits<T>::eventFields)>>;
            } else {
                return 0;
            }
        }

        template <typename T>
        concept HasAcceptPropertyVisitor = requires(T & object, IPropertyVisitor& visitor) {
            {object.AcceptPropertyVisitor(visitor)}->std::convertible_to<bool>;
        };

        /// The fields, the methods and the `TypeInfo` of one type, built in place once (the `TypeInfo` spans point into the arrays)
        template <typename T, typename Parent, typename FactoryBase>
        struct TypeStorage {
            static constexpr size_t kFieldCount = FieldCountOf<T>();
            static constexpr size_t kMethodCount = MethodCountOf<T>();
            static constexpr size_t kEventFieldCount = EventFieldCountOf<T>();

            Array<FieldDesc, kFieldCount> fields{};
            Array<MethodDesc, kMethodCount> methods{};
            Array<EventFieldDesc, kEventFieldCount> eventFields{};
            TypeInfo info;

            TypeStorage() {
                FillFields(std::make_index_sequence<kFieldCount>{});
                FillMethods(std::make_index_sequence<kMethodCount>{});
                FillEventFields(std::make_index_sequence<kEventFieldCount>{});
                info.meta = T::GetStaticTypeMeta();
                info.isAbstract = std::is_abstract_v<T>;
                info.fields = Span<const FieldDesc>(fields.data(), fields.size());
                info.methods = Span<const MethodDesc>(methods.data(), methods.size());
                info.eventFields = Span<const EventFieldDesc>(eventFields.data(), eventFields.size());

                if constexpr (!std::is_void_v<Parent>) {
                    static_assert(std::is_base_of_v<Parent, T>, "The parent of a reflected type must be one of its bases");
                    info.parentHash = Parent::GetStaticTypeMeta().typeHash;
                    info.parentOffset = SubobjectOffset<T>([](const T* object) { return static_cast<const void*>(static_cast<const Parent*>(object)); });
                }
                if constexpr (HasAcceptPropertyVisitor<T>) {
                    info.acceptVisitor = [](void* object, IPropertyVisitor& visitor) -> bool { return static_cast<T*>(object)->AcceptPropertyVisitor(visitor); };
                }
                // The generator declares `Serialize` / `Deserialize` of a fieldless `BE_EVENT` and never defines them, so naming them would not link
                constexpr bool kDefinesSerialize = kFieldCount > 0 || HasAcceptPropertyVisitor<T>;
                if constexpr (kDefinesSerialize && requires(const T& object, ISerializer& serializer) { object.Serialize(serializer); }) {
                    info.serialize = [](const void* object, ISerializer& serializer) { static_cast<const T*>(object)->Serialize(serializer); };
                }
                if constexpr (kDefinesSerialize && requires(T & object, IDeserializer & deserializer) { object.Deserialize(deserializer); }) {
                    info.deserialize = [](void* object, IDeserializer& deserializer) { static_cast<T*>(object)->Deserialize(deserializer); };
                }
                if constexpr (DispatchableEvent<T>) {
                    constexpr bool kLoadsFields = kDefinesSerialize && requires(T & object, IDeserializer & deserializer) {
                        object.Deserialize(deserializer);
                    };
                    info.events = &EventOps::Of<T, kLoadsFields>();
                }
                if constexpr (!std::is_void_v<FactoryBase>) {
                    info.factoryBase = FactoryBase::GetStaticTypeMeta().typeHash;
                    if constexpr (!std::is_abstract_v<T>) {
                        info.create = &CreateObject<T>;
                    }
                }
            }

            TypeStorage(const TypeStorage&) = delete;
            TypeStorage& operator=(const TypeStorage&) = delete;

        private:
            template <size_t... Is>
            void FillFields(std::index_sequence<Is...> /*indices*/) {
                ((fields.data()[Is] = MakeFieldDesc<T, Is>()), ...);
            }

            template <size_t... Is>
            void FillMethods(std::index_sequence<Is...> /*indices*/) {
                ((methods.data()[Is] = MakeMethodDesc<T, Is>()), ...);
            }

            template <size_t... Is>
            void FillEventFields(std::index_sequence<Is...> /*indices*/) {
                ((eventFields.data()[Is] = MakeEventFieldDesc<T, Is>()), ...);
            }
        };

    }  // namespace Detail

    /**
     * @brief The `TypeInfo` of a reflected type, built at the first call (the generated registration block calls it from a static initializer)
     *
     * @tparam Parent the reflected parent the generator wrote (`ReflectionTraits<T>::Parent`), `void` for none; naming it by hand gives
     *         a second `TypeInfo` of the same type, so only a test does
     * @tparam FactoryBase the base of the `AbstractFactory` the type registers in, `void` for none: it gives `create` (when the type is
     *         not abstract) and `factoryBase`
     *
     * Needs the generated traits of @p T, so it is called where the type's `.gen.hpp` is included. Allocates nothing.
     */
    template <typename T, typename Parent = ReflectedParentOf<T>, typename FactoryBase = void>
    const TypeInfo& MakeTypeInfo() {
        static const Detail::TypeStorage<T, Parent, FactoryBase> storage;
        return storage.info;
    }

}  // namespace BECore
