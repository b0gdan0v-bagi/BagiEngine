#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/ArtGen/Inbox/ArtInboxState.h>
#include <Widgets/EditorLayout/EditorFileLock.h>
#include <Widgets/EditorLayout/UserFile.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Where an order came from
    CORE_ENUM(ArtInboxSource, uint8_t, Gpu, Ci, Provider, Computer)

    // Bounds of the scan: a record may come from a server, and the folder from an unzipped archive
    inline constexpr size_t kArtInboxMaxDepth = 6;
    inline constexpr size_t kArtInboxMaxRecords = 4000;
    inline constexpr size_t kArtInboxMaxEntries = 40000;
    inline constexpr size_t kArtInboxMaxRecordBytes = 256 * 1024;

    struct ArtInboxVariant {
        int64_t seed = 0;
        String path;        // real path of the PNG, FLAC or .glb
        String recordPath;  // of its .artgen.json; empty when a set names none
        String kind;        // "image", "audio" or "model"
        String date;        // `ArtGenTimestamp` of the record, else of the file
        /// The order of the GPU server the variant is a file of, and the file's name there; both empty when it is of none
        String serverId;
        String serverFile;
        /// Of the file at the scan: a picture written again under the same path has other ones
        uint64_t fileSize = 0;
        int64_t fileTimeNs = 0;
    };

    /// What one request made: the variants of one preset and subject in one folder of `artgen/out/`
    struct ArtInboxOrder {
        String id;      // `<folder>#<hash of preset and subject>`, the same over rescans
        String folder;  // relative to `artgen/out`, with `/`; `<set>/<job>` for a row of a set
        String subject;
        String preset;
        ArtInboxSource source = ArtInboxSource::Computer;
        String sourceTitle;
        String date;     // of the newest variant
        String app;      // the app the record names; empty when it names none
        String madeFor;  // `app` when it is another project's than the one of the inbox
        String kind;
        Vector<ArtInboxVariant> variants;  // by seed
        String set;                        // of a row of a set; empty otherwise
        String job;
        Optional<int64_t> setPick;  // the manifest's pick of a row of a set
    };

    /**
     * @brief Every order under `<app root>/artgen/out/`, newest first (Inbox/CLAUDE.md). A record that does not read or has no file is left
     * out; nothing is written.
     */
    [[nodiscard]] Vector<ArtInboxOrder> ScanArtInbox(const Path& appRoot);

    /// The `presetData` of the record at @p recordPath as compact text with sorted keys; empty when it holds none or does not read
    [[nodiscard]] String ArtInboxPresetDataOf(StringView recordPath);

    /**
     * @brief The orders of one app and what the person did with them: the scan and `inbox.json`. Every change is written at once, onto the file
     * as it is then, so that two editors keep each other's marks; one the file does not take stays in memory and is written later. A method
     * that answers an error for such a change has made it all the same. No ImGui, session or control service; main thread only.
     */
    class ArtInbox {
    public:
        ArtInbox() = default;
        /// One last try of what `inbox.json` has not taken
        ~ArtInbox();
        /// The source is left with nothing to write
        ArtInbox(ArtInbox&&) = default;
        ArtInbox(const ArtInbox&) = delete;
        ArtInbox& operator=(const ArtInbox&) = delete;

        /// Reads the state and scans when @p appRoot differs from the current one; empty: nothing
        void SetRoot(StringView appRoot);
        /// Reads `artgen/out/` again
        void Rescan();
        /// Reads or writes `inbox.json` again when that is due and raises the toast of a new trouble; every frame
        void Update(UserFileRetry::Clock::time_point now);
        /// False while `inbox.json` of the root is not read, so what it marks as seen, chosen or fetched is not known
        [[nodiscard]] bool IsRead() const {
            return !_unread;
        }
        /// A sentence about `inbox.json`; empty: none
        [[nodiscard]] const String& GetNotice() const {
            return _trouble.empty() ? _notice : _trouble;
        }

        /// The app root; empty: none
        [[nodiscard]] const String& GetRoot() const {
            return _appRoot;
        }
        /// Whether @p app, as a record or a server's order names it, is another project than this one; an empty name says nothing
        [[nodiscard]] bool IsAnotherApp(StringView app) const;

        [[nodiscard]] const Vector<ArtInboxOrder>& Orders() const {
            return _orders;
        }
        [[nodiscard]] const ArtInboxOrder* Find(StringView id) const;
        [[nodiscard]] const ArtInboxState& State() const {
            return _state;
        }
        /// Whether the person looked at the order as it is now: a variant that came since makes it new again
        [[nodiscard]] bool IsSeen(const ArtInboxOrder& order) const;
        [[nodiscard]] bool IsSeen(StringView id) const;
        /// Whether the variant is chosen: here or by the server's word, else as the manifest's pick of a set row; never a rejected one
        [[nodiscard]] bool IsChosen(const ArtInboxOrder& order, int64_t seed) const;
        /// The first of the chosen variants; the server may hold several
        [[nodiscard]] Optional<int64_t> ChosenOf(const ArtInboxOrder& order) const;
        [[nodiscard]] bool IsRejected(StringView id, int64_t seed) const;
        [[nodiscard]] ArtInboxChoice WordOf(const ArtInboxOrder& order, int64_t seed) const;
        /// The word the server was last known to hold of a variant of the order @p id
        [[nodiscard]] ArtInboxChoice ServerWordOf(StringView id, int64_t seed) const;

        /// The order @p serverId of the server is taken or given up, so it is not asked for again
        std::expected<void, String> NoteFetched(StringView serverId);
        std::expected<void, String> MarkSeen(StringView id);
        /// Chosen leaves @p seed the one chosen variant. @p seed none is for Rejected only (the whole order); None takes back the choice and the
        /// rejection of @p seed, or of the order, also of a set row's pick, which the manifest keeps
        std::expected<void, String> SetChoice(StringView id, Optional<int64_t> seed, ArtInboxChoice choice);
        /// In one save: sets @p here as words of the order, a chosen one beside those chosen already, and notes @p server as what the server
        /// holds. No manifest is written
        std::expected<void, String> ApplyServerChoices(StringView id, const Vector<ArtInboxWord>& here, const Vector<ArtInboxWord>& server);
        /// The pick of @p seed went to the manifest of the row @p job of @p set: nothing kept here overrides or rejects it any more
        std::expected<void, String> NotePicked(StringView set, StringView job, int64_t seed);
        /// The variant went into the app as @p name, which makes it the chosen one
        std::expected<void, String> NoteAccepted(StringView id, int64_t seed, StringView name);

        /// Grows when the orders or the state changed
        [[nodiscard]] uint64_t Version() const {
            return _version;
        }

    private:
        /// What a project left holds of the marks its file has not taken
        struct Unkept {
            Vector<ArtInboxStateChange> changes;
            /// The whole memory, held while the file is moved aside and not written again
            Optional<ArtInboxState> aside;
            String notice;
        };

        /// Writes what a project left has not had written; false while its file does not take it
        static bool WriteLeft(StringView appRoot, Unkept& left, uint32_t lockWaitMs);
        /// Reads `inbox.json` into `_state`, with the changes not written on top
        void Read(uint32_t lockWaitMs = kEditorFileLockWaitMs);
        /// Makes @p change in memory and writes it
        std::expected<void, String> Make(ArtInboxStateChange change);
        /// Writes what is not written onto the file as it is now
        std::expected<void, String> Flush(uint32_t lockWaitMs = kEditorFileLockWaitMs);
        /// The order of a choice that can be made of it
        [[nodiscard]] std::expected<const ArtInboxOrder*, String> FindToChoose(StringView id, Optional<int64_t> seed, ArtInboxChoice choice) const;
        /// Notes why `inbox.json` cannot be used now and gives the sentence of it
        const String& Trouble(StringView why);
        /// Whether the file is to be read or written again
        [[nodiscard]] bool IsBehind() const {
            return _unread || !_pending.empty() || !_unkept.empty();
        }

        String _appRoot;
        String _appName;  // what an order of this project names it
        Vector<ArtInboxOrder> _orders;
        ArtInboxState _state;
        uint64_t _version = 0;
        /// The changes of `_appRoot` the file has not taken
        Vector<ArtInboxStateChange> _pending;
        /// By root, those of projects left while they were not written
        HashMap<String, Unkept> _unkept;
        UserFileRetry _retry;
        /// That the file was moved aside
        String _notice;
        /// Why the file is not read or not written now; empty while neither
        String _trouble;
        /// The file of `_appRoot` was not read, so `_state` holds only what was marked since, or what was kept over a move aside
        bool _unread = false;
        /// The broken file was moved aside and no write has succeeded since: while there is none, `_state` is all there is of its marks
        bool _movedAside = false;
    };

}  // namespace BECore
