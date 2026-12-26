#pragma once

#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scripting/IScriptObject.h>
#include <BECore/Scripting/IScriptValues.h>
#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>
#include <Events/EventsByName.h>
#include <expected>

namespace BECore {

    class ISerializer;

    /**
     * @brief Reflected objects as a script language sees them: handles, properties and, per value, a `ScriptValue`
     *
     * It knows no language: a binding turns its own values into `ScriptValue` and back and needs no reflection code. Everything a
     * script gives (a name, a path, a value, a handle) is data: a refusal is a `ScriptError`, never an assert, and no lookup
     * interns. Synchronous, on the main thread.
     */
    class IScriptHost {
    public:
        virtual ~IScriptHost() = default;

        /// A handle that follows the root @p name: every access takes the object the root has then. The same name, the same handle
        [[nodiscard]] virtual std::expected<ScriptHandle, ScriptError> Root(StringView name) = 0;

        /// A handle of an object whose lifetime the caller owns: it must `Detach` before the object dies
        [[nodiscard]] virtual std::expected<ScriptHandle, ScriptError> Attach(TypedRef object, bool allowInterning) = 0;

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
        [[nodiscard]] virtual std::expected<ScriptHandle, ScriptError> Follow(IntrusivePtr<IScriptObject> object, bool allowInterning = false) = 0;

        /// Ends @p handle and the handles of the objects under it: every later use of them is `stale_handle`
        virtual std::expected<void, ScriptError> Detach(ScriptHandle handle) = 0;

        /**
         * @brief A handle of an object held by value under @p parent (what `ResolveObject` reaches); an empty @p path is @p parent
         *
         * The same pair gives the same handle. The `readonly` and `hidden` of every field passed, and `const`, hold for every access
         * through it.
         */
        [[nodiscard]] virtual std::expected<ScriptHandle, ScriptError> Child(ScriptHandle parent, StringView path) = 0;

        /// The type of the object of @p handle now
        [[nodiscard]] virtual std::expected<const TypeInfo*, ScriptError> TypeOf(ScriptHandle handle) = 0;

        /// The registry the types of the objects are in
        [[nodiscard]] virtual const TypeRegistry& Registry() const = 0;

        /**
         * @brief The property @p path of @p type, for `Get` and `Set` with no path lookup; the object may be of a derived type
         *
         * `not_found` also for a member of a value (`position.x` of a `Vec2`): such a member is reached by the path forms only.
         * `too_many_paths` when the host holds its limit of them.
         */
        [[nodiscard]] virtual std::expected<ScriptPropertyId, ScriptError> ResolveProperty(const TypeInfo& type, StringView path) = 0;

        /// The math value a whole write of @p path takes, so that a binding knows what to make of its own value; none for any other path
        [[nodiscard]] virtual Optional<MathType> MathTypeAt(const TypeInfo& type, StringView path) = 0;

        /**
         * @brief Reads a property; an object held by value is its `Child` handle
         *
         * A number, a bool, a math value and a text are their value, an enum its name, a UI colour a `ScriptColor`. A list, a map or a pointer is `not_a_value`.
         */
        [[nodiscard]] virtual std::expected<ScriptValue, ScriptError> Get(ScriptHandle handle, ScriptPropertyId property) = 0;
        [[nodiscard]] virtual std::expected<ScriptValue, ScriptError> Get(ScriptHandle handle, StringView path) = 0;

        /**
         * @brief Writes a property with the rules of `SetProperty`; a refused write changes nothing
         *
         * A math value is written whole, to a field held by value only (a `Quat` field also takes a turn in degrees: a number about Z or a `Vec3` of angles); a UI colour takes a colour text or a
         * `ScriptColor` at any path. A handle and `monostate` are `unsupported_type`. A new text for a `PoolString` past what the host may intern is `limit_exceeded`, as such an argument of `Call`
         * is.
         */
        [[nodiscard]] virtual std::expected<void, ScriptError> Set(ScriptHandle handle, ScriptPropertyId property, const ScriptValue& value) = 0;
        [[nodiscard]] virtual std::expected<void, ScriptError> Set(ScriptHandle handle, StringView path, const ScriptValue& value) = 0;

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
        [[nodiscard]] virtual std::expected<ScriptValue, ScriptError> Call(ScriptHandle handle, StringView method, Span<const ScriptValue> arguments, IScriptValues* values, ISerializer* result) = 0;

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
        [[nodiscard]] virtual std::expected<void, ScriptError> Subscribe(ScriptHandle handle, StringView event, EventSubscriptions& subscriptions, EventSubscriptions::Handler handler) = 0;

    protected:
        IScriptHost() = default;
        IScriptHost(const IScriptHost&) = default;
        IScriptHost& operator=(const IScriptHost&) = default;
        IScriptHost(IScriptHost&&) = default;
        IScriptHost& operator=(IScriptHost&&) = default;
    };

}  // namespace BECore
