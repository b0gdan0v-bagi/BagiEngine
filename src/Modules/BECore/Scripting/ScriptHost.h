#pragma once

#include <BECore/Control/ControlRoots.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/CompiledPath.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scripting/IScriptLinks.h>
#include <BECore/Scripting/IScriptObject.h>
#include <BECore/Scripting/IScriptValues.h>
#include <BECore/Scripting/ScriptMethodShape.h>
#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/EventsByName.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class ISerializer;
    struct UIColor;

    CORE_ENUM(ScriptSlotKind, uint8_t, Free, Root, Attached, Followed, Child)

    /**
     * @brief Reflected objects as a script language sees them: handles, properties and, per value, a `ScriptValue`
     *
     * It knows no language: a binding turns its own values into `ScriptValue` and back and needs no reflection code. Everything a
     * script gives (a name, a path, a value, a handle) is data: a refusal is a `ScriptError`, never an assert, and no lookup
     * interns. Synchronous, on the main thread.
     *
     * The roots and the registry are borrowed and must outlive the host. What a script reaches by a name is what a client of the
     * control API reaches, with the root's `allowInterning`; the texts its writes and calls add to the `PoolString` pool are
     * further bounded, since a script makes them without end.
     */
    class ScriptHost final {
    public:
        /// Properties `ResolveProperty` keeps: a script makes path texts without end (`items[0]`, `items[1]`, ...)
        static constexpr size_t kMaxCachedProperties = 4096;
        /// The pool bytes of the new texts one host interns, past which a write or a call is `limit_exceeded`
        static constexpr size_t kMaxInternedBytes = size_t{1024} * 1024;

        explicit ScriptHost(const ControlRoots& roots, const TypeRegistry& registry = TypeRegistry::GetInstance(), size_t internBytes = kMaxInternedBytes)
            : _roots(roots), _registry(registry), _internBudget{internBytes} {}

        ScriptHost(const ScriptHost&) = delete;
        ScriptHost& operator=(const ScriptHost&) = delete;

        /// A handle that follows the root @p name: every access takes the object the root has then. The same name, the same handle
        [[nodiscard]] std::expected<ScriptHandle, ScriptError> Root(StringView name);

        /// A handle of an object whose lifetime the caller owns: it must `Detach` before the object dies
        [[nodiscard]] std::expected<ScriptHandle, ScriptError> Attach(TypedRef object, bool allowInterning);

        /// `Attach` whose writes intern no new name
        [[nodiscard]] std::expected<ScriptHandle, ScriptError> Attach(TypedRef object) {
            return Attach(object, false);
        }

        /**
         * @brief A handle of an object that may die while the handle lives, and whose owner hears of each write through it
         *
         * While `object->Resolve()` is empty every use of the handle and of its children is `stale_handle`. Each call makes a new
         * handle; `Detach` ends it and drops the reference.
         */
        [[nodiscard]] std::expected<ScriptHandle, ScriptError> Follow(IntrusivePtr<IScriptObject> object, bool allowInterning = false);

        /// Ends @p handle and the handles of the objects under it: every later use of them is `stale_handle`
        std::expected<void, ScriptError> Detach(ScriptHandle handle);

        /**
         * @brief A handle of an object held by value under @p parent (what `ResolveObject` reaches); an empty @p path is @p parent
         *
         * The same pair gives the same handle. The `readonly` and `hidden` of every field passed, and `const`, hold for every access
         * through it.
         */
        [[nodiscard]] std::expected<ScriptHandle, ScriptError> Child(ScriptHandle parent, StringView path);

        /// The type of the object of @p handle now
        [[nodiscard]] std::expected<const TypeInfo*, ScriptError> TypeOf(ScriptHandle handle);

        /// The registry the types of the objects are in
        [[nodiscard]] const TypeRegistry& Registry() const {
            return _registry;
        }

        /**
         * @brief The property @p path of @p type, for `Get` and `Set` with no path lookup; the object may be of a derived type
         *
         * `not_found` also for a member of a value (`position.x` of a `Vec2`): such a member is reached by the path forms only.
         * `too_many_paths` when the host holds its limit of them.
         */
        [[nodiscard]] std::expected<ScriptPropertyId, ScriptError> ResolveProperty(const TypeInfo& type, StringView path);

        /// The math value a whole write of @p path takes, so that a binding knows what to make of its own value; none for any other path
        [[nodiscard]] Optional<MathType> MathTypeAt(const TypeInfo& type, StringView path);

        /**
         * @brief Reads a property; an object held by value is its `Child` handle
         *
         * A number, a bool, a math value and a text are their value, an enum its name, a UI colour a `ScriptColor`. A list, a map or a pointer is `not_a_value`.
         */
        [[nodiscard]] std::expected<ScriptValue, ScriptError> Get(ScriptHandle handle, ScriptPropertyId property);
        [[nodiscard]] std::expected<ScriptValue, ScriptError> Get(ScriptHandle handle, StringView path);

        /**
         * @brief Writes a property with the rules of `SetProperty`; a refused write changes nothing
         *
         * A math value is written whole, to a field held by value only (a `Quat` field also takes a turn in degrees: a number about Z or a `Vec3` of angles); a UI colour takes a colour text or a
         * `ScriptColor` at any path. A handle and `monostate` are `unsupported_type`. A new text for a `PoolString` past what the host may intern is `limit_exceeded`, as such an argument of `Call`
         * is.
         */
        [[nodiscard]] std::expected<void, ScriptError> Set(ScriptHandle handle, ScriptPropertyId property, const ScriptValue& value);
        [[nodiscard]] std::expected<void, ScriptError> Set(ScriptHandle handle, StringView path, const ScriptValue& value);

        /**
         * @brief Calls a `BE_FUNCTION` method, parameter `i` taking `arguments[i]`; the result, `monostate` for none
         *
         * A parameter or a result is a bool, a number, a text, an enum by name, a math value, a `NodeId`, a link to a node or a component,
         * a struct or a list of these, or an `Optional` of one; a method with another anywhere in its types is `unsupported_type`, and so is
         * one that needs a thing this call was not given: @p values for a struct or list parameter, @p result for such a result, the links of
         * the host for a link. A struct or list argument is a `ScriptTable`, a node a `NodeId`, a component its `ScriptHandle`. A struct or
         * list result is written to @p result under the key `result` and the call gives `monostate`; a node or component result is a `NodeId`
         * or a `ScriptHandle`. An `Optional` parameter may be left out or be `monostate`. A refused call does not run the method. The method
         * may call back into the host.
         */
        [[nodiscard]] std::expected<ScriptValue, ScriptError> Call(ScriptHandle handle, StringView method, Span<const ScriptValue> arguments, IScriptValues* values, ISerializer* result);

        /// `Call` of a method that takes and gives no struct and no list
        [[nodiscard]] std::expected<ScriptValue, ScriptError> Call(ScriptHandle handle, StringView method, Span<const ScriptValue> arguments) {
            return Call(handle, method, arguments, nullptr, nullptr);
        }

        /**
         * @brief Subscribes @p handler in @p subscriptions to the event member @p event of the object of @p handle
         *
         * As `EventSubscriptions::Subscribe` of an object, with its codes: the subscription follows the object's member and ends
         * with the object, not with the handle. A `hidden` handle is `hidden`.
         */
        [[nodiscard]] std::expected<void, ScriptError> Subscribe(ScriptHandle handle, StringView event, EventSubscriptions& subscriptions, EventSubscriptions::Handler handler);

        /// @p text, a name a script gave, as a `PoolString` under the budget of the texts its writes intern: `limit_exceeded` past it, nothing interned
        [[nodiscard]] std::expected<PoolString, ScriptError> InternName(StringView text);

        /// Replaces what is left of that budget. For tests
        void SetInternBytes(size_t bytes) {
            _internBudget.bytes = bytes;
        }

        /// What a link of a call is found in and handed out by; borrowed, null for a host whose calls carry none
        void SetLinks(IScriptLinks* links) {
            _links = links;
        }

    private:
        /// It reads through the registry, the intern budget, the links and the handles of the host
        friend class ScriptArgumentReader;

        /// What is asked of a method once, since the answer allocates
        struct MethodFacts {
            ScriptMethodShape shape;
            /// `MethodInterns`
            bool interns = false;
        };

        struct Slot {
            ScriptSlotKind kind = ScriptSlotKind::Free;
            /// The handles of this slot that are alive have this number; it moves on when the slot is released
            uint32_t generation = 1;
            /// Root: the name of the root. Child: the path from the parent's object
            String name;
            /// Attached: the object
            TypedRef object;
            /// Followed: what gives the object
            IntrusivePtr<IScriptObject> followed;
            bool allowInterning = false;
            /// Child: the slot of the parent
            uint32_t parent = 0;
            /// The child slots, which die with this one
            Vector<uint32_t> children;
            // Child: where the path led in an object of `parentType`, found again when the parent's object is of another type
            const TypeInfo* parentType = nullptr;
            const TypeInfo* type = nullptr;
            size_t offset = 0;
            bool readOnly = false;
            bool hidden = false;
        };

        /// The object of a handle now, and what the way to it says about writing
        struct Target {
            TypedRef object;
            bool readOnly = false;
            bool hidden = false;
            bool allowInterning = false;
            /// Set for a followed object and what is under it: held for the access, told of a write
            IntrusivePtr<IScriptObject> followed;
            /// The followed object's own field the way goes through; empty at the object itself
            StringView followedField;
        };

        struct CachedProperty {
            String path;
            CompiledPath compiled;
            /// An access found a UI colour behind the path's rest, so the next one asks for a colour before anything else
            bool endsAtColor = false;
        };

        [[nodiscard]] bool IsAlive(ScriptHandle handle) const;
        [[nodiscard]] ScriptHandle HandleOf(uint32_t index) const;
        uint32_t AllocateSlot();
        void Release(uint32_t index);

        std::expected<Target, ScriptError> Resolve(ScriptHandle handle);
        std::expected<Target, ScriptError> ResolveChildSlot(uint32_t index);

        [[nodiscard]] Optional<uint32_t> FindProperty(const TypeInfo& type, StringView path) const;
        uint32_t KeepProperty(const TypeInfo& type, StringView path, CompiledPath compiled);
        /// The compiled form of @p path: the cached one, a new cached one, or @p local when the cache is full. Null when the path does not compile
        CachedProperty* Compiled(const TypeInfo& type, StringView path, CachedProperty& local);

        std::expected<ScriptValue, ScriptError> GetValue(ScriptHandle handle, const Target& target, CachedProperty& property);
        std::expected<void, ScriptError> SetValue(const Target& target, CachedProperty& property, const ScriptValue& value);
        /// Tells the followed object of @p target, when it has one, of a write of @p path
        static void NotifyWritten(const Target& target, StringView path);
        /// A copy: the method that is called may call back into the host and add to the map
        MethodFacts FactsOf(const MethodDesc& method);
        /// The component behind @p handle, for an argument; @p writes for a pointee that is not `const`
        std::expected<IComponent*, ScriptError> ComponentOf(ScriptHandle handle, bool writes);
        /// What a by-name read of @p path of @p object gave, as a value: a text moves into the scratch, and a read refused because a UI colour stands there takes the colour whole
        std::expected<ScriptValue, ScriptError> FromRead(TypedRef object, StringView path, std::expected<PropertyValue, PropertyError> read);
        /// Writes @p value, a colour text or a `ScriptColor`, into @p color; a refused one changes nothing and interns nothing
        std::expected<void, ScriptError> WriteColor(bool allowInterning, StringView path, UIColor& color, const ScriptValue& value);
        /// `WriteColor` of the colour that stands at @p path of @p object, under the checks of a by-name write; tells the followed object of @p target
        std::expected<void, ScriptError> WriteColorAt(const Target& target, TypedRef object, StringView path, const ScriptValue& value);

        const ControlRoots& _roots;
        const TypeRegistry& _registry;

        Vector<Slot> _slots;
        Vector<uint32_t> _freeSlots;
        Map<String, uint32_t> _rootSlots;

        /// By id. Held by pointer: a property in use stays where it is while others are added
        Vector<UniquePtr<CachedProperty>> _properties;
        HashMap<const TypeInfo*, Map<String, uint32_t>> _propertyIds;

        HashMap<const MethodDesc*, MethodFacts> _methods;
        InternBudget _internBudget;
        IScriptLinks* _links = nullptr;

        /// The text of the last value that had to be made
        String _scratch;
    };

}  // namespace BECore
