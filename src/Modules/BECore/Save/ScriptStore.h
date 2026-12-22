#pragma once
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Save/SaveGame.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    struct ScriptStoreLimits {
        static constexpr size_t kMaxValues = 256;
        static constexpr size_t kMaxNameBytes = 64;
        static constexpr size_t kMaxTextBytes = 1024;
    };

    using ScriptStoreValue = Variant<bool, double, String>;

    /// A value on its way in: the text is not copied unless the store keeps it
    using ScriptStoreArgument = Variant<bool, double, StringView>;

    /// Why ScriptStore::Set() refused a value
    CORE_ENUM(ScriptStoreRefusal, uint8_t, EmptyName, NameTooLong, TextTooLong, NotFinite, TooManyValues)

    /// Where a store keeps its file
    struct ScriptStoreLocation {
        Path directory;  ///< empty: the store lives in memory
        String slot;
    };

    /// What the run says about where the store belongs
    struct ScriptStoreSurroundings {
        bool sessionRun = false;  ///< the run records or replays a session
        Path webDirectory;        ///< PersistentSaveDirectory()
        Path contentOverlay;      ///< the folder of `--content-overlay`, empty without the flag
        Path projectFolder;       ///< empty without a project
        StringView programPath;   ///< CommandLine::GetProgramPath()
    };

    /**
     * @brief Where the store of a run lives (`Save/CLAUDE.md`, "The script store")
     *
     * @p userDirectory gives the person's folder of an application (PackageUserDirectory) and is asked only when the store belongs there
     */
    [[nodiscard]] ScriptStoreLocation ResolveScriptStoreLocation(const ScriptStoreSurroundings& surroundings, FunctionRef<Path(const char* application)> userDirectory);

    /**
     * @brief Named values that scripts keep between launches
     *
     * The file is read at the first use and written by Flush(). The contract in full: `Save/CLAUDE.md`, "The script store". Main thread only.
     */
    class ScriptStore {
    public:
        /// Lives in memory until a resolver says otherwise
        ScriptStore();

        ScriptStore(const ScriptStore&) = delete;
        ScriptStore& operator=(const ScriptStore&) = delete;

        /// Asked once, at the first use; a resolver set after that is never asked
        void SetLocationResolver(MoveOnlyFunction<ScriptStoreLocation()> resolver);

        /// Null for an unknown name; the pointer is valid until the store changes
        [[nodiscard]] const ScriptStoreValue* Get(StringView name);

        /// A refusal changes nothing, and so does the value that is there already
        [[nodiscard]] std::expected<void, ScriptStoreRefusal> Set(StringView name, const ScriptStoreArgument& value);

        /// False when there is no such name
        bool Remove(StringView name);

        /// Empties the store and deletes its file at once
        void Clear();

        /**
         * @brief Write what is not on the disk yet; nothing to do costs nothing
         *
         * Flushed writes what changed since the last write, Synced what changed since the last synced one. A failed write is not tried
         * again before the next change (or, for Synced, the next Synced call).
         */
        void Flush(WriteDurability durability);

        [[nodiscard]] const HashMap<String, ScriptStoreValue>& GetValues();

    private:
        void Open();
        void Read();
        void MarkChanged();

        // Its own: SaveGameService takes the mount point `saves` of the file system it is given, which would be the app's saves
        FileSystem _fileSystem;
        SaveGameService _service{_fileSystem};
        MoveOnlyFunction<ScriptStoreLocation()> _resolver;
        HashMap<String, ScriptStoreValue> _values;
        String _slot;
        bool _opened = false;
        bool _changed = false;   // since the last write
        bool _unsynced = false;  // since the last synced write
        bool _writeWarned = false;
    };

}  // namespace BECore
