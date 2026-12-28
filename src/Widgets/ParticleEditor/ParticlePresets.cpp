#include "ParticlePresets.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <EASTL/algorithm.h>
#include <Generated/ParticlePresets.gen.hpp>

namespace BECore {

    namespace {

        /// In the order of ParticlePresetOrigin; another stem for the app's file, because an app file of the engine's name would replace the whole engine file
        constexpr Array<StringView, 2> kFileNames = {"ParticlePresets.xml", "AppParticlePresets.xml"};

        bool IsNameChar(char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '_' || c == '-';
        }

        bool IsBefore(const ParticlePresetEntry& entry, StringView name) {
            return StringView(entry.name.data(), entry.name.size()) < name;
        }

        /// The place of @p name in the sorted @p entries: its entry, or where it would be inserted
        template <typename TEntries>
        auto PlaceOf(TEntries& entries, StringView name) {
            return eastl::lower_bound(entries.begin(), entries.end(), name, IsBefore);
        }

        bool IsAt(const Vector<ParticlePresetEntry>& entries, Vector<ParticlePresetEntry>::const_iterator place, StringView name) {
            return place != entries.end() && StringView(place->name.data(), place->name.size()) == name;
        }

        /// The file of the topmost `config` layer that has one; empty when none does. No lookup outside the layers: a file of the working directory is not content
        Path FindInLayers(const FileSystem& files, StringView fileName) {
            const Vector<Path> layers = files.GetMountLayers(MountPoints::config);
            for (size_t i = layers.size(); i > 0; --i) {
                Path candidate = layers[i - 1] / fileName;
                if (const Optional<FileInfo> info = GetFileInfo(candidate); info && info->kind == FileKind::File) {
                    return candidate;
                }
            }
            return {};
        }

        /// The presets of a file in the order it holds them, whatever their names
        std::expected<Vector<ParticlePresetEntry>, String> ReadPresetFile(const Path& path) {
            XmlDeserializer reader;
            Vector<ParticlePresetEntry> read;
            if (reader.LoadFromFile(path)) {
                size_t count = 0;
                if (reader.BeginArray("presets", "preset", count)) {
                    read.reserve(count);
                    for (size_t i = 0; i < count && reader.BeginArrayElement(); ++i) {
                        ParticlePresetEntry entry;
                        entry.Deserialize(reader);
                        reader.EndArrayElement();
                        read.push_back(eastl::move(entry));
                    }
                    reader.EndArray();
                }
            }
            if (reader.HasErrors()) {
                const DeserializeError& first = reader.GetErrors().front();
                return std::unexpected<String>(Format("'{}': {} {}", path.View(), StringView(first.path), StringView(first.errorMessage)));
            }
            return read;
        }

        /// @p read sorted by name with the nameless and the repeated left out
        Vector<ParticlePresetEntry> SortedUnique(Vector<ParticlePresetEntry>&& read) {
            Vector<ParticlePresetEntry> sorted;
            sorted.reserve(read.size());
            for (ParticlePresetEntry& entry : read) {
                if (entry.name.empty()) {
                    continue;
                }
                const StringView name(entry.name.data(), entry.name.size());
                const auto place = PlaceOf(sorted, name);
                if (!IsAt(sorted, place, name)) {
                    sorted.insert(place, eastl::move(entry));
                }
            }
            return sorted;
        }

    }  // namespace

    bool ParticlePresets::IsValidName(StringView name) {
        if (name.empty() || name.size() > kMaxNameBytes || name.front() == ' ' || name.back() == ' ') {
            return false;
        }
        return eastl::all_of(name.begin(), name.end(), IsNameChar);
    }

    String ParticlePresets::AppFilePath() {
        return Format("{}/{}", MountPoints::config.View(), kFileNames[static_cast<size_t>(ParticlePresetOrigin::App)]);
    }

