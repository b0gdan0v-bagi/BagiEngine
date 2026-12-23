#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/EditorLayout/PhoneLayoutModel.h>
#include <Widgets/PanelAssets/IPanelModel.h>

namespace BECore {

    /**
     * @brief The model of the Phone bar (an asset of the window kind `Bar`): the panels the bar lists and the title of the current page
     *
     * Every panel the editor has that the Phone layout does not hide is listed, open or not, in the order of `PhonePanelTable`. `phone.open` shows the panel
     * the argument names as the page and opens it when it is closed; it does nothing for a Hidden or unknown id. The play, undo and redo flags of the bar
     * come from `MainToolbarModel` and `MainMenuModel`, which the same asset lists as sources. With no host the list is empty.
     */
    class PhoneBarModel : public IPanelModel {
        BE_CLASS(PhoneBarModel)
    public:
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        [[nodiscard]] const PhonePagesView& GetView() const {
            return _view;
        }

    private:
        PhonePagesView _view;
        // Kept between frames: Update runs every frame and must not allocate once their storage has grown
        Vector<PoolString> _panels;
        Vector<PoolString> _offered;
        // What the rows of `_view` were made from: a row's strings are made again only when one of these moves
        Vector<PoolString> _listed;
        PoolString _listedCurrent;
    };

}  // namespace BECore
