#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/Singleton.h>
#include <Events/ConfigEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/ConfigEditor/ConfigDocumentSession.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class ConfigManager;
    class IUndoTarget;

    /// Where the types of the configs are registered: the program's registries, or a test's own
    struct ConfigTypeRegistries {
        const ContentCookRegistry& cookers = ContentCookRegistry::GetInstance();
        const ContentRootRegistry& roots = ContentRootRegistry::GetInstance();
        const EditableConfigRegistry& editable = EditableConfigRegistry::GetInstance();
    };

    /**
     * @brief The sessions of the configs being edited, at most one per config, so every editor of a config shares its edits and steps
     *
     * A session lives while it is the selected one, while it is held, while a window shows it, or while it has unsaved edits; the
     * selection leaving a clean one that nobody else wants drops it. A failed reload of its file (`ConfigReloadFailedEvent`) marks a session
     * (`ShowsReloadFailedNotice`). The edits hold node handles into a config's DOM, so the store listens to
     * `ConfigChangedEvent` and drops the edits of the changed config's session, selected or not; a session's own Save and Reload keep theirs. A pointer
     * to a session is good until the next `Select`, `Unshow`, change of a config or `UseConfigManager`; a held or shown session lives as long as the
     * store keeps its manager.
     */
    class ConfigDocumentStore : public SubscriptionHolder {
    public:
        /// Sessions open their documents as the types of @p types, which outlive the store
        explicit ConfigDocumentStore(ConfigTypeRegistries types = {});
        /// Edits that were not saved are lost with the store (the editor is left): one warning per config that had some
        ~ConfigDocumentStore() override;

        /// Starts to listen to the changes of the configs; once, ahead of the first session
        void Initialize();

        /// Works on @p manager instead of CoreManager's (a test over a config folder of its own); null goes back. Drops every session and the selection
        void UseConfigManager(ConfigManager* manager);

        [[nodiscard]] ConfigManager& GetConfigManager() const;

        [[nodiscard]] const ConfigTypeRegistries& GetTypes() const {
            return _types;
        }

        /// Moves when the sessions are another set altogether (another store, another manager): what was found out about the configs before is stale then.
        /// Never zero
        [[nodiscard]] uint32_t GetEpoch() const {
            return _epoch;
        }

        /// Makes the config @p name the selected one, opening its session when there is none; an empty name selects nothing. Ends the "changed on disk" notice
        /// of the session it leaves, unless a window shows that one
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

        /// Marks the config @p name as shown by @p viewer and opens its session when there is none. May be asked every frame: a mark that is set costs a
        /// lookup. A shown session is not held: no client sees it as open
        ConfigDocumentSession& Show(PoolString name, const void* viewer = nullptr);

        /// Takes the mark of @p viewer back; with the last one gone the session goes when it is clean and neither selected nor held
        void Unshow(PoolString name, const void* viewer = nullptr);

        [[nodiscard]] bool IsShown(PoolString name) const;

        /// Null when the config has no session
        [[nodiscard]] ConfigDocumentSession* Find(PoolString name) const;

        /// `Find` for a held session: null for one that is not held
        [[nodiscard]] ConfigDocumentSession* FindHeld(PoolString name) const;

        /// Calls @p visit for every session, in no order; @p visit leaves the store as it is
        void ForEachSession(FunctionRef<void(ConfigDocumentSession&)> visit) const;

        /**
         * @brief The config @p name changed under its session: the edits are dropped and it is opened again, if it is still wanted
         *
         * A selected or shown session that lost edits gets the "changed on disk" notice; one that is not selected logs one warning. Nothing for a config
         * with no session.
         * @return true when unsaved edits were dropped
         */
        bool DropForChange(PoolString name);

        /**
         * @brief From now on `config.save` is @p claimant's while it is the undo target: it saves its own config, and the config editor's model leaves the command alone
         *
         * One claimant at a time, the last one. It takes the claim back before it dies.
         */
        void ClaimSave(const IUndoTarget& claimant) {
            _saveClaimant = &claimant;
        }

        /// Takes the claim back when it is @p claimant's; nothing otherwise
        void ReleaseSave(const IUndoTarget& claimant);

        /// Whether a claimant of `config.save` is the undo target now
        [[nodiscard]] bool IsSaveClaimed() const;

    private:
        struct Entry {
            UniquePtr<ConfigDocumentSession> session;
            bool held = false;
            /// Who shows it: a window and a panel may show one config, and one of them going leaves the other's mark
            Vector<const void*> viewers;

            [[nodiscard]] bool IsShown() const {
                return !viewers.empty();
            }
        };

        Entry& FindOrOpen(PoolString name);
        /// Drops the session of @p name when nothing wants it any more
        void DropUnwanted(PoolString name);
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);
        void OnReloadFailed(const ConfigEvents::ConfigReloadFailedEvent& event);

        ConfigTypeRegistries _types;
        UnorderedPoolMap<Entry> _sessions;
        PoolString _selected;
        ConfigManager* _configManager = nullptr;  // null: CoreManager's
        const IUndoTarget* _saveClaimant = nullptr;
        uint32_t _epoch = 0;
    };

    class ConfigDocumentStoreRegistry;

    /// The registration of a store; it is unregistered when the handle ends. Move-only. A store registered after replaces this one, whose handle then unregisters nothing
    class ConfigDocumentStoreHandle {
    public:
        ConfigDocumentStoreHandle() = default;
        ~ConfigDocumentStoreHandle() {
            Reset();
        }

        ConfigDocumentStoreHandle(const ConfigDocumentStoreHandle&) = delete;
        ConfigDocumentStoreHandle& operator=(const ConfigDocumentStoreHandle&) = delete;
        ConfigDocumentStoreHandle(ConfigDocumentStoreHandle&& other) noexcept : _token(eastl::exchange(other._token, 0)) {}
        ConfigDocumentStoreHandle& operator=(ConfigDocumentStoreHandle&& other) noexcept;

        /// Unregisters now
        void Reset();

    private:
        friend class ConfigDocumentStoreRegistry;
        explicit ConfigDocumentStoreHandle(uint32_t token) : _token(token) {}

        uint32_t _token = 0;
    };

    /**
     * @brief The store of the Config Editor, found by whoever else edits configs
     *
     * The panel's model registers its store for its lifetime; another editor asks in each call and keeps neither the store nor a session of it. Main
     * thread only.
     */
    class ConfigDocumentStoreRegistry : public Singleton<ConfigDocumentStoreRegistry> {
    public:
        ConfigDocumentStoreRegistry() = default;

        /// Makes @p store the one that is found; it must outlive the handle. A store registered before is replaced (logged once)
        [[nodiscard]] ConfigDocumentStoreHandle Register(ConfigDocumentStore& store);

        /// The registered store, or null
        [[nodiscard]] ConfigDocumentStore* Get() const {
            return _store;
        }

    private:
        friend class ConfigDocumentStoreHandle;

        void Unregister(uint32_t token);

        ConfigDocumentStore* _store = nullptr;
        uint32_t _token = 0;
        uint32_t _lastToken = 0;
    };

}  // namespace BECore