    const FileSystem& ParticlePresets::Files() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
    }

    Path ParticlePresets::SourcePath(ParticlePresetOrigin origin) const {
        const StringView fileName = kFileNames[static_cast<size_t>(origin)];
        if (Path found = FindInLayers(Files(), fileName); !found.Empty()) {
            return found;
        }
        const Vector<Path> layers = Files().GetMountLayers(MountPoints::config);
        if (layers.empty()) {
            return {};
        }
        return (origin == ParticlePresetOrigin::App ? layers.back() : layers.front()) / fileName;
    }

    void ParticlePresets::Reload() {
        for (const ParticlePresetOrigin origin : EnumUtils<ParticlePresetOrigin>::Values()) {
            Table& table = TableOf(origin);
            table = {};
            const Path path = FindInLayers(Files(), kFileNames[static_cast<size_t>(origin)]);
            if (path.Empty()) {
                continue;
            }
            std::expected<Vector<ParticlePresetEntry>, String> read = ReadPresetFile(path);
            if (!read) {
                table.unreadable = true;
                LOG_WARNING("ParticlePresets: {} (the file gives no presets and is not saved over)", read.error());
                continue;
            }
            table.entries = SortedUnique(eastl::move(*read));
        }
        RebuildListing();
        ++_version;
    }

    void ParticlePresets::RebuildListing() {
        _listing.clear();
        const Vector<ParticlePresetEntry>& engine = TableOf(ParticlePresetOrigin::Engine).entries;
        const Vector<ParticlePresetEntry>& app = TableOf(ParticlePresetOrigin::App).entries;
        _listing.reserve(engine.size() + app.size());
        size_t e = 0;
        size_t a = 0;
        while (e < engine.size() || a < app.size()) {
            const bool fromApp = e == engine.size() || (a < app.size() && app[a].name <= engine[e].name);
            const ParticlePresetEntry& entry = fromApp ? app[a] : engine[e];
            if (fromApp && e < engine.size() && app[a].name == engine[e].name) {
                ++e;
            }
            _listing.push_back({StringView(entry.name.data(), entry.name.size()), fromApp ? ParticlePresetOrigin::App : ParticlePresetOrigin::Engine});
            ++(fromApp ? a : e);
        }
    }

    const ParticlePresetEntry* ParticlePresets::FindEntry(ParticlePresetOrigin origin, StringView name) const {
        const Vector<ParticlePresetEntry>& entries = TableOf(origin).entries;
        const auto place = PlaceOf(entries, name);
        return IsAt(entries, place, name) ? &*place : nullptr;
    }

    const ParticleEffect* ParticlePresets::Find(StringView name) const {
        for (const ParticlePresetOrigin origin : {ParticlePresetOrigin::App, ParticlePresetOrigin::Engine}) {
            if (const ParticlePresetEntry* const entry = FindEntry(origin, name)) {
                return &entry->effect;
            }
        }
        return nullptr;
    }

    Optional<ParticlePresetOrigin> ParticlePresets::OriginOf(StringView name) const {
        for (const ParticlePresetOrigin origin : {ParticlePresetOrigin::App, ParticlePresetOrigin::Engine}) {
            if (FindEntry(origin, name) != nullptr) {
                return origin;
            }
        }
        return {};
    }

    std::expected<void, String> ParticlePresets::SaveAs(StringView name, const ParticleEffect& effect) {
        if (!IsValidName(name)) {
            return std::unexpected<String>(Format("'{}' is not a preset name: use 1 to {} letters, digits, spaces, '_' or '-', with no space at either end", name, kMaxNameBytes));
        }
        const ParticlePresetOrigin origin = ParticlePresetOrigin::App;
        const StringView fileName = kFileNames[static_cast<size_t>(origin)];
        Table& table = TableOf(origin);
        if (table.unreadable) {
            return std::unexpected<String>(Format("'{}' was not read and is not saved over", fileName));
        }
        const Path source = SourcePath(origin);
        if (source.Empty()) {
            return std::unexpected<String>(Format("no 'config' folder to make '{}' in", fileName));
        }
        // The file and not the table: another writer may have changed it since the last `Reload`
        Vector<ParticlePresetEntry> entries;
        if (GetFileInfo(source)) {
            std::expected<Vector<ParticlePresetEntry>, String> read = ReadPresetFile(source);
            // Broken since the last `Reload`: a save would drop what the person is writing
            if (!read) {
                return std::unexpected<String>(read.error());
            }
            entries = SortedUnique(eastl::move(*read));
        } else if (!table.entries.empty()) {
            // Written onto nothing, the other presets would be gone from the file and the library alike
            if (!table.deletionTold) {
                table.deletionTold = true;
                return std::unexpected<String>(Format("'{}' was deleted: save again to write it anew", fileName));
            }
            entries = table.entries;
        }
        const auto place = PlaceOf(entries, name);
        if (IsAt(entries, place, name)) {
            place->effect = effect;
        } else {
            ParticlePresetEntry entry;
            entry.name.assign(name.data(), name.size());
            entry.effect = effect;
            entries.insert(place, eastl::move(entry));
        }

        const Path target = Files().WriteTarget(source);
        // The serializer's document has its root element already
        XmlSerializer writer;
        size_t count = entries.size();
        if (writer.BeginArray("presets", "preset", count)) {
            for (const ParticlePresetEntry& entry : entries) {
                if (writer.BeginArrayElement()) {
                    entry.Serialize(writer);
                    writer.EndArrayElement();
                }
            }
            writer.EndArray();
        }
        if (!writer.SaveToFile(target)) {
            return std::unexpected<String>(Format("cannot write '{}'", target.View()));
        }
        NoteProjectFileWritten(Files(), target);
        table.entries = eastl::move(entries);
        table.deletionTold = false;
        RebuildListing();
        ++_version;
        return {};
    }

}  // namespace BECore
