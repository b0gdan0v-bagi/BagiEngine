#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Widgets/PanelAssets/PanelElement.h>

namespace BECore {

    /// How the editor opens the window of an asset: `Docked` in the dock space, `Floating` never docked, `Dialogs` a host with no visible window that draws the popups of a
    /// tool whose own window is hand-written, `Bar` a host with no window that a hand-written window draws into (a menu bar or a toolbar). A `Dialogs` or `Bar` asset is
    /// always open, so it must say `open="true"`, and its `command` is not used (nothing shows or hides it); only a `Bar` asset may hold menus
    CORE_ENUM(PanelWindowKind, uint8_t, Docked, Floating, Dialogs, Bar)

    /// Where the editor puts the window of a panel until the person moves it: the column on the left or on the right, under the viewport or a window of its own.
    /// `Default` follows the window kind: a `Floating` asset gets `Window`, a `Docked` one `Bottom`
    CORE_ENUM(PanelPlace, uint8_t, Default, Left, Bottom, Window, Right)

    /// A named source of a panel: `model` is the text the editor resolves to a model object (here it is only a text)
    struct PanelSource {
        BE_CLASS(PanelSource)

        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String model;
    };

    /**
     * @brief The root of a panel file (`config/panels/<Name>Panel.xml`): a panel described as data
     *
     * Read by `LoadPanelAsset`, which reports every problem as data; an asset that has issues is still safe to hold, but a panel
     * shows the issues and not the asset. `command` is the editor command that toggles the panel, `open` its state at start. `category` is the menu folder of the
     * panel (a name of the editor's command categories, empty for none); it is optional so a game's assets load as they are, and only a `Docked` or `Floating` asset may name one.
     * `description`, `tab`, `icon`, `place` and `pin` are what the editor's tabs and list of panels show of a `Docked` or `Floating` panel, all optional
     */
    class PanelAsset : public RefCounted {
        BE_CLASS(PanelAsset)
    public:
        BE_REFLECT_FIELD String id;
        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD String titleBind;  ///< a text field whose value replaces `title` in the window title; the window keeps its id
        BE_REFLECT_FIELD String command;
        BE_REFLECT_FIELD String category;
        BE_REFLECT_FIELD String description;  ///< one sentence on what the panel does, for a person choosing among them
        BE_REFLECT_FIELD String tab;          ///< the short label of its tab; empty: `title`
        BE_REFLECT_FIELD String icon;         ///< a Lucide name of the editor's icon table
        BE_REFLECT_FIELD PanelPlace place = PanelPlace::Default;
        BE_REFLECT_FIELD uint32_t pin = 0;  ///< its order among the tabs that are always there; 0: not pinned
        BE_REFLECT_FIELD bool open = false;
        BE_REFLECT_FIELD PanelWindowKind window = PanelWindowKind::Docked;
        BE_REFLECT_FIELD float width = 0.0f;
        BE_REFLECT_FIELD float height = 0.0f;
        BE_REFLECT_FIELD Vector<PanelSource> sources;
        BE_REFLECT_FIELD Vector<IntrusivePtr<PanelElement>> elements;
    };

}  // namespace BECore
