#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Types/Types.h>
#include <BECore/Values/Context.h>
#include <BECore/Values/Effects/EffectProgram.h>
#include <BECore/Values/Value.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    struct BindingsDocument;

    /// The most parameters a method that a binding calls has, so the arguments of a call fit on the stack
    inline constexpr size_t kMaxBindingArguments = 8;

    /// An object a binding names: the one that starts `offset` bytes into the object of `level`, which holds it by value
    struct BindingObject {
        LevelIndex level = 0;
        uint32_t offset = 0;
        /// The type that declares the method or the event member asked of the object: the address is that of an object of this type
        const TypeInfo* type = nullptr;
    };

    /// An event that bindings answer
    struct BindingSource {
        /// What a delivery carries: the type of a global event, or of the payload of an event member. The level `event` has this type
        const TypeInfo* event = nullptr;
        /// The event member of `object`; null for a global event
        const EventFieldDesc* member = nullptr;
        /// Means something only with a `member`
        BindingObject object;
    };

    /// One argument of a call
    struct BindingArgument {
        /// Set for a parameter of a type that no program computes: the address of this field is the argument
        Optional<SlotRef> field;
        /// Computes the argument of every other parameter
        EffectOperand value;
    };

    /// A method of an object and what it is called with
    struct BindingCall {
        BindingObject target;
        const MethodDesc* method = nullptr;
        /// One per parameter, in order
        FixedVector<BindingArgument, kMaxBindingArguments> arguments;
        /// The levels of the target and of what the arguments read, the level `event` included
        LevelMask reads = 0;
    };

    struct LinkedBinding {
        /// How a message names it: `binding 'id' (#n)`, or `binding #n` without an id
        String name;
        PoolString id;
        /// The position in `LinkedBindings::sources`
        size_t source = 0;
        Value<bool> when = true;
        BindingCall call;
    };

    /// A call a state makes when it is entered or left
    struct LinkedAction {
        /// How a message names it: `machine 'm', state 's', enter action #n`
        String name;
        Value<bool> when = true;
        BindingCall call;
    };

    struct LinkedTransition {
        /// How a message names it: `machine 'm', state 's', transition #n`
        String name;
        /// The position in `LinkedBindings::sources` of the event that offers it; none for a transition that an update looks at
        Optional<size_t> source;
        Value<bool> when = true;
        /// The position in `LinkedMachine::states` of the state it leads to
        size_t target = 0;
    };

    struct LinkedState {
        PoolString id;
        Vector<LinkedAction> enter;
        Vector<LinkedAction> exit;
        /// In document order
        Vector<LinkedTransition> transitions;
    };

    struct LinkedMachine {
        PoolString id;
        /// How a message names it: `machine 'm'`
        String name;
        Vector<LinkedState> states;
        /// The position in `states`
        size_t initial = 0;
        /// The levels its actions and transitions read or call, the level `event` not included: the machine starts when each of them holds an object
        LevelMask reads = 0;
    };

    /**
     * @brief A bindings document with every name resolved: nothing of it is looked up or parsed when an event arrives
     *
     * Made by `LinkBindings` and shared as `IntrusivePtr<const LinkedBindings>`. A level, an offset and a slot are those of `levels`; the level `event` is the one that follows its last,
     * so one `Context` serves every binding.
     */
    struct LinkedBindings : RefCounted {
        /// What the document was linked as: how the messages of a run name it
        String documentName;
        /// The levels the document declares
        ContextDecl levels;
        /// Each distinct event once, in the order the bindings and then the machines first name it
        Vector<BindingSource> sources;
        /// In document order
        Vector<LinkedBinding> bindings;
        /// In document order
        Vector<LinkedMachine> machines;

        [[nodiscard]] LevelIndex EventLevel() const {
            return static_cast<LevelIndex>(levels.Size());
        }
    };

    /**
     * @brief Resolves every name of @p document against the type registry and compiles its formulas
     *
     * A refusal carries one message per problem, `Bindings '<documentName>': <where>: <what>`, and nothing of the document is linked. The named formulas are read as they are: a mistake in one
     * that no binding reads is found by the load of the document (`ReadBindings`). It allocates and may add programs to the pool: call it when content loads.
     */
    [[nodiscard]] std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> LinkBindings(const BindingsDocument& document, StringView documentName);

}  // namespace BECore
