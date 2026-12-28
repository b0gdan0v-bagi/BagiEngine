#pragma once

#include <BECore/File/Path.h>
#include <BECore/Particles/ParticleEffect.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <expected>

namespace BECore {

    class FileSystem;

    /// Which of the two preset files a preset comes from: the engine's `config/ParticlePresets.xml` or the app's `config/AppParticlePresets.xml`
    CORE_ENUM(ParticlePresetOrigin, uint8_t, Engine, App)

    /// A named effect as a preset file holds it
    struct ParticlePresetEntry {
        BE_CLASS(ParticlePresetEntry)

        BE_REFLECT_FIELD BE_FIELD_ATTRS(required) String name;
        BE_REFLECT_FIELD ParticleEffect effect;
    };

    /// One name of the library: the app's entry of a name that both files have wins, and is the one listed
    struct ParticlePresetListing {
        /// Valid until the next `Reload` or `SaveAs`
        StringView name;
        ParticlePresetOrigin origin = ParticlePresetOrigin::Engine;
    };

    /**
     * @brief The particle presets: two files read through a file system, and the app's saved by name
     *
     * The library is empty until `Reload`. It reads the files itself and not through `ConfigManager`, so a file made while the program runs is found. A
     * missing file is no error; a file that cannot be read is one warning, gives no preset, and `SaveAs` leaves it as it is. A preset is the effect exactly as
     * it was written, `ParticleEffect::Sanitized` is not applied: like a component, it keeps a typo until it is run.
     */
    class ParticlePresets {
    public:
        /// The most bytes of a preset name
        static constexpr size_t kMaxNameBytes = 48;

        /// Over `CoreManager`'s file system
        ParticlePresets() = default;
        /// Over a file system of the caller, which must outlive the library
        explicit ParticlePresets(const FileSystem& fileSystem) : _fileSystem(&fileSystem) {}

        /// Whether @p name can be saved: 1 to `kMaxNameBytes` bytes of ASCII letters, digits, space, `_` and `-`, with no space at either end
        [[nodiscard]] static bool IsValidName(StringView name);

        /// The virtual path of the app's file, the one `SaveAs` writes
        [[nodiscard]] static String AppFilePath();

        /// The file system the files are read from and written through
        [[nodiscard]] const FileSystem& Files() const;

        /// Reads both files again
        void Reload();

        /// Every name, sorted by name; the app's entry stands for a name that both files have
        [[nodiscard]] const Vector<ParticlePresetListing>& List() const {
            return _listing;
        }

        /// The effect of the preset @p name, the app's before the engine's; null for none. Valid until the next `Reload` or `SaveAs`
        [[nodiscard]] const ParticleEffect* Find(StringView name) const;

        /// The file whose preset of @p name `Find` answers; none when there is none
        [[nodiscard]] Optional<ParticlePresetOrigin> OriginOf(StringView name) const;

        /**
         * @brief Makes or replaces the app's preset @p name and writes the whole app file, its entries sorted by name (comments of the file are lost)
         *
         * The other presets are those of the file as it is now, not as `Reload` read it, so another writer's stay; the library takes them in.
         * The file goes where `FileSystem::WriteTarget` puts it; one that is in no layer yet is made in the top layer of `config`. The library changes only
         * when the write succeeded. A name that fails `IsValidName`, a file that cannot be read, now or at the last `Reload`, and a failed write give the reason.
         * So does, once, a file that held presets at the last read and was deleted since: the next call writes those held anew, with the new one.
         */
        [[nodiscard]] std::expected<void, String> SaveAs(StringView name, const ParticleEffect& effect);

        /// Moves on every `Reload` and every successful `SaveAs`: what a user composed from the list is stale when it does
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

    private:
        struct Table {
            /// Sorted by name, one per name
            Vector<ParticlePresetEntry> entries;
            bool unreadable = false;
            /// A save was refused because the file was deleted, so the next one writes `entries` anew
            bool deletionTold = false;
        };

        [[nodiscard]] Table& TableOf(ParticlePresetOrigin origin) {
            return _tables[static_cast<size_t>(origin)];
        }
        [[nodiscard]] const Table& TableOf(ParticlePresetOrigin origin) const {
            return _tables[static_cast<size_t>(origin)];
        }
        [[nodiscard]] const ParticlePresetEntry* FindEntry(ParticlePresetOrigin origin, StringView name) const;
        /// Where the file of @p origin is read from, or for the app's one where a save makes it; empty when `config` has no folder
        [[nodiscard]] Path SourcePath(ParticlePresetOrigin origin) const;
        void RebuildListing();

        Array<Table, 2> _tables;
        Vector<ParticlePresetListing> _listing;
        const FileSystem* _fileSystem = nullptr;
        uint64_t _version = 0;
    };

}  // namespace BECore
