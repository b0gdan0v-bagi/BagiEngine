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
    class UIVars;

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
        Vector<SheetError> errors;
        /// As written, for a view that shows the rows of a sheet with errors; empty when the file could not be read
        SheetDocument document;
    };

    /// @p value as a sheet shows a number: rounded to @p digits significant digits
    [[nodiscard]] String FormatSheetNumber(double value, int32_t digits);

    /// The value of @p row as a text shows it, rounded to its `digits` significant digits
    [[nodiscard]] String FormatSheetValue(const SheetRow& row);

    /**
     * @brief The sheets of the project, computed: every config whose document element is `Sheet`, followed as its file changes. `CoreManager::GetSheets()`. Main thread only
     *
     * The contract is `Sheet/CLAUDE.md`, "The sheets of a project".
     */
    class SheetLibrary : public SubscriptionHolder {
    public:
        /// Over the configs of `CoreManager::GetConfigManager()`, asked for at every read, publishing into `CoreManager::GetUIVars()`
        SheetLibrary() = default;
        /// Over @p configs, publishing into @p variables or else into those of `CoreManager`; both outlive the library
        explicit SheetLibrary(const ConfigManager& configs, UIVars* variables = nullptr) : _configs(&configs), _variables(variables) {}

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
        [[nodiscard]] UIVars& Variables() const;

        /// Makes the variables of the sheet @p name those of @p rows, dropping what only @p before had
        void Publish(PoolString name, const Vector<SheetRow>& before, const Vector<SheetRow>& rows) const;

        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);
        void OnReloadFailed(const ConfigEvents::ConfigReloadFailedEvent& event);

        /// Computes the config @p name when it is a sheet, and drops the sheet of that name when it is none
        void Read(PoolString name);
        void Store(LoadedSheet sheet);
        void Remove(PoolString name);

        const ConfigManager* _configs = nullptr;
        UIVars* _variables = nullptr;
        Vector<LoadedSheet> _sheets;
        uint64_t _version = 0;
        bool _initialized = false;
    };

}  // namespace BECore
