#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>

namespace BECore {

    /// A state the history can bring the scene to, as the cells of a row: the one after a step, or the one ahead of the oldest step held
    struct SceneHistoryRow {
        BE_CLASS(SceneHistoryRow)

        BE_REFLECT_FIELD String label;
        /// Marks the state the scene is in and the ones that were undone; empty for the others
        BE_REFLECT_FIELD String mark;
        /// The position of `CommandHistory`: what the row's button passes to `history.jump`
        BE_REFLECT_FIELD String position;
        /// False for the state the scene is in, and for every row in remote mode
        BE_REFLECT_FIELD bool canJump = false;
        /// A table colours a cell only through a field of its row
        BE_REFLECT_FIELD PanelTextStyle style = PanelTextStyle::Normal;
    };

    /// What `HistoryPanel.xml` binds to
    struct SceneHistoryPanelView {
        BE_CLASS(SceneHistoryPanelView)

        /// The history holds a step
        BE_REFLECT_FIELD bool hasRows = false;
        /// Oldest first, empty without a step
        BE_REFLECT_FIELD Vector<SceneHistoryRow> rows;
    };

    /**
     * @brief The model of the History panel asset: the steps of the scene edit history (`CoreManager::GetSceneEditHistory()`).
     *
     * `history.jump` takes a row's position as the argument and undoes or redoes up to it in the active scene; it does nothing for an argument that is no
     * position of the history, without a scene and in remote mode. The rows are made again only when the history or the remote mode changed, so a frame
     * with nothing new allocates nothing.
     */
    class SceneHistoryPanelModel : public IPanelModel {
        BE_CLASS(SceneHistoryPanelModel)
    public:
        SceneHistoryPanelModel() = default;

        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        [[nodiscard]] const SceneHistoryPanelView& GetView() const {
            return _view;
        }

    private:
        void RebuildView(bool isRemote);
        static void JumpTo(StringView argument);

        SceneHistoryPanelView _view;
        uint64_t _builtVersion = 0;  ///< the version of the steps the view was made from
        bool _builtRemote = false;
    };

}  // namespace BECore
