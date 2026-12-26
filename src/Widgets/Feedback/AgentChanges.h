#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/Singleton.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class SceneEditHistory;

    /// Names one card: the serials of the first and the last step of its run, so a run that grew or lost a step is another card
    struct AgentChangeId {
        uint64_t first = 0;
        uint64_t last = 0;

        [[nodiscard]] bool operator==(const AgentChangeId&) const = default;
    };

    /// What one card changed of one thing: a field over the whole run, or a node, a component or a list element that came, went or moved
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
        Vector<AgentChangeRow> rows;    ///< in the order the run first touched them
        Vector<AgentChangeLine> lines;  ///< CollapseAgentChanges of the rows
        bool mixed = false;             ///< an edit of the person is inside, which a revert takes back too
        bool saved = false;             ///< the saved file holds some of it: a revert changes the editor's content alone until a save
        AgentRevertBlock block = AgentRevertBlock::None;
        size_t firstStep = 0;  ///< its place in the history at the time of the reading
        size_t stepCount = 0;
    };

    CORE_ENUM(AgentSettleResult, uint8_t, Done, Stale, Blocked)

    /**
     * @brief What agents changed in the scene and the person has not decided on yet, read off the edit history. No ImGui.
     *
     * Nothing is recorded beside the history: an undo takes a card away and a redo brings it back, and whatever drops the steps (another scene, a reload, a
     * restart of the editor) drops the cards, the content staying as it is. Update() reads the history only when something that shows moved, and otherwise
     * allocates nothing. The contract: `CLAUDE.md` of this folder, "Agent changes". Main thread only.
     */
    class AgentChanges : public Singleton<AgentChanges> {
    public:
        AgentChanges() = default;

        /// Starts reading @p history, which must live until Reset(); @p activeScene answers the scene the editor shows, or null
        void Connect(SceneEditHistory& history, SceneProvider activeScene);

        /// Forgets the history and every card
        void Reset();

        void Update();

        /// Newest first; good until the next Update(), Keep() or Revert()
        [[nodiscard]] Span<const AgentChangeGroup> GetGroups() const {
            return {_groups.data(), _groups.size()};
        }

        /// Null when no card has the id; good as long as GetGroups()
        [[nodiscard]] const AgentChangeGroup* Find(AgentChangeId id) const;

        /// Moves whenever the cards were read again
        [[nodiscard]] uint64_t GetRevision() const {
            return _revision;
        }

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

            [[nodiscard]] bool operator==(const Key&) const = default;
        };

        void Read(Scene* scene, const Key& key);

        SceneEditHistory* _history = nullptr;
        SceneProvider _activeScene;
        Vector<AgentChangeGroup> _groups;
        Optional<Key> _key;  ///< of the last reading; empty before the first
        uint64_t _revision = 0;
    };

}  // namespace BECore
