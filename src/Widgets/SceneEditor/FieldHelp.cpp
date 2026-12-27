#include "FieldHelp.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// The config names of the two files, as `ConfigChangedEvent` gives them
        struct Ids {
            static constexpr auto engine = "FieldHelpConfig"_intern;
            static constexpr auto app = "AppFieldHelpConfig"_intern;
        };

        /// In the order of FieldHelpFile
        constexpr Array<StringView, 2> kFileNames = {"FieldHelpConfig.xml", "AppFieldHelpConfig.xml"};

        struct EntryKey {
            StringView component;
            StringView field;
        };

        EntryKey KeyOf(const FieldHelpEntry& entry) {
            return {entry.component.ToStringView(), entry.field.ToStringView()};
        }

        bool IsBefore(const EntryKey& left, const EntryKey& right) {
            return left.component != right.component ? left.component < right.component : left.field < right.field;
        }

        bool IsSame(const EntryKey& left, const EntryKey& right) {
            return left.component == right.component && left.field == right.field;
        }

        /// The place of @p key in the sorted @p entries: its entry, or where it would be inserted
        template <typename TEntries>
        auto PlaceOf(TEntries& entries, const EntryKey& key) {
            return eastl::lower_bound(entries.begin(), entries.end(), key, [](const FieldHelpEntry& entry, const EntryKey& wanted) { return IsBefore(KeyOf(entry), wanted); });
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

        bool SameEntries(const Vector<FieldHelpEntry>& left, const Vector<FieldHelpEntry>& right) {
            const auto same = [](const FieldHelpEntry& a, const FieldHelpEntry& b) { return IsSame(KeyOf(a), KeyOf(b)) && a.text == b.text; };
            return left.size() == right.size() && eastl::equal(left.begin(), left.end(), right.begin(), same);
        }

        /// The entries of a file as a table holds them: sorted, and of two entries of one field the first of the file stays
        Vector<FieldHelpEntry> SortedEntries(Vector<FieldHelpEntry>&& read) {
            Vector<FieldHelpEntry> sorted;
            sorted.reserve(read.size());
            for (FieldHelpEntry& entry : read) {
                const EntryKey key = KeyOf(entry);
                const auto place = PlaceOf(sorted, key);
                if (place == sorted.end() || !IsSame(KeyOf(*place), key)) {
                    sorted.insert(place, eastl::move(entry));
                }
            }
            return sorted;
        }

        const FieldHelpEntry* EntryAt(const Vector<FieldHelpEntry>& entries, const EntryKey& key) {
            const auto place = PlaceOf(entries, key);
            return place != entries.end() && IsSame(KeyOf(*place), key) ? &*place : nullptr;
        }

        /// Whether two places hold the same: no entry in both, or entries of one text
        bool SameText(const FieldHelpEntry* left, const FieldHelpEntry* right) {
            return left != nullptr && right != nullptr ? left->text == right->text : left == right;
        }

        struct MergedEntries {
            Vector<FieldHelpEntry> entries;
            /// The first field that both sides changed, each its own way; `entries` holds ours for it
            Optional<FieldHelpEntry> conflict;
        };

        /// What changed from @p base to @p ours, applied onto @p theirs
        MergedEntries MergeEntries(const Vector<FieldHelpEntry>& base, const Vector<FieldHelpEntry>& ours, const Vector<FieldHelpEntry>& theirs) {
            MergedEntries merged{theirs, {}};
            const auto apply = [&](const EntryKey& key) {
                const FieldHelpEntry* const mine = EntryAt(ours, key);
                const FieldHelpEntry* const before = EntryAt(base, key);
                if (SameText(mine, before)) {
                    return;
                }
                const FieldHelpEntry* const other = EntryAt(theirs, key);
                if (!merged.conflict && !SameText(other, before) && !SameText(other, mine)) {
                    merged.conflict = mine != nullptr ? *mine : *before;
                }
                const auto place = PlaceOf(merged.entries, key);
                const bool held = place != merged.entries.end() && IsSame(KeyOf(*place), key);
                if (mine == nullptr) {
                    if (held) {
                        merged.entries.erase(place);
                    }
                } else if (held) {
                    *place = *mine;
                } else {
                    merged.entries.insert(place, *mine);
                }
            };
            for (const FieldHelpEntry& entry : ours) {
                apply(KeyOf(entry));
            }
            for (const FieldHelpEntry& entry : base) {
                // The removed ones: those ours still has were seen above
                if (EntryAt(ours, KeyOf(entry)) == nullptr) {
                    apply(KeyOf(entry));
                }
            }
            return merged;
        }

        std::expected<FieldHelpConfig, String> ReadHelpFile(const Path& path) {
            XmlDeserializer reader;
            FieldHelpConfig config;
            if (reader.LoadFromFile(path)) {
                config.Deserialize(reader);
            }
            if (reader.HasErrors()) {
                const DeserializeError& first = reader.GetErrors().front();
                return std::unexpected<String>(Format("'{}': {} {}", path.View(), StringView(first.path), StringView(first.errorMessage)));
            }
            return config;
        }

    }  // namespace

    const FieldDesc* FindReflectedField(const TypeInfo& type, StringView name) {
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        for (const TypeInfo* owner = &type; owner != nullptr; owner = registry.Parent(*owner)) {
            for (const FieldDesc& field : owner->fields) {
                if (field.name == name) {
                    return &field;
                }
            }
        }
        return nullptr;
    }

    PoolString FieldHelp::ConfigName(FieldHelpFile file) {
        return file == FieldHelpFile::App ? PoolString(Ids::app) : PoolString(Ids::engine);
    }

    bool FieldHelp::IsHelpConfig(PoolString name) {
        return name == Ids::engine || name == Ids::app;
    }

    const FileSystem& FieldHelp::Files() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
    }

    Path FieldHelp::SourcePath(FieldHelpFile file) const {
        const StringView fileName = kFileNames[static_cast<size_t>(file)];
        if (Path found = FindInLayers(Files(), fileName); !found.Empty()) {
            return found;
        }
        const Vector<Path> layers = Files().GetMountLayers(MountPoints::config);
        if (layers.empty()) {
            return {};
        }
        return (file == FieldHelpFile::App ? layers.back() : layers.front()) / fileName;
    }

    void FieldHelp::Reload() {
        for (const FieldHelpFile file : EnumUtils<FieldHelpFile>::Values()) {
            Table& table = TableOf(file);
            table = {};
            const Path path = FindInLayers(Files(), kFileNames[static_cast<size_t>(file)]);
            if (path.Empty()) {
                continue;
            }
            std::expected<FieldHelpConfig, String> read = ReadHelpFile(path);
            if (!read) {
                table.unreadable = true;
                LOG_WARNING("FieldHelp: {} (the file gives no descriptions and is not saved over)", read.error());
                continue;
            }
            table.entries = SortedEntries(eastl::move(read->entries));
            table.stored = table.entries;
        }
        ++_version;
    }

    const FieldHelpEntry* FieldHelp::FindEntry(FieldHelpFile file, StringView component, StringView field) const {
        const Vector<FieldHelpEntry>& entries = _tables[static_cast<size_t>(file)].entries;
        const EntryKey key{component, field};
        const auto place = PlaceOf(entries, key);
        return place != entries.end() && IsSame(KeyOf(*place), key) ? &*place : nullptr;
    }

    FieldHelpAnswer FieldHelp::Find(StringView component, StringView field) const {
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        const TypeInfo* const type = registry.Find(component);
        const TypeInfo* owner = type;
        StringView ownerName = component;
        while (true) {
            if (const Optional<FieldHelpFile> holder = HolderOf(ownerName, field)) {
                const FieldHelpEntry& entry = *FindEntry(*holder, ownerName, field);
                return {StringView(entry.text.data(), entry.text.size()), *holder == FieldHelpFile::App ? FieldHelpSource::App : FieldHelpSource::Engine};
            }
            owner = owner != nullptr ? registry.Parent(*owner) : nullptr;
            if (owner == nullptr) {
                break;
            }
            ownerName = owner->Name();
        }
        if (type != nullptr) {
            if (const FieldDesc* const desc = FindReflectedField(*type, field); desc != nullptr && !desc->attributes.tooltip.empty()) {
                return {desc->attributes.tooltip, FieldHelpSource::Attribute};
            }
        }
        return {};
    }

    Optional<FieldHelpFile> FieldHelp::HolderOf(StringView component, StringView field) const {
        for (const FieldHelpFile file : {FieldHelpFile::App, FieldHelpFile::Engine}) {
            if (const FieldHelpEntry* const entry = FindEntry(file, component, field); entry != nullptr && !entry->text.empty()) {
                return file;
            }
        }
        return {};
    }

    bool FieldHelp::IsModified(FieldHelpFile file) const {
        const Table& table = TableOf(file);
        return !SameEntries(table.entries, table.stored);
    }

    void FieldHelp::Set(FieldHelpFile file, StringView component, StringView field, StringView text) {
        Vector<FieldHelpEntry>& entries = TableOf(file).entries;
        const EntryKey key{component, field};
        // A copy before the insert: @p text may view an entry of this very table
        String owned(text.data(), text.size());
        auto place = PlaceOf(entries, key);
        if (place == entries.end() || !IsSame(KeyOf(*place), key)) {
            FieldHelpEntry entry;
            entry.component = PoolString::Intern(component);
            entry.field = PoolString::Intern(field);
            place = entries.insert(place, eastl::move(entry));
        } else if (place->text == owned) {
            return;
        }
        place->text = eastl::move(owned);
        ++_version;
    }

    bool FieldHelp::Remove(FieldHelpFile file, StringView component, StringView field) {
        Vector<FieldHelpEntry>& entries = TableOf(file).entries;
        const EntryKey key{component, field};
        const auto place = PlaceOf(entries, key);
        if (place == entries.end() || !IsSame(KeyOf(*place), key)) {
            return false;
        }
        entries.erase(place);
        ++_version;
        return true;
    }

    std::expected<void, String> FieldHelp::Save(FieldHelpFile file) {
        const FileSystem& files = Files();
        const StringView fileName = kFileNames[static_cast<size_t>(file)];
        Table& table = TableOf(file);
        if (table.unreadable) {
            return std::unexpected<String>(Format("'{}' was not read and is not saved over", fileName));
        }
        const Path source = SourcePath(file);
        if (source.Empty()) {
            return std::unexpected<String>(Format("no 'config' folder to make '{}' in", fileName));
        }
        Vector<FieldHelpEntry> theirs;
        if (GetFileInfo(source)) {
            std::expected<FieldHelpConfig, String> read = ReadHelpFile(source);
            if (!read) {
                return std::unexpected<String>(read.error());
            }
            theirs = SortedEntries(eastl::move(read->entries));
        } else if (!table.stored.empty()) {
            // Merged onto nothing, only the entries changed here would be written; with no base the next save writes them all
            table.stored.clear();
            return std::unexpected<String>(Format("'{}' was deleted: save again to write it anew", fileName));
        }
        MergedEntries merged = MergeEntries(table.stored, table.entries, theirs);
        if (merged.conflict) {
            // The file is now what was read, so the next save finds no conflict and writes ours
            table.entries = eastl::move(merged.entries);
            table.stored = eastl::move(theirs);
            ++_version;
            return std::unexpected<String>(Format("the description of {}.{} in '{}' was changed by someone else: save again to write yours", merged.conflict->component.ToStringView(),
                                                  merged.conflict->field.ToStringView(), fileName));
        }

        const Path target = files.WriteTarget(source);
        FieldHelpConfig config;
        config.entries = merged.entries;
        // The serializer's document has its root element already
        XmlSerializer writer;
        config.Serialize(writer);
        if (!writer.SaveToFile(target)) {
            return std::unexpected<String>(Format("cannot write '{}'", target.View()));
        }
        NoteProjectFileWritten(files, target);
        table.entries = eastl::move(merged.entries);
        table.stored = table.entries;
        ++_version;
        return {};
    }

}  // namespace BECore
