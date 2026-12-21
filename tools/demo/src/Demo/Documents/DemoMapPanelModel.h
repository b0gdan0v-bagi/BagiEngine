#pragma once

#if BE_WITH_EDITOR

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>

namespace BECore::Demo {

    /// What `DemoMapPanel.xml` binds to
    struct DemoMapPanelView {
        BE_CLASS(DemoMapPanelView)

        /// A map is open
        BE_REFLECT_FIELD bool open = false;
        /// The name, with a mark while there are unsaved changes
        BE_REFLECT_FIELD String title;
        /// The rows of the map, one line each
        BE_REFLECT_FIELD String rows;
        BE_REFLECT_FIELD String brush;
    };

    /**
     * @brief The model of the map's panel: it only shows `DemoMapDocument`
     *
     * The panel's buttons name commands the document declares, which the editor runs itself, so the model takes none. The view is made again only when the
     * document changed.
     */
    class DemoMapPanelModel : public IPanelModel {
        BE_CLASS(DemoMapPanelModel)
    public:
        DemoMapPanelModel() = default;

        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView /*id*/, StringView /*argument*/) override {
            return false;
        }

        [[nodiscard]] const DemoMapPanelView& GetView() const {
            return _view;
        }

    private:
        DemoMapPanelView _view;
        uint64_t _builtRevision = 0;
    };

}  // namespace BECore::Demo

#endif  // BE_WITH_EDITOR
