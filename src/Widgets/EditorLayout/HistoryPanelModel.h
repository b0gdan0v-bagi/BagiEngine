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
    };

    /**
     * @brief The model of the History panel asset: the steps of the undo target (`EditorUndoRegistry`), whichever document that is.
     *
     * `history.jump` takes a row's position as the argument and undoes or redoes the target up to it; it does nothing for an argument that is no position of
     * the history, and while the target takes no steps. The view is made again only when the target, its history, whether it takes steps or the name of its
     * document changed, so a frame with nothing new allocates nothing.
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

        HistoryPanelView _view;
        // What the view was made from
        String _builtDocument;
        uint64_t _builtTarget = 0;  ///< the registry's revision, which starts above this
        uint64_t _builtVersion = 0;
        bool _builtTakesSteps = false;
    };

}  // namespace BECore
