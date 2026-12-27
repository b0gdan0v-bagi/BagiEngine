#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class AgentChanges;
    class ControlService;

    namespace AgentChangesControlErrors {
        /// `editor_change_settle`: no card or file row has the id now
        inline constexpr StringView kUnknownChange = "unknown_change";
        /// `editor_change_settle`: the revert is not done, and the message says why
        inline constexpr StringView kRevertBlocked = "revert_blocked";
    }  // namespace AgentChangesControlErrors

    /// The most cards `editor_changes` carries, the most rows of each and the most file rows; a longer list says so
    inline constexpr size_t kMaxChangeGroups = 20;
    inline constexpr size_t kMaxChangeRows = 20;
    inline constexpr size_t kMaxChangeFiles = 50;

    // The answers of `editor_changes` and `editor_change_settle`. Their texts are views into the cards and the locals of the handler while the answer is written

    struct AgentChangeRowAnswer {
        BE_CLASS(AgentChangeRowAnswer)

        BE_REFLECT_FIELD TextView action;
        /// `before` and `after` are present for a write of one value
        BE_REFLECT_FIELD Optional<TextView> after;
        BE_REFLECT_FIELD Optional<TextView> before;
        BE_REFLECT_FIELD Optional<TextView> component;
        /// Which of the class on the node; absent for the first
        BE_REFLECT_FIELD Optional<uint32_t> componentIndex;
        /// Present (true) when `before` or `after` lacks a part
        BE_REFLECT_FIELD Optional<bool> cut;
        /// Absent for a node or a component that came, went or moved
        BE_REFLECT_FIELD Optional<TextView> field;
        BE_REFLECT_FIELD Optional<TextView> label;
        /// The node's path, the name alone of a removed node; absent in a document's card
        BE_REFLECT_FIELD Optional<TextView> node;
    };

    struct AgentChangeRevertAnswer {
        BE_CLASS(AgentChangeRevertAnswer)

        BE_REFLECT_FIELD bool possible = false;
        BE_REFLECT_FIELD Optional<TextView> why;
    };

    struct AgentChangeGroupAnswer {
        BE_CLASS(AgentChangeGroupAnswer)

        BE_REFLECT_FIELD TextView author;
        /// The document whose history holds the run; absent for the scene's
        BE_REFLECT_FIELD Optional<TextView> document;
        BE_REFLECT_FIELD TextView id;
        /// Present (true) for a card kept without asking
        BE_REFLECT_FIELD Optional<bool> kept;
        BE_REFLECT_FIELD AgentChangeRevertAnswer revert;
        BE_REFLECT_FIELD ArenaVector<AgentChangeRowAnswer> rows;
        /// Every row of the card, the cut ones too
        BE_REFLECT_FIELD uint64_t total = 0;
        BE_REFLECT_FIELD ArenaVector<TextView> warnings;
    };

    struct AgentChangeFileAnswer {
        BE_CLASS(AgentChangeFileAnswer)

        BE_REFLECT_FIELD TextView author;
        BE_REFLECT_FIELD TextView id;
        /// Present (true) for a row kept without asking
        BE_REFLECT_FIELD Optional<bool> kept;
        BE_REFLECT_FIELD TextView path;
    };

    /// `editor_changes`
    struct AgentChangesAnswer {
        BE_CLASS(AgentChangesAnswer)

        /// Present (true) while the person keeps changes without asking
        BE_REFLECT_FIELD Optional<bool> autoKeep;
        BE_REFLECT_FIELD ArenaVector<AgentChangeFileAnswer> files;
        BE_REFLECT_FIELD ArenaVector<AgentChangeGroupAnswer> groups;
        /// Every card, the cut ones and the kept ones too
        BE_REFLECT_FIELD uint64_t total = 0;
        /// Present (true) when cards or file rows were left out
        BE_REFLECT_FIELD Optional<bool> truncated;
    };

    /// `editor_change_settle`
    struct AgentChangeSettledAnswer {
        BE_CLASS(AgentChangeSettledAnswer)

        BE_REFLECT_FIELD TextView action;
        BE_REFLECT_FIELD TextView id;
    };

    /// `editor_change_settle` with `all`
    struct AgentChangesKeptAnswer {
        BE_CLASS(AgentChangesKeptAnswer)

        BE_REFLECT_FIELD TextView action;
        /// The cards and file rows kept
        BE_REFLECT_FIELD uint64_t kept = 0;
    };

    /**
     * @brief Registers `editor_changes` and `editor_change_settle` over @p changes on @p service (`.claude/rules/control-editor-api.md`)
     *
     * A client reads and settles the list the person sees. @p changes has to be connected and to outlive the registration, which
     * `UnregisterAgentChangesControl` ends.
     */
    void RegisterAgentChangesControl(ControlService& service, AgentChanges& changes);

    void UnregisterAgentChangesControl(ControlService& service);

}  // namespace BECore
