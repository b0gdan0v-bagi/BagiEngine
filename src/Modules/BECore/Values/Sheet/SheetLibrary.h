#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Values/Sheet/SheetEvaluate.h>
#include <Events/EventBase.h>
#include <Events/SubscriptionHolder.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class ConfigManager;

    namespace ConfigEvents {
        struct ConfigChangedEvent;
        struct ConfigReloadFailedEvent;
    }  // namespace ConfigEvents

    namespace SheetEvents {
        /// A sheet appeared, was computed again or is gone; the library already holds what it now is. Emitted on the main thread
        struct SheetChangedEvent : public EventBase<SheetChangedEvent> {
            PoolString sheet;

            explicit SheetChangedEvent(PoolString value) : sheet(value) {}
        };
    }  // namespace SheetEvents

    /// A sheet of the project as computed: its rows, or what is wrong with it and no row
    struct LoadedSheet {
        /// The config's name, the file stem
        PoolString name;
        Vector<SheetRow> rows;
        Vector<String> errors;
    };

    /**
     * @brief The sheets of the project, computed: every config whose document element is `Sheet`, followed as its file changes. `CoreManager::GetSheets()`. Main thread only
     *
     * The contract is `Sheet/CLAUDE.md`, "The sheets of a project".
     */
    class SheetLibrary : public SubscriptionHolder {
    public:
        /// Over the configs of `CoreManager::GetConfigManager()`, asked for at every read
        SheetLibrary() = default;
        /// Over @p configs, which outlives the library
        explicit SheetLibrary(const ConfigManager& configs) : _configs(&configs) {}

        /// Computes every sheet of the configs and follows their changes from then on
        void Initialize();

        /// Sorted by name
        [[nodiscard]] Span<const LoadedSheet> All() const {
            return Span<const LoadedSheet>(_sheets.data(), _sheets.size());
        }

        /// The sheet @p name or null; the pointer lives until a sheet changes
        [[nodiscard]] const LoadedSheet* Find(StringView name) const;

        /// The row @p path, `<Sheet>.<name>`, names, or why there is none. The pointer lives until a sheet changes. @p path is not interned
        [[nodiscard]] std::expected<const SheetRow*, String> FindRow(StringView path) const;

        /// Grows with every change of a sheet: what a reader compares to know that its copy is old
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

    private:
        [[nodiscard]] const ConfigManager& Configs() const;

        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);
        void OnReloadFailed(const ConfigEvents::ConfigReloadFailedEvent& event);

        /// Computes the config @p name when it is a sheet, and drops the sheet of that name when it is none
        void Read(PoolString name);
        void Store(LoadedSheet sheet);
        void Remove(PoolString name);

        const ConfigManager* _configs = nullptr;
        Vector<LoadedSheet> _sheets;
        uint64_t _version = 0;
        bool _initialized = false;
    };

}  // namespace BECore
