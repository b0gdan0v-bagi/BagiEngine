#include "ScriptStore.h"

#include <BECore/FileSystem/PackagedContent.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr SaveSchema kSchema{"BagiScriptStore", 1, 1};
        constexpr StringView kFolder = "saves";
        constexpr StringView kSharedSlot = "scripts";

        // The names of the entries of the state
        constexpr StringView kValuesArray = "values";
        constexpr StringView kValuesElement = "entry";
        constexpr StringView kEntryName = "name";
        constexpr StringView kEntryKind = "kind";
        constexpr StringView kEntryValue = "value";

        /// The file holds the number, so the order is part of the format
        CORE_ENUM(StoredKind, uint8_t, Bool, Number, Text)

        Optional<ScriptStoreRefusal> CheckEntry(StringView name, const ScriptStoreArgument& value) {
            if (name.empty()) {
                return ScriptStoreRefusal::EmptyName;
            }
            if (name.size() > ScriptStoreLimits::kMaxNameBytes) {
                return ScriptStoreRefusal::NameTooLong;
            }
            if (const double* number = std::get_if<double>(&value); number != nullptr && !std::isfinite(*number)) {
                return ScriptStoreRefusal::NotFinite;
            }
            if (const StringView* text = std::get_if<StringView>(&value); text != nullptr && text->size() > ScriptStoreLimits::kMaxTextBytes) {
                return ScriptStoreRefusal::TextTooLong;
            }
            return std::nullopt;
        }

        bool IsSameValue(const ScriptStoreValue& held, const ScriptStoreArgument& given) {
            return std::visit(Overload{[&held](bool value) {
                                           const bool* same = std::get_if<bool>(&held);
                                           return same != nullptr && *same == value;
                                       },
                                       [&held](double value) {
                                           const double* same = std::get_if<double>(&held);
                                           return same != nullptr && *same == value;
                                       },
                                       [&held](StringView value) {
                                           const String* same = std::get_if<String>(&held);
                                           return same != nullptr && StringView(*same) == value;
                                       }},
                              given);
        }

        ScriptStoreValue Hold(const ScriptStoreArgument& given) {
            return std::visit(Overload{[](bool value) { return ScriptStoreValue(value); }, [](double value) { return ScriptStoreValue(value); },
                                       [](StringView value) { return ScriptStoreValue(String(value.data(), value.size())); }},
                              given);
        }

        void WriteEntries(ISerializer& writer, const HashMap<String, ScriptStoreValue>& values) {
            size_t count = values.size();
            writer.BeginArray(kValuesArray, kValuesElement, count);
            for (const auto& [name, value] : values) {
                writer.BeginArrayElement();
                writer.WriteAttribute(kEntryName, StringView(name));
                const auto write = [&writer](StoredKind kind, const auto& stored) {
                    writer.WriteAttribute(kEntryKind, static_cast<uint8_t>(kind));
                    writer.WriteAttribute(kEntryValue, stored);
                };
                std::visit(Overload{[&write](bool stored) { write(StoredKind::Bool, stored); }, [&write](double stored) { write(StoredKind::Number, stored); },
                                    [&write](const String& stored) { write(StoredKind::Text, StringView(stored)); }},
                           value);
                writer.EndArrayElement();
            }
            writer.EndArray();
        }

        /// Adds the entry of the current scope unless it is over a limit or of a kind this build does not know
        void ReadEntry(IDeserializer& reader, HashMap<String, ScriptStoreValue>& values) {
            String name;
            uint8_t kind = 0;
            if (!reader.ReadAttribute(kEntryName, name) || !reader.ReadAttribute(kEntryKind, kind)) {
                return;
            }
            const auto add = [&values, &name](const ScriptStoreArgument& value) {
                if (!CheckEntry(name, value)) {
                    values[name] = Hold(value);
                }
            };
            switch (static_cast<StoredKind>(kind)) {
                case StoredKind::Bool: {
                    bool stored = false;
                    if (reader.ReadAttribute(kEntryValue, stored)) {
                        add(stored);
                    }
                    break;
                }
                case StoredKind::Number: {
                    double stored = 0.0;
                    if (reader.ReadAttribute(kEntryValue, stored)) {
                        add(stored);
                    }
                    break;
                }
                case StoredKind::Text: {
                    String stored;
                    if (reader.ReadAttribute(kEntryValue, stored)) {
                        add(StringView(stored));
                    }
                    break;
                }
                default:
                    break;
            }
        }

        void ReadEntries(IDeserializer& reader, HashMap<String, ScriptStoreValue>& values) {
            size_t count = 0;
            if (!reader.BeginArray(kValuesArray, kValuesElement, count)) {
                return;
            }
            // The count is what the file says: nothing is reserved from it
            for (size_t i = 0; i < count && values.size() < ScriptStoreLimits::kMaxValues && reader.BeginArrayElement(); ++i) {
                ReadEntry(reader, values);
                reader.EndArrayElement();
            }
            reader.EndArray();
        }

        String ProjectSlot(const Path& projectFolder) {
            // Canonical: the folder reached through a link or in another letter case is the same project
            const auto canonical = CanonicalPath(projectFolder.View());
            return Format("project-{:016x}", StringUtils::GetHash(canonical ? StringView(*canonical) : projectFolder.View()));
        }

    }  // namespace

    ScriptStoreLocation ResolveScriptStoreLocation(const ScriptStoreSurroundings& surroundings, FunctionRef<Path(const char* application)> userDirectory) {
        // A replay has to start as its record did
        if (surroundings.sessionRun) {
            return {};
        }
        const bool hasProject = !surroundings.projectFolder.Empty();
        String slot = hasProject ? ProjectSlot(surroundings.projectFolder) : String(kSharedSlot);
        if (!surroundings.webDirectory.Empty()) {
            return {surroundings.webDirectory, std::move(slot)};
        }
        // A run with an overlay leaves the person's files alone
        if (!surroundings.contentOverlay.Empty()) {
            return {surroundings.contentOverlay / kFolder, std::move(slot)};
        }
        // One project keeps its values whichever program opens it: the player and the editor
        const String application = hasProject ? String(kEditorUserApplication) : PackageApplicationName(PathFilename(surroundings.programPath));
        const Path folder = userDirectory(application.c_str());
        if (folder.Empty()) {
            LOG_WARNING("ScriptStore: the system gives no per-user folder, the values of scripts are lost when the program ends");
            return {};
        }
        return {folder / kFolder, std::move(slot)};
    }

    ScriptStore::ScriptStore() = default;

    void ScriptStore::SetLocationResolver(MoveOnlyFunction<ScriptStoreLocation()> resolver) {
        _resolver = std::move(resolver);
    }

    void ScriptStore::Open() {
        if (_opened) {
            return;
        }
        _opened = true;
        if (!_resolver) {
            return;
        }
        ScriptStoreLocation location = _resolver();
        // A folder that cannot be made is logged by the service, and the store stays in memory
        if (location.directory.Empty() || !_service.Initialize(location.directory)) {
            return;
        }
        _slot = std::move(location.slot);
        Read();
    }

    void ScriptStore::Read() {
        HashMap<String, ScriptStoreValue> values;
        const auto info = _service.Load(_slot, kSchema, [&values](IDeserializer& reader) { ReadEntries(reader, values); });
        if (!info) {
            if (info.error().kind != SaveErrorKind::NotFound) {
                LOG_WARNING("ScriptStore: {}", info.error().detail);
            }
            return;
        }
        _values = std::move(values);
    }

    void ScriptStore::MarkChanged() {
        _changed = true;
        _unsynced = true;
    }

    const ScriptStoreValue* ScriptStore::Get(StringView name) {
        Open();
        const auto found = _values.find(name);
        return found != _values.end() ? &found->second : nullptr;
    }

    std::expected<void, ScriptStoreRefusal> ScriptStore::Set(StringView name, const ScriptStoreArgument& value) {
        if (const Optional<ScriptStoreRefusal> refusal = CheckEntry(name, value)) {
            return std::unexpected(*refusal);
        }
        Open();
        if (const auto found = _values.find(name); found != _values.end()) {
            if (IsSameValue(found->second, value)) {
                return {};
            }
            found->second = Hold(value);
        } else {
            if (_values.size() >= ScriptStoreLimits::kMaxValues) {
                return std::unexpected(ScriptStoreRefusal::TooManyValues);
            }
            _values[String(name.data(), name.size())] = Hold(value);
        }
        MarkChanged();
        return {};
    }

    bool ScriptStore::Remove(StringView name) {
        Open();
        const auto found = _values.find(name);
        if (found == _values.end()) {
            return false;
        }
        _values.erase(found);
        MarkChanged();
        return true;
    }

    void ScriptStore::Clear() {
        Open();
        _values.clear();
        _changed = false;
        _unsynced = false;
        if (_service.Exists(_slot) && !_service.Delete(_slot)) {
            LOG_WARNING("ScriptStore: the file of slot '{}' in '{}' cannot be deleted", _slot, _service.GetDirectory().View());
            MarkChanged();  // the next flush writes the empty store over it
        }
    }

    void ScriptStore::Flush(WriteDurability durability) {
        const bool synced = durability == WriteDurability::Synced;
        if (!(synced ? _unsynced : _changed)) {
            return;
        }
        _changed = false;
        if (!_service.IsInitialized()) {
            _unsynced = false;
            return;
        }
        const auto written = _service.Save(_slot, kSchema, [this](ISerializer& writer) { WriteEntries(writer, _values); }, durability);
        if (!written) {
            if (!_writeWarned) {
                LOG_WARNING("ScriptStore: {}", written.error().detail);
                _writeWarned = true;
            }
            return;
        }
        _writeWarned = false;
        if (synced) {
            _unsynced = false;
        }
    }

    const HashMap<String, ScriptStoreValue>& ScriptStore::GetValues() {
        Open();
        return _values;
    }

}  // namespace BECore
