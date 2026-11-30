#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Events/ConfigEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/ConfigEditor/ConfigDocumentSession.h>
#include <expected>

namespace BECore {

    class ConfigManager;

    /**
     * @brief The sessions of the configs being edited, at most one per config, so every editor of a config shares its edits and steps
     *
     * A session lives while it is the selected one (the panel shows it), while it is held, or while it has unsaved edits; the selection leaving a clean
     * one that nobody holds drops it. The edits hold node handles into a config's DOM, so the store listens to `ConfigChangedEvent` and drops the edits
     * of the changed config's session, selected or not; a session's own Save and Reload keep theirs. A pointer to a session is good until the next
     * `Select`, change of a config or `UseConfigManager`; a held session lives as long as the store keeps its manager.
     */
    class ConfigDocumentStore : public SubscriptionHolder {
    public:
        ConfigDocumentStore() = default;

        /// Starts to listen to the changes of the configs; once, ahead of the first session
        void Initialize();

        /// Works on @p manager instead of CoreManager's (a test over a config folder of its own); null goes back. Drops every session and the selection
        void UseConfigManager(ConfigManager* manager);

        [[nodiscard]] ConfigManager& GetConfigManager() const;

        /// Makes the config @p name the selected one, opening its session when there is none; an empty name selects nothing. Ends the "changed on disk" notice
        void Select(PoolString name);

        [[nodiscard]] PoolString GetSelectedName() const {
            return _selected;
        }

        /// Null while nothing is selected
        [[nodiscard]] ConfigDocumentSession* GetSelected() const {
            return Find(_selected);
        }

        /// The session of the config @p name, opened when there is none, and kept from now on whatever the selection does
        ConfigDocumentSession& Hold(PoolString name);

        /// `Hold` for a config that opens as objects; one edited as text is not held, and the error is the note of its session
        [[nodiscard]] std::expected<ConfigDocumentSession*, String> HoldTyped(PoolString name);

        /// Null when the config has no session
        [[nodiscard]] ConfigDocumentSession* Find(PoolString name) const;

        /// `Find` for a held session: null for one that is not held
        [[nodiscard]] ConfigDocumentSession* FindHeld(PoolString name) const;

        /// Calls @p visit for every held session, in no order; @p visit leaves the store as it is
        void ForEachHeld(FunctionRef<void(ConfigDocumentSession&)> visit) const;

        /**
         * @brief The config @p name changed under its session: the edits are dropped and it is opened again, if it is still wanted
         *
         * A selected session that lost edits shows the "changed on disk" notice; any other logs one warning. Nothing for a config with no session.
         * @return true when unsaved edits were dropped
         */
        bool DropForChange(PoolString name);

    private:
        struct Entry {
            UniquePtr<ConfigDocumentSession> session;
            bool held = false;
        };

        Entry& FindOrOpen(PoolString name);
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);

        UnorderedPoolMap<Entry> _sessions;
        PoolString _selected;
        ConfigManager* _configManager = nullptr;  // null: CoreManager's
    };

}  // namespace BECore
