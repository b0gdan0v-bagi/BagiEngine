#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/EditorLayout/EditorUserFile.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/EditorLayout/UserFile.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// Name of the user file in the editor folder (EditorUserDirectory())
    inline constexpr StringView kPanelsFileName = "panels.json";

    /// The column on the left or on the right, where one panel is open at a time
    [[nodiscard]] constexpr bool IsDockColumn(PanelPlace place) {
        return place == PanelPlace::Left || place == PanelPlace::Right;
    }

    /// What a press of a panel's tab, or of its command, has to do
    CORE_ENUM(PanelPress, uint8_t, Open, Close, Front)

    /// What the screen shows of one panel of the catalogue in a frame
    struct PanelSighting {
        PoolString id;
        bool open = false;
        Optional<PanelPlace> place;  ///< where its window stands, never `Default`; nothing while it has no window yet
        bool front = false;          ///< its window is seen, not behind another tab
        bool kept = true;            ///< IEditorPanel::IsKeptByWorkspaces: false leaves the open flag to the panel itself
    };

    /// What the screen has to change, by panel id
    struct PanelOrders {
        Vector<PoolString> open;
        Vector<PoolString> close;
        Vector<PoolString> front;  ///< to be brought in front of the tabs that cover it
    };

    /**
     * @brief Where every panel stands, which are open and what the tabs show, stored per user in `panels.json`. No ImGui
     *
     * The contract of its rules is in `PanelShell/CLAUDE.md`. The file follows the rules of the other per-user files (EditorSettings): atomic writes, unknown
     * keys kept and written back, a value of a wrong type gives the default with a warning, a file that does not parse gives the defaults with one warning and
     * is moved to a free `.bad` name by the first Save, the text the first Save replaces is kept in `panels.json.bak`, Load never writes. Without a folder (an empty path)
     * the model works in memory.
     *
     * A file that cannot be read now is never replaced (UserFileState), and Load of one is no first start. That read, and a refused Save, stay pending until
     * Retry succeeds with them.
     *
     * Every running editor saves the same file (EditorSharedFile): over a file another one changed, Save puts only what this model changed, per panel and
     * member. An open flag that is only what the screen first showed of a panel is no change.
     */
    class PanelShellModel {
    public:
        explicit PanelShellModel(Path userDirectory);

        /// Reads the file, before any other call. False when nothing was read (no folder, no file, an unreadable one)
        [[nodiscard]] bool Load(UserFileRetry::Clock::time_point now = UserFileRetry::Clock::now());

        /// No preset, reset or loaded layout has set this user's panels, so the start layout of a first start is still to be applied. A Save keeps it, so a run
        /// with no dock (a paged layout) does not use the first start up
        [[nodiscard]] bool IsStartDue() const {
            return _startDue;
        }

        /// False when nothing was written: no folder, or a failed write (logged), which Retry tries again. @p lockWaitMs: how long another editor's hold
        /// of the file is waited out (`EditorFileLock`)
        bool Save(UserFileRetry::Clock::time_point now = UserFileRetry::Clock::now(), uint32_t lockWaitMs = kEditorFileLockWaitMs);

        /// Call every frame: tries again what is pending once due and tells the person of it once. True when a file Load could not read was taken now,
        /// which the next Note follows (FollowStored)
        [[nodiscard]] bool Retry(UserFileRetry::Clock::time_point now);

        /// One last Save of what is unwritten, before the editor closes; a change that cannot be written is lost with a log line
        void Flush();

        /// ImGui's @p layoutText followed by the section of a saved layout that holds what `panels.json` holds and which tabs are in front; ImGui skips a
        /// section it has no handler for
        [[nodiscard]] String AppendLayoutState(StringView layoutText) const;

        /// Whether a layout text holds that section; one saved by an older build does not
        [[nodiscard]] static bool HasLayoutState(StringView layoutText);

        /// Takes the state of a loaded layout: a panel it does not mention keeps its own, and the next Note sets the screen by what was taken. False when the
        /// text holds none or it does not parse, and then nothing changes
        bool TakeLayoutState(StringView layoutText);

        /// Where a retired panel whose stored state was dropped went, one sentence a call and each once; nothing when there is none left to tell
        [[nodiscard]] Optional<StringView> TakeRetiredNotice() {
            if (_retiredTold == _retiredNotices.size()) {
                return std::nullopt;
            }
            return _retiredNotices[_retiredTold++];
        }

        /// Something a Save would keep moved since the last one
        [[nodiscard]] bool IsChanged() const {
            return _changed;
        }

        /// The panels this run has, with their default places and pins; call it again when PanelCatalog's version moves. A panel left out keeps its stored state
        void SetPanels(Span<const PanelCatalogEntry> panels);

        /// The next Note sets the screen by the stored open flags again, as after a paged layout, whose flags are not carried back
        void FollowStored();

        /**
         * @brief Takes what the screen shows and answers what to change there, which the caller does before the next call
         *
         * The first word about a panel, and the one after a preset, sets the screen by the stored flag instead of storing what is shown. Valid until the next
         * call. A call that changes nothing allocates nothing.
         */
        [[nodiscard]] const PanelOrders& Note(Span<const PanelSighting> sightings);

        /// What a press of @p id does, by what the last Note saw; nothing for a panel this run does not have
        [[nodiscard]] Optional<PanelPress> Press(PoolString id) const;

        /// The stored open flag; nothing for a panel nobody has said anything of, which stays as its asset says
        [[nodiscard]] Optional<bool> FindOpen(PoolString id) const;

        /// Where the panel stands or will open, never `Default`
        [[nodiscard]] PanelPlace GetPlace(PoolString id) const;

        /// The person or a workspace made it a window of its own, unlike a panel that is one by its asset
        [[nodiscard]] bool IsPutInWindow(PoolString id) const;

        /// Keeps a tab of the panel: the order its workspace or asset gives it, else after the last pin. False for a panel this run does not have
        bool Pin(PoolString id);

        /// Takes the tab of the pin away; an open panel keeps its tab until it closes. False for a panel this run does not have
        bool Unpin(PoolString id);

        [[nodiscard]] bool IsPinned(PoolString id) const;

        /// Its window was seen at the last Note, not behind another tab
        [[nodiscard]] bool IsFront(PoolString id) const;

        /**
         * @brief A command of the person or an agent sends the panel to @p place (never `Default`): the place is stored, the panel opens and comes to the front, and
         * in a column it closes the other one there. The next Note puts it on the screen, whatever that shows it at. False for a panel this run does not have
         */
        bool Move(PoolString id, PanelPlace place);

        /// The tabs: the pinned panels of this run by their pin, then the other open ones in the order they opened. Valid until a call that changes them
        [[nodiscard]] Span<const PoolString> GetRail() const {
            return {_rail.data(), _rail.size()};
        }

        /// How many tabs at the start of GetRail() are pinned
        [[nodiscard]] size_t GetPinnedCount() const {
            return _pinnedCount;
        }

        /// Opens the panels of the workspace @p preset of @p catalog at its places and closes those its ready state lists as closed; the chat column, the pins and,
        /// of a workspace of the app, the sizes are taken as far as it says them
        void ApplyPreset(const WorkspaceCatalog& catalog, WorkspaceId preset);

        /// The start layout: the `Chat` ready state with the default places, pins, sizes and the chat column, and every panel with a command closed, the windows of
        /// their own too; a document's stays as it is. No preset is named after it
        void ResetToStart(const WorkspaceCatalog& catalog);

        /// The last preset applied; empty at a start layout
        [[nodiscard]] PoolString GetPreset() const {
            return _preset;
        }

        [[nodiscard]] bool IsChatShown() const {
            return _chatShown;
        }

        void SetChatShown(bool shown);

        /// The sizes are shares of the dock space: of the column on the left, of the part under the viewport, of the column on the right, which the chats share with
        /// the panels there, and of the height of those panels under the chats
        [[nodiscard]] float GetLeftWidth() const {
            return _leftWidth;
        }

        [[nodiscard]] float GetBottomHeight() const {
            return _bottomHeight;
        }

        [[nodiscard]] float GetChatWidth() const {
            return _chatWidth;
        }

        [[nodiscard]] float GetRightBottomHeight() const {
            return _rightBottomHeight;
        }

        /// A share out of kMinDockShare..kMaxDockShare is clamped
        void SetLeftWidth(float share);
        void SetBottomHeight(float share);
        void SetChatWidth(float share);
        void SetRightBottomHeight(float share);

    private:
        struct Record {
            PoolString id;
            // Stored
            Optional<bool> open;
            Optional<PanelPlace> place;  // the person's; nothing: the default
            Optional<uint32_t> pin;      // the person's; nothing: the workspace's, else the default
            Optional<uint32_t> appPin;   // the last workspace's
            JsonMemberMap extra;         // members of the panel's object that this build does not read
            // Of this run
            PanelPlace defaultPlace = PanelPlace::Bottom;
            uint32_t defaultPin = 0;
            bool listed = false;     // this run has the panel
            bool byCommand = false;  // a person opens it, so a start layout closes it
            bool sighted = false;    // a Note has seen it
            bool follows = false;    // the screen has been set by the stored flag
            bool shown = false;
            bool front = false;
            bool frontDue = false;      // stored: a workspace, a loaded layout or a move had it in front, which is put so once its window has appeared
            bool moved = false;         // by a command: the next Note opens it, whoever keeps its open flag
            bool openUnchosen = false;  // `open` is what the screen first showed, which nobody chose
            Optional<PanelPlace> seenPlace;
        };

        [[nodiscard]] Optional<size_t> FindIndex(PoolString id) const;
        [[nodiscard]] const Record* Find(PoolString id) const;
        /// The record of @p id, made when there is none; a new one moves the others
        [[nodiscard]] Record& Obtain(PoolString id);

        /// The members of `panels.json`, the unknown ones included; @p chosenOnly leaves out what is only a first sighting of a panel
        [[nodiscard]] JsonMemberMap BuildContent(bool chosenOnly) const;
        /// Puts those members into the model; @p fromLayout: a mentioned panel forgets what the content leaves out
        void ReadContent(JsonView content, bool fromLayout);
        /// The content of the file as it was read, which is the base of the next Save
        void TakeFile(JsonView content);
        /// The pending work; true when the file was taken into the model
        bool RetryFile(UserFileRetry::Clock::time_point now);

        [[nodiscard]] static PanelPlace PlaceOf(const Record& record);
        [[nodiscard]] uint32_t PinOf(const Record& record) const;
        /// The pin under the person's: the workspace's, else the asset's unless the workspace listed every pin
        [[nodiscard]] uint32_t LowerPinOf(const Record& record) const;
        /// The highest order a tab has or would take back
        [[nodiscard]] uint32_t LastPin() const;

        /// Sets the stored flag and the order of the open panels; a first value of a flag is no change to save. @p fromScreen: the flag is what a Note saw,
        /// not what a command, a preset or a reset says
        void StoreOpen(Record& record, bool open, bool fromScreen = false);
        /// Closes every other panel open in the column of @p keeper; @p onScreen: the orders of this Note close it, else the next Note does
        void TakeColumn(size_t keeper, bool onScreen);
        /// Puts the pins of @p definition over the asset's, a panel it leaves closed pinned among them: its tab is how a person reaches it
        void ApplyPins(const ReadyWorkspace& definition);
        /// On the way from a workspace of the app to one of the engine's: opens the documents' panels that the app's one closed, in a column only one and only
        /// where no panel stands
        void ReopenDocumentPanels(const WorkspaceCatalog& catalog, WorkspaceId preset);
        void SetSize(float& size, float share);
        void RebuildRail();

        Path _directory;
        EditorSharedFile _file;
        UserFileRetry _retry;
        bool _unread = false;   // not read since Load, so the model lacks what the file holds
        bool _refused = false;  // the last Save was refused, so the file lacks what the model holds
        Vector<Record> _records;
        Vector<PoolString> _order;  // the open panels, the one opened last at the end
        Vector<PoolString> _rail;
        size_t _pinnedCount = 0;
        PanelOrders _orders;
        JsonMemberMap _extra;  // unknown members of the root
        PoolString _preset;
        float _leftWidth = kDockLeftWidth;
        float _bottomHeight = kDockBottomHeight;
        float _chatWidth = kDockSideWidth;
        float _rightBottomHeight = kDockRightBottomHeight;
        bool _chatShown = true;
        bool _wholePins = false;  // the last workspace listed every pin, so an asset's own gives no tab, also to a panel that comes later
        bool _startDue = true;
        bool _railDue = false;
        /// Literals of the retired panels, each once, and how many of them were taken
        Vector<StringView> _retiredNotices;
        size_t _retiredTold = 0;
        bool _changed = false;
        bool _copyDue = true;  // no Save has changed the file yet, so what is there is what this instance found
    };

}  // namespace BECore
