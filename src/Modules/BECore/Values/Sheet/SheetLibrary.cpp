#include "SheetLibrary.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/TypedConfig.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/UI/UIVars.h>
#include <BECore/Utils/StringUtils.h>
#include <Events/ConfigEvents.h>

namespace BECore {

    namespace {

        /// The sheet as its file says it, strictly: a misspelt key would leave out what it was meant to write, and the sheet would still compute
        std::expected<Vector<SheetRow>, Vector<String>> ComputeConfig(const ConfigManager& configs, StringView name) {
            const auto deserializer = OpenTypedConfig(configs, name, kSheetElement, SheetDocument::GetStaticTypeName());
            if (!deserializer.has_value()) {
                return std::unexpected(Vector<String>{deserializer.error()});
            }
            IDeserializer& reader = **deserializer;
            reader.SetStrictValues(true);
            reader.SetDiagnostics(DiagnosticsMode::Error);
            SheetDocument document;
            document.Deserialize(reader);
            reader.FinishLoad();
            if (reader.HasErrors()) {
                Vector<String> errors;
                for (const DeserializeError& error : reader.GetErrors()) {
                    errors.push_back(DescribeReadError(error));
                }
                return std::unexpected(std::move(errors));
            }
            return EvaluateSheet(document);
        }

        String VariableOf(PoolString sheet, const SheetRow& row) {
            return Format("sheet.{}.{}", sheet.ToStringView(), row.name);
        }

        auto PlaceOf(const Vector<LoadedSheet>& sheets, StringView name) {
            return std::lower_bound(sheets.begin(), sheets.end(), name, [](const LoadedSheet& sheet, StringView wanted) { return sheet.name.ToStringView() < wanted; });
        }

    }  // namespace

    String FormatSheetValue(const SheetRow& row) {
        // Rounded through the text, then written anew: `g` alone would show 12345 as 1.234e+04
        const String rounded = Format("{:.{}g}", row.value, row.digits);
        return Format("{}", StringUtils::ParseNumber<double>(rounded).value_or(row.value));
    }

    void SheetLibrary::Initialize() {
        if (!_initialized) {
            _initialized = true;
            Subscribe<ConfigEvents::ConfigChangedEvent, &SheetLibrary::OnConfigChanged>(this);
            Subscribe<ConfigEvents::ConfigReloadFailedEvent, &SheetLibrary::OnReloadFailed>(this);
        }
        // The sheets held already too: a second call drops those whose config is gone
        Vector<PoolString> names = Configs().GetAllConfigNames();
        for (const LoadedSheet& sheet : _sheets) {
            names.push_back(sheet.name);
        }
        for (const PoolString name : names) {
            Read(name);
        }
    }

    UIVars& SheetLibrary::Variables() const {
        return _variables != nullptr ? *_variables : CoreManager::GetUIVars();
    }

    void SheetLibrary::Publish(PoolString name, const Vector<SheetRow>& before, const Vector<SheetRow>& rows) const {
        UIVars& variables = Variables();
        for (const SheetRow& old : before) {
            const bool kept = std::any_of(rows.begin(), rows.end(), [&old](const SheetRow& row) { return row.name == old.name; });
            if (const Optional<PoolString> variable = PoolString::Find(VariableOf(name, old)); !kept && variable) {
                variables.Remove(*variable);
            }
        }
        for (const SheetRow& row : rows) {
            variables.Publish(PoolString::Intern(VariableOf(name, row)), FormatSheetValue(row));
        }
    }

    const ConfigManager& SheetLibrary::Configs() const {
        return _configs != nullptr ? *_configs : CoreManager::GetConfigManager();
    }

    const LoadedSheet* SheetLibrary::Find(StringView name) const {
        const auto place = PlaceOf(_sheets, name);
        return place != _sheets.end() && place->name.ToStringView() == name ? &*place : nullptr;
    }

    std::expected<const SheetRow*, String> SheetLibrary::FindRow(StringView path) const {
        const size_t dot = path.find('.');
        if (dot == StringView::npos) {
            return std::unexpected(Format("'{}' names no value of a sheet: write <Sheet>.<name>", path));
        }
        const StringView sheetName = path.substr(0, dot);
        const StringView rowName = path.substr(dot + 1);
        const LoadedSheet* sheet = Find(sheetName);
        if (sheet == nullptr) {
            Vector<String> known;
            for (const LoadedSheet& other : _sheets) {
                known.emplace_back(other.name.CStr());
            }
            return std::unexpected(Format("there is no sheet '{}'{}", sheetName, IDeserializer::MakeDidYouMeanHint(sheetName, {&known})));
        }
        if (!sheet->errors.empty()) {
            return std::unexpected(Format("sheet '{}' has no values: {}", sheetName, sheet->errors.front()));
        }
        Vector<String> known;
        for (const SheetRow& row : sheet->rows) {
            if (StringView(row.name) == rowName) {
                return &row;
            }
            known.push_back(row.name);
        }
        return std::unexpected(Format("sheet '{}' has no row '{}'{}", sheetName, rowName, IDeserializer::MakeDidYouMeanHint(rowName, {&known})));
    }

    void SheetLibrary::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        Read(event.name);
    }

    void SheetLibrary::OnReloadFailed(const ConfigEvents::ConfigReloadFailedEvent& event) {
        if (Find(event.name.ToStringView()) == nullptr) {
            return;
        }
        if (Configs().GetConfigDiskState(event.name) == ConfigDiskState::Gone) {
            Remove(event.name);
            return;
        }
        // The manager keeps the old document: values computed from it would look like those of the file
        LOG_ERROR("[Sheet] '{}' has no values: {}", event.name.ToStringView(), event.reason);
        Store(LoadedSheet{event.name, {}, {event.reason}});
    }

    void SheetLibrary::Read(PoolString name) {
        const XmlNode root = Configs().GetConfig(name);
        if (!root || root.Name() != kSheetElement) {
            Remove(name);
            return;
        }
        if (name.ToStringView().find('.') != StringView::npos) {
            LOG_ERROR("[Sheet] '{}' is no sheet: a value is read as <Sheet>.<name>, so the file name has no dot", name.ToStringView());
            return;
        }
        auto computed = ComputeConfig(Configs(), name.ToStringView());
        LoadedSheet sheet{name, {}, {}};
        if (computed.has_value()) {
            sheet.rows = std::move(*computed);
        } else {
            sheet.errors = std::move(computed.error());
            for (const String& error : sheet.errors) {
                LOG_ERROR("[Sheet] '{}': {}", name.ToStringView(), error);
            }
        }
        Store(std::move(sheet));
    }

    void SheetLibrary::Store(LoadedSheet sheet) {
        const PoolString name = sheet.name;
        const auto place = _sheets.begin() + (PlaceOf(_sheets, name.ToStringView()) - _sheets.cbegin());
        if (place != _sheets.end() && place->name == name) {
            Publish(name, place->rows, sheet.rows);
            *place = std::move(sheet);
        } else {
            Publish(name, {}, sheet.rows);
            _sheets.insert(place, std::move(sheet));
        }
        ++_version;
        SheetEvents::SheetChangedEvent::Emit(name);
    }

    void SheetLibrary::Remove(PoolString name) {
        const LoadedSheet* sheet = Find(name.ToStringView());
        if (sheet == nullptr) {
            return;
        }
        Publish(name, sheet->rows, {});
        _sheets.erase(_sheets.begin() + (sheet - _sheets.data()));
        ++_version;
        SheetEvents::SheetChangedEvent::Emit(name);
    }

}  // namespace BECore
