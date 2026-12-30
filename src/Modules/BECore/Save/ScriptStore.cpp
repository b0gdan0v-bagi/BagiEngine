#include "ScriptStore.h"

#include <BECore/FileSystem/PackagedContent.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <SDL3/SDL_timer.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr SaveSchema kSchema{"BagiScriptStore", 1, 1};
        constexpr StringView kFolder = "saves";
        constexpr StringView kSharedSlot = "scripts";
        constexpr StringView kTestSlotSuffix = "-test";
        constexpr StringView kRefusedSuffix = ".refused";

        // A scanner or a sync client lets go of a file in a moment: the first read waits for it, with a pause that doubles up to the longest
        constexpr uint64_t kReadRetryMs = 1000;
        constexpr uint32_t kFirstReadPauseMs = 1;
        constexpr uint32_t kMaxReadPauseMs = 16;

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

        /// Every packed page holds its project at one path, and the pages of one origin share the save folder
        String PackedProjectSlot(StringView name) {
            return Format("packed-{:016x}", StringUtils::GetHash(name));
        }

        String ChooseSlot(const ScriptStoreSurroundings& surroundings) {
            if (!surroundings.packedName.empty()) {
                return PackedProjectSlot(surroundings.packedName);
            }
            if (!surroundings.projectFolder.Empty()) {
                return ProjectSlot(surroundings.projectFolder);
            }
            return String(kSharedSlot);
        }

    }  // namespace

    ScriptStoreLocation ResolveScriptStoreLocation(const ScriptStoreSurroundings& surroundings, FunctionRef<Path(const char* application)> userDirectory) {
        // A replay has to start as its record did
        if (surroundings.sessionRun) {
            return {};
        }
        String slot = ChooseSlot(surroundings);
        if (!surroundings.webDirectory.Empty()) {
            return {surroundings.webDirectory, std::move(slot)};
        }
        // A run with an overlay leaves the person's files alone
        if (!surroundings.contentOverlay.Empty()) {
            return {surroundings.contentOverlay / kFolder, std::move(slot)};
        }
        // One project keeps its values whichever program opens it: the player and the editor
        const String application = surroundings.projectFolder.Empty() ? PackageApplicationName(PathFilename(surroundings.programPath)) : String(kEditorUserApplication);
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

    void ScriptStore::Locate() {
        if (_located) {
            return;
        }
        _located = true;
        if (!_resolver) {
            return;
        }
        ScriptStoreLocation location = _resolver();
        // A folder that cannot be made is logged by the service, and the store stays in memory
        if (location.directory.Empty() || !_service.Initialize(location.directory)) {
            return;
        }
        _test.slot = Format("{}{}", location.slot, kTestSlotSuffix);
        _person.slot = std::move(location.slot);
    }

    ScriptStore::SideValues& ScriptStore::Values(ScriptStoreSide side) {
        return side == ScriptStoreSide::Test || _keptToTest ? _test : _person;
    }

    ScriptStore::SideValues& ScriptStore::Open() {
        Locate();
        SideValues& side = Values(_side);
        if (side.file == ScriptStoreFile::Unread) {
            if (_service.IsInitialized()) {
                ReadFirst(side);
            } else {
                side.file = ScriptStoreFile::Settled;
            }
        }
        return side;
    }

    std::expected<void, SaveError> ScriptStore::Read(SideValues& side) {
        HashMap<String, ScriptStoreValue> values;
        const auto info = _service.Load(side.slot, kSchema, [&values](IDeserializer& reader) { ReadEntries(reader, values); });
        if (!info && info.error().kind == SaveErrorKind::ReadFailed) {
            side.file = ScriptStoreFile::Unreadable;
            return std::unexpected(info.error());
        }
        if (info) {
            for (auto& [name, value] : values) {
                if (side.values.size() < ScriptStoreLimits::kMaxValues && !side.values.contains(name) && !side.removed.contains(name)) {
                    side.values[name] = std::move(value);
                }
            }
        }
        side.removed.clear();
        if (info || info.error().kind == SaveErrorKind::NotFound) {
            side.file = ScriptStoreFile::Settled;
            return {};
        }
        side.file = ScriptStoreFile::Refused;
        return std::unexpected(info.error());
    }

    void ScriptStore::ReadFirst(SideValues& side) {
        const uint64_t deadline = SDL_GetTicks() + kReadRetryMs;
        uint32_t pauseMs = kFirstReadPauseMs;
        auto read = Read(side);
        while (side.file == ScriptStoreFile::Unreadable && SDL_GetTicks() < deadline) {
            SDL_Delay(pauseMs);
            pauseMs = eastl::min(pauseMs * 2, kMaxReadPauseMs);
            read = Read(side);
        }
        if (!read) {
            LOG_WARNING("ScriptStore: {}", read.error().detail);
        }
    }

    void ScriptStore::MarkChanged(SideValues& side) {
        side.changed = true;
        side.unsynced = true;
    }

    const ScriptStoreValue* ScriptStore::Get(StringView name) {
        const SideValues& side = Open();
        const auto found = side.values.find(name);
        return found != side.values.end() ? &found->second : nullptr;
    }

    std::expected<void, ScriptStoreRefusal> ScriptStore::Set(StringView name, const ScriptStoreArgument& value) {
        if (const Optional<ScriptStoreRefusal> refusal = CheckEntry(name, value)) {
            return std::unexpected(*refusal);
        }
        SideValues& side = Open();
        if (const auto found = side.values.find(name); found != side.values.end()) {
            if (IsSameValue(found->second, value)) {
                return {};
            }
            found->second = Hold(value);
        } else {
            if (side.values.size() >= ScriptStoreLimits::kMaxValues) {
                return std::unexpected(ScriptStoreRefusal::TooManyValues);
            }
            side.values[String(name.data(), name.size())] = Hold(value);
        }
        MarkChanged(side);
        return {};
    }

    bool ScriptStore::Remove(StringView name) {
        SideValues& side = Open();
        // The unread file may hold the name, so the removal is a change also when the run has no such value
        if (side.file == ScriptStoreFile::Unreadable && name.size() <= ScriptStoreLimits::kMaxNameBytes && side.removed.size() < ScriptStoreLimits::kMaxValues && !side.removed.contains(name)) {
            side.removed.insert(String(name.data(), name.size()));
            MarkChanged(side);
        }
        const auto found = side.values.find(name);
        if (found == side.values.end()) {
            return false;
        }
        side.values.erase(found);
        MarkChanged(side);
        return true;
    }

    void ScriptStore::Clear(ScriptStoreSide side) {
        Locate();
        SideValues& cleared = Values(side);
        cleared.values.clear();
        cleared.removed.clear();
        cleared.file = ScriptStoreFile::Settled;
        cleared.changed = false;
        cleared.unsynced = false;
        if (_service.Exists(cleared.slot) && !_service.Delete(cleared.slot)) {
            LOG_WARNING("ScriptStore: the file of slot '{}' in '{}' cannot be deleted", cleared.slot, _service.GetDirectory().View());
            MarkChanged(cleared);  // the next flush writes the empty store over it
        }
    }

    void ScriptStore::UseSide(ScriptStoreSide side) {
        if (side == _side || _keptToTest) {
            return;
        }
        Flush(WriteDurability::Flushed);
        _side = side;
    }

    void ScriptStore::KeepToTestSide() {
        UseSide(ScriptStoreSide::Test);
        _keptToTest = true;
    }

    void ScriptStore::Flush(WriteDurability durability) {
        Write(_person, durability);
        Write(_test, durability);
    }

    void ScriptStore::WarnUnwritten(SideValues& side, StringView reason) {
        if (!side.writeWarned) {
            LOG_WARNING("ScriptStore: {}", reason);
            side.writeWarned = true;
        }
    }

    bool ScriptStore::PrepareWrite(SideValues& side) {
        if (side.file == ScriptStoreFile::Unreadable) {
            const auto read = Read(side);
            if (side.file == ScriptStoreFile::Unreadable) {
                WarnUnwritten(side, Format("{}. Nothing is written over it", read.error().detail));
                return false;
            }
            if (!read) {
                LOG_WARNING("ScriptStore: {}", read.error().detail);
            }
        }
        if (side.file == ScriptStoreFile::Refused) {
            // A refused file that is gone leaves nothing to keep
            if (_service.Exists(side.slot)) {
                const Path file = _service.GetDirectory() / Format("{}{}", side.slot, kSaveExtension);
                if (const auto renamed = RenameFile(file.View(), Format("{}{}", file.View(), kRefusedSuffix)); !renamed) {
                    WarnUnwritten(side, Format("{}. The refused file stays as it is", renamed.error()));
                    return false;
                }
            }
            side.file = ScriptStoreFile::Settled;
        }
        return true;
    }

    void ScriptStore::Write(SideValues& side, WriteDurability durability) {
        const bool synced = durability == WriteDurability::Synced;
        if (!(synced ? side.unsynced : side.changed)) {
            return;
        }
        side.changed = false;
        if (!_service.IsInitialized()) {
            side.unsynced = false;
            return;
        }
        if (!PrepareWrite(side)) {
            return;
        }
        const auto written = _service.Save(side.slot, kSchema, [&side](ISerializer& writer) { WriteEntries(writer, side.values); }, durability);
        if (!written) {
            WarnUnwritten(side, written.error().detail);
            return;
        }
        side.writeWarned = false;
        if (synced) {
            side.unsynced = false;
        }
    }

    const HashMap<String, ScriptStoreValue>& ScriptStore::GetValues() {
        return Open().values;
    }

}  // namespace BECore
