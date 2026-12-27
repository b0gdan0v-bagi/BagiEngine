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

    /// Which values a run reads and writes: the person's, or those a test plays with
    CORE_ENUM(ScriptStoreSide, uint8_t, Person, Test)

    /// The start flag of a run that an agent launched (`AppSession.launch`): the run keeps to the test values (ScriptStore::KeepToTestSide)
    inline constexpr StringView kTestValuesFlag = "--test-values";

    /// Why ScriptStore::Set() refused a value
    CORE_ENUM(ScriptStoreRefusal, uint8_t, EmptyName, NameTooLong, TextTooLong, NotFinite, TooManyValues)

    /// What the store knows of the file of a side
    CORE_ENUM(ScriptStoreFile, uint8_t,
              Unread,      ///< not asked for yet
              Settled,     ///< taken in, or there is none: it may be written over
              Unreadable,  ///< it cannot be read, so what it holds is not known: it is not written
              Refused)     ///< its contents are refused: it is moved aside before the first write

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
        StringView packedName;    ///< the manifest's name of a project that came as a pack beside the page, empty elsewhere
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
     * Two sides that share nothing, each with a file of its own; every call but Flush() and Clear(side) acts on the side in use. A file is read at the
     * first use of its side and written by Flush(), never over contents that were neither read nor moved aside. The contract in full:
     * `Save/CLAUDE.md`, "The script store". Main thread only.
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

        /// Empties the side in use and deletes its file at once
        void Clear() {
            Clear(_side);
        }

        /// Clear() of @p side, whichever is in use
        void Clear(ScriptStoreSide side);

        /// The side in use from now on. What the side left has not written is written; nothing goes from one side to the other
        void UseSide(ScriptStoreSide side);

        /// The test side for the rest of the store's life: what asks for the person's side, to use or to clear, gets the test one. For a run that is a test
        /// as a whole, where nothing tells a person's action from the agent's
        void KeepToTestSide();

        [[nodiscard]] ScriptStoreSide GetSide() const {
            return _side;
        }

        /**
         * @brief Write what is not on the disk yet; nothing to do costs nothing
         *
         * Flushed writes what changed since the last write, Synced what changed since the last synced one. A failed write is not tried
         * again before the next change (or, for Synced, the next Synced call). A file that could not be read is read once more before
         * it is written, and its values are merged under those of the run.
         */
        void Flush(WriteDurability durability);

        [[nodiscard]] const HashMap<String, ScriptStoreValue>& GetValues();

    private:
        struct SideValues {
            HashMap<String, ScriptStoreValue> values;
            HashSet<String> removed;  // names removed while the file was unreadable: it must not bring them back
            String slot;              // empty while there is no file
            ScriptStoreFile file = ScriptStoreFile::Unread;
            bool changed = false;   // since the last write
            bool unsynced = false;  // since the last synced write
            bool writeWarned = false;
        };

        static void MarkChanged(SideValues& side);
        /// Why a file is not written, said once until a write succeeds
        static void WarnUnwritten(SideValues& side, StringView reason);

        /// Asks for the location, once
        void Locate();
        /// The side in use, its file read
        SideValues& Open();
        SideValues& Values(ScriptStoreSide side);
        /// One read of the file, which sets `file`. What this run set and removed wins over what the file holds
        std::expected<void, SaveError> Read(SideValues& side);
        /// Read() at the first use: a file that cannot be read is given a moment
        void ReadFirst(SideValues& side);
        /// Whether the file may be written over now: an unreadable one is read again, a refused one is moved aside
        bool PrepareWrite(SideValues& side);
        void Write(SideValues& side, WriteDurability durability);

        // Its own: SaveGameService takes the mount point `saves` of the file system it is given, which would be the app's saves
        FileSystem _fileSystem;
        SaveGameService _service{_fileSystem};
        MoveOnlyFunction<ScriptStoreLocation()> _resolver;
        SideValues _person;
        SideValues _test;
        ScriptStoreSide _side = ScriptStoreSide::Person;
        bool _keptToTest = false;
        bool _located = false;
    };

}  // namespace BECore
