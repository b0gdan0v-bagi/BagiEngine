#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>

namespace BECore {

    class IUndoTarget;

    /// A state a history can bring its document to, as the cells of a row: the one after a step, or the one ahead of the oldest step held
    struct HistoryRow {
        BE_CLASS(HistoryRow)

        BE_REFLECT_FIELD String label;
        /// Marks the state the document is in and the ones that were undone; empty for the others
        BE_REFLECT_FIELD String mark;
        /// The position of `CommandHistory`: what the row's button passes to `history.jump`
        BE_REFLECT_FIELD String position;
        /// False for the state the document is in, and for every row while it takes no steps
        BE_REFLECT_FIELD bool canJump = false;
        /// A table colours a cell only through a field of its row
        BE_REFLECT_FIELD PanelTextStyle style = PanelTextStyle::Normal;
    };

    /// A restore point of the project's files, newest first
    struct HistoryPointRow {
        BE_CLASS(HistoryPointRow)

        /// What the row's button passes to `history.restore`
        BE_REFLECT_FIELD String point;
        BE_REFLECT_FIELD String time;
        /// Client text, as `label` is
        BE_REFLECT_FIELD String author;
        BE_REFLECT_FIELD String label;
        /// How many files the point changed
        BE_REFLECT_FIELD String files;
        BE_REFLECT_FIELD bool canRestore = false;
    };

    /// A file a restore of the asked point would change
    struct HistoryFileRow {
        BE_CLASS(HistoryFileRow)

        /// What the row's button passes to `history.restoreFile`
        BE_REFLECT_FIELD String path;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String change;
        BE_REFLECT_FIELD bool canRestore = false;
    };

    /// What `HistoryPanel.xml` binds to
    struct HistoryPanelView {
        BE_CLASS(HistoryPanelView)

        /// The target names a document
        BE_REFLECT_FIELD bool hasDocument = false;
        /// The line that says whose steps these are, empty without a document
        BE_REFLECT_FIELD String document;
        /// The history holds a step
        BE_REFLECT_FIELD bool hasRows = false;
        /// Oldest first, empty without a step
        BE_REFLECT_FIELD Vector<HistoryRow> rows;

        /// The open project keeps restore points; `filesOff` says why not
        BE_REFLECT_FIELD bool hasHistory = false;
        BE_REFLECT_FIELD String filesOff;
        /// The last point was not made, or lacks entries that cannot be read; empty otherwise
        BE_REFLECT_FIELD String captureProblem;
        BE_REFLECT_FIELD bool hasCaptureProblem = false;
        BE_REFLECT_FIELD bool hasPoints = false;
        BE_REFLECT_FIELD Vector<HistoryPointRow> points;
        /// Why no point can be restored now, empty while one can
        BE_REFLECT_FIELD String blocked;
        BE_REFLECT_FIELD bool isBlocked = false;
        /// What the last restore did, or why one was not asked about
        BE_REFLECT_FIELD String outcome;
        BE_REFLECT_FIELD bool hasOutcome = false;

        /// The restore question is open
        BE_REFLECT_FIELD bool asking = false;
        BE_REFLECT_FIELD String question;
        BE_REFLECT_FIELD Vector<HistoryFileRow> changes;
        BE_REFLECT_FIELD bool hasChanges = false;
        /// Why the asked restore is refused
        BE_REFLECT_FIELD String refusal;
        BE_REFLECT_FIELD bool isRefused = false;
        BE_REFLECT_FIELD bool canConfirm = false;
    };

    /**
     * @brief The model of the History panel asset: the steps of the undo target (`EditorUndoRegistry`), whichever document that is, and the restore
     * points of the project's files (`ProjectHistorySession`).
     *
     * `history.jump` takes a row's position as the argument and undoes or redoes the target up to it; it does nothing for an argument that is no position of
     * the history, and while the target takes no steps. `history.restore` takes a point's number and opens a question that lists what would change;
     * `history.restoreConfirm` and `history.restoreFile` answer it, and are nothing while it is closed or refused. The view is made again only when the target, its history, whether it takes steps or
     * the name of its document changed, and the points only when the session's revision or what blocks a restore did, so a frame with nothing new allocates nothing.
     */
    class HistoryPanelModel : public IPanelModel {
        BE_CLASS(HistoryPanelModel)
    public:
        HistoryPanelModel() = default;

        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        [[nodiscard]] const HistoryPanelView& GetView() const {
            return _view;
        }

    private:
        void RebuildView(const IUndoTarget& target);
        void UpdateFiles();
        void RebuildPoints();
        void Ask(uint64_t point);
        void Restore(Span<const String> paths);
        void CloseQuestion();
        void SetOutcome(StringView text);

        HistoryPanelView _view;
        // What the view was made from
        String _builtDocument;
        uint64_t _builtTarget = 0;  ///< the registry's revision, which starts above this
        uint64_t _builtVersion = 0;
        bool _builtTakesSteps = false;
        uint64_t _builtRevision = 0;  ///< the session's, which starts above this
        StringView _builtBlock;       ///< a view of a literal or of the session's off reason
        uint64_t _asked = 0;
    };

}  // namespace BECore
