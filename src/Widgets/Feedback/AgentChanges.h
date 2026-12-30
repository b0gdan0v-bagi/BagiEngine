#pragma once

#include <BECore/Control/ControlFileTouches.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/Singleton.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ContentDocuments;
    class SceneEditHistory;

    /// Names one card: the serials of the first and the last step of its run, so a run that grew or lost a step is another card
    struct AgentChangeId {
        uint64_t first = 0;
        uint64_t last = 0;

        [[nodiscard]] bool operator==(const AgentChangeId&) const = default;
    };

    /**
     * @brief What one card changed of one thing: a field over the whole run, or a node, a component or a list element that came, went or moved
     *
     * A row of a document's card has no node and no component: `field` is the address the client wrote.
     */
    struct AgentChangeRow {
        uint64_t node = 0;  ///< `SceneNode::GetRuntimeId()`
        /// The node's path now; the name alone of a node that was removed; empty when the scene of the history is not the active one
        String nodePath;
        EditAction action = EditAction::Write;
        StringView component;         ///< the class name, static storage; empty for the node itself
        uint32_t componentIndex = 0;  ///< which of the class on the node, from 0
        String field;                 ///< the field path (`name`, `layer`, `elements[0].text`); empty for a node or a component
        String before;                ///< of a Write: what the field held ahead of the run
        String after;                 ///< and what the run left in it
        String label;                 ///< of the last step that touched it
        bool hasValues = false;       ///< `before` and `after` are known; not of a document's write of more than one value
        bool cut = false;             ///< one of them lacks a part
        /// A list above the field grew or shrank since: its path may name another element now, so no later write joins the row
        bool listMoved = false;
    };

    /// What one line of a card stands for
    CORE_ENUM(AgentChangeLineKind, uint8_t, Row, Field, Node, More)

    /**
     * @brief One line of a card that shows its rows shortened: one row, one field over several nodes, one node with several changes, or what is left out
     */
    struct AgentChangeLine {
        AgentChangeLineKind kind = AgentChangeLineKind::Row;
        size_t row = 0;    ///< the first row the line stands for
        size_t rows = 1;   ///< how many it stands for
        size_t nodes = 1;  ///< how many nodes those are of
    };

    inline constexpr size_t kMaxAgentChangeLines = 8;

    /// The field a panel marks for a row's field path: `color` for `color.r`, `elements` for `elements[0].text`
    [[nodiscard]] StringView AgentTopField(StringView path);

    /**
     * @brief Makes @p lines of @p rows, at most kMaxAgentChangeLines: the rows themselves when they fit, else a line per field of a component class, else a line
     * per node, whichever fits first, else the shorter of the two cut with a `More` line
     */
    void CollapseAgentChanges(Span<const AgentChangeRow> rows, Vector<AgentChangeLine>& lines);

    /// Why a card cannot be reverted
    CORE_ENUM(AgentRevertBlock, uint8_t, None, NewerStep, OpenGroup, RemoteAttached, OtherScene, Play)

    /// The sentence a person or a client is told; empty for None
    [[nodiscard]] StringView AgentRevertBlockText(AgentRevertBlock block);

    /// One card: a run of consecutive applied steps of one agent, none of them kept
    struct AgentChangeGroup {
        AgentChangeId id;
        String author;
        String document;                ///< the id of the document whose history holds the run; empty for the scene's
        String path;                    ///< and the virtual path of its file
        Vector<AgentChangeRow> rows;    ///< in the order the run first touched them
        Vector<AgentChangeLine> lines;  ///< CollapseAgentChanges of the rows
        bool mixed = false;             ///< an edit of the person is inside, which a revert takes back too
        bool saved = false;             ///< the saved file holds some of it: a revert changes the editor's content alone until a save
        AgentRevertBlock block = AgentRevertBlock::None;
        size_t firstStep = 0;  ///< its place in the history at the time of the reading
        size_t stepCount = 0;
    };

    /// A content file an agent made, rewritten or deleted past every undo history: it can only be kept
    struct AgentFileChange {
        uint64_t id = 0;  ///< `ControlFileTouch::sequence`: a file changed again is another row
        String path;
        String author;
    };

    /// `Failed`: the history did not take the revert, as of a document whose file changed since
    CORE_ENUM(AgentSettleResult, uint8_t, Done, Stale, Blocked, Failed)

    /// What the cards are read from; all of it lives until AgentChanges::Reset()
    struct AgentChangeSources {
        SceneEditHistory* history = nullptr;  ///< required
        SceneProvider activeScene;            ///< the scene the editor shows, or null
        ContentDocuments* documents = nullptr;
        ControlFileTouches* files = nullptr;
        /// The virtual path of the file the scene is saved into; its touch is settled with the last card of the scene. With none set the list knows no
        /// file of the scene
        MoveOnlyFunction<String()> sceneFile;
        /// The person's preference to keep changes without asking; with none set it is off. Read on every Update()
        MoveOnlyFunction<bool()> autoKeep;
        MoveOnlyFunction<void(bool)> setAutoKeep;
    };

    /// The most cards and the most file rows the list of what was kept without asking holds; the oldest go
    inline constexpr size_t kMaxKeptChanges = 100;

    /**
     * @brief What agents changed and the person has not decided on yet, read off the edit histories of the scene and of the documents, and the files an
     * agent made, rewritten or deleted. No ImGui.
     *
     * With the preference to keep without asking on, Update() keeps every card and file as it appears, except while an edit group is open or a Play
     * runs, and holds what it kept in a list of its own until ClearKept().
     *
     * Nothing is recorded beside the histories: an undo takes a card away and a redo brings it back, and whatever drops the steps (another scene, a reload, a
     * closed document, a restart of the editor) drops the cards, the content staying as it is. Update() reads them only when something that shows moved, and
     * otherwise allocates nothing; it reads no file. The contract: `CLAUDE.md` of this folder, "Agent changes". Main thread only.
     */
    class AgentChanges : public Singleton<AgentChanges> {
    public:
        AgentChanges() = default;

        /// Starts reading @p sources
        void Connect(AgentChangeSources sources);

        /// Forgets the sources and every card
        void Reset();

        void Update();

        /// Newest first; good until the next Update(), Keep() or Revert()
        [[nodiscard]] Span<const AgentChangeGroup> GetGroups() const {
            return {_groups.data(), _groups.size()};
        }

        /// Null when no card has the id; good as long as GetGroups()
        [[nodiscard]] const AgentChangeGroup* Find(AgentChangeId id) const;

        /// The files that can only be kept, the one changed last first; good as long as GetGroups()
        [[nodiscard]] Span<const AgentFileChange> GetFiles() const {
            return {_files.data(), _files.size()};
        }

        /// Whether the last Update() found a card or a file the person has not decided on
        [[nodiscard]] bool HasPending() const {
            return !_groups.empty() || !_files.empty();
        }

        /// The person's preference to keep changes without asking
        [[nodiscard]] bool IsAutoKeep() const {
            return _autoKeep && _autoKeep();
        }

        /// Writes the preference, for the person's own control alone; the next Update() keeps what waits
        void SetAutoKeep(bool on) {
            if (_setAutoKeep) {
                _setAutoKeep(on);
            }
        }

        /// The cards and the files kept without asking, the one kept last first; the files include one an agent only rewrote, which no card and no waiting
        /// row names. A card goes when its history drops its steps; good as long as GetGroups()
        [[nodiscard]] Span<const AgentChangeGroup> GetKeptGroups() const {
            return {_keptGroups.data(), _keptGroups.size()};
        }
        [[nodiscard]] Span<const AgentFileChange> GetKeptFiles() const {
            return {_keptFiles.data(), _keptFiles.size()};
        }

        /// Empties both lists of what was kept; the content and the histories stay as they are
        void ClearKept();

        /// Whether there is anything to show: a card or a file that waits, or one that was kept without asking
        [[nodiscard]] bool HasRows() const {
            return HasPending() || !_keptGroups.empty() || !_keptFiles.empty();
        }

        /// The nodes the pending cards of the scene name, and the files an agent changed that the person has not decided on, as the last Update() read them
        [[nodiscard]] size_t CountChangedNodes() const {
            return _changedNodes;
        }
        [[nodiscard]] size_t CountChangedFiles() const {
            return _changedFiles;
        }

        /// Whether a pending card of the scene names any node
        [[nodiscard]] bool HasNodeChanges() const;

        /// Whether a pending card changed the node of @p node, whatever of it
        [[nodiscard]] bool HasNodeChange(uint64_t node) const;

        /// Calls @p visit for every pending write of the component, in the order of the field paths: where several cards wrote one, with the row of the
        /// oldest, whose `before` is what stood ahead of them all. Allocates nothing, as the other lookups
        void ForEachFieldChange(uint64_t node, StringView component, uint32_t index, FunctionRef<void(const AgentChangeRow& row)> visit) const;

        /// The same for the rows of the document whose file is @p path, list edits and whole values among them
        void ForEachFileChange(StringView path, FunctionRef<void(const AgentChangeRow& row)> visit) const;

        /// The scene the editor shows, whose nodes the rows of a card name; null with none
        [[nodiscard]] Scene* GetActiveScene() const {
            return _activeScene ? _activeScene() : nullptr;
        }

        /// Settles the touch of a row of GetFiles(); false for a row that is not there as it was read
        bool KeepFile(uint64_t id);

        /// Moves whenever the cards were read again
        [[nodiscard]] uint64_t GetRevision() const {
            return _revision;
        }

        /// Keep() and KeepFile() of everything GetGroups() and GetFiles() hold, past the caps of `editor_changes` too; answers how many were kept
        size_t KeepAll();

        /// Marks the steps of the card kept and dismisses the marks of its fields (TouchHighlights); false for a card that is not there as it was read
        bool Keep(AgentChangeId id);

        /// Moves the history below the card, whose steps stay in redo, and dismisses the marks; `Blocked` for a card whose `block` says why
        [[nodiscard]] AgentSettleResult Revert(AgentChangeId id);

    private:
        /// Everything the cards are read from: they are read again when one of these moved
        struct Key {
            uint64_t version = 0;
            uint64_t scene = 0;  ///< the runtime id of the root of the active scene, 0 for none
            bool openGroup = false;
            bool remote = false;
            bool trial = false;
            uint64_t documents = 0;  ///< StampDocuments()
            uint64_t files = 0;      ///< ControlFileTouches::GetVersion()

            [[nodiscard]] bool operator==(const Key&) const = default;
        };

        /// A row by the place a panel looks it up at
        struct Marked {
            StringView path;  ///< of a document's row; empty for the scene's
            const AgentChangeRow* row = nullptr;
            size_t age = 0;  ///< grows from the oldest card
        };

        /// Makes _marked of the cards
        void IndexRows();

        /// Settles the touch of the file of a card that was just decided, unless another card of it waits; @p path as the card's, empty for the scene
        void SettleDecidedFile(const String& path);

        /// Settles the touches that only saves made and whose file no card names. Not in a Play, which has set the earlier cards of the scene aside
        void SettleSaves(const Key& key);

        /// Moves with the history of every document a client wrote, and with its closing
        [[nodiscard]] uint64_t StampDocuments() const;

        void Read(Scene* scene, const Key& key);
        void ReadScene(Scene* scene, const Key& key);
        void ReadDocuments(const Key& key);
        void ReadFiles();

        /// Keeps every card and settles every agent's touch that waits, and lists them as kept
        void KeepWithoutAsking();

        /// Drops the kept cards whose steps their history no longer holds
        void PruneKept(const Key& key);

        SceneEditHistory* _history = nullptr;
        SceneProvider _activeScene;
        MoveOnlyFunction<String()> _sceneFile;
        ContentDocuments* _documents = nullptr;
        ControlFileTouches* _touches = nullptr;
        Vector<AgentChangeGroup> _groups;
        Vector<AgentFileChange> _files;
        MoveOnlyFunction<bool()> _autoKeep;
        MoveOnlyFunction<void(bool)> _setAutoKeep;
        Vector<AgentChangeGroup> _keptGroups;
        Vector<AgentFileChange> _keptFiles;
        bool _keepingWithoutAsking = false;  ///< a Keep() inside reads the cards again, which must not start over
        Vector<Marked> _marked;              ///< the rows of _groups sorted by place, one per place; good as long as _groups
        size_t _changedNodes = 0;
        size_t _changedFiles = 0;
        Optional<Key> _key;  ///< of the last reading; empty before the first
        uint64_t _revision = 0;
    };

}  // namespace BECore
