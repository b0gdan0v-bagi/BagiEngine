#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <LuauHost/LuauRef.h>
#include <LuauHost/LuauVm.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ScriptInstance;

    /// A longer name of an event is refused: the engine keeps the names of the listeners, which the memory cap does not count
    inline constexpr size_t kMaxScriptEventNameBytes = 64;

    /// The profile rows of what one script takes from another: one of each per file, whatever the names are
    CORE_ENUM(ScriptMessageRow, uint8_t, listen, call)

    /// What one `self:emit` delivers, and who sent it
    struct ScriptMessage {
        StringView name;
        StringView senderPath;
        PoolString senderNode;
        LuauArguments arguments;
    };

    /// One `self:listen` of an instance
    class ScriptListener final : public RefCountedNonAtomic {
    public:
        ScriptListener(ScriptInstance& owner, StringView event, LuauRef handler) : instance(&owner), name(event), function(std::move(handler)) {}

        /// Null once the subscription has ended
        ScriptInstance* instance;
        const String name;
        const LuauRef function;
    };

    /**
     * @brief The listeners of the script events of one scene, by name, in the order of their `self:listen`
     *
     * A listener holds a function of the VM, so the VM outlives this.
     */
    class ScriptMessages {
    public:
        [[nodiscard]] IntrusivePtr<ScriptListener> Listen(ScriptInstance& instance, StringView name, LuauRef function);

        /// Ends the subscription: nothing is delivered to it any more, by a delivery that is under way neither
        void Drop(ScriptListener& listener);

        /**
         * @brief Calls @p deliver on each listener @p name has now, in order, until it returns false
         *
         * @p deliver may add and drop listeners and deliver again: one that is added waits for the next delivery.
         */
        void Deliver(StringView name, FunctionRef<bool(const ScriptListener&)> deliver);

    private:
        HashMap<String, Vector<IntrusivePtr<ScriptListener>>> _listeners;
        /// The listeners of the deliveries under way, the innermost at the end: kept, so that a delivery allocates nothing
        Vector<IntrusivePtr<ScriptListener>> _delivering;
    };

}  // namespace BECore
