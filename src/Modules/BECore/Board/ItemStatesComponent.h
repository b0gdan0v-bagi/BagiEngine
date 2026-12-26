#pragma once

#include <BECore/Animation/Easing.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// One thing a view state writes into an instance of its prefab
    struct ItemStateOverride {
        BE_CLASS(ItemStateOverride)

        BE_REFLECT_FIELD PoolString node;       ///< a node path below the root of the item (`SceneNodePath.h`); empty: the root
        BE_REFLECT_FIELD PoolString component;  ///< the type name; empty: the override says whether the node is visible
        BE_REFLECT_FIELD PoolString property;   ///< a reflection path in the component (`color`, `color.a`); empty for the visibility
        BE_REFLECT_FIELD String value;          ///< as a file writes it; `true` or `false` for the visibility, `r,g,b,a` for a color
    };

    /// A way an item can look (selected, in danger: any name), which a view or a mark of the board puts it in
    struct ItemState {
        BE_CLASS(ItemState)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD float duration = 0.0f;  ///< seconds of the way in and of the way out; zero or less: at once
        BE_REFLECT_FIELD EaseType ease = EaseType::QuadInOut;
        BE_REFLECT_FIELD float offsetX = 0.0f;  ///< moves the item from its place, along its own axes: -y lifts an item that is not turned up the screen
        BE_REFLECT_FIELD float offsetY = 0.0f;
        BE_REFLECT_FIELD float offsetZ = 0.0f;
        BE_REFLECT_FIELD float scale = 1.0f;  ///< a factor on the scale the item has in its place
        BE_REFLECT_FIELD Vector<ItemStateOverride> set;
    };

    /**
     * @brief The view states of an item, declared on the root of its prefab; ItemBoardComponent applies those a view and its marks name
     *
     * Numbers and colors go from the value the instance was made with to the state's over its duration and back; every other value switches when the
     * state starts and when it has fully left. The states of an item apply in the order of this list, a later one winning, and their changes of the
     * placement add up (the scales multiply). A node listed in `hidden` is invisible unless a state shows it.
     *
     * The board reads the list of the first instance of a prefab, and checks it then: what cannot be applied is one LOG_ERROR and is left out.
     */
    class ItemStatesComponent : public IComponent {
        BE_CLASS(ItemStatesComponent, ICON = sliders - horizontal, CATEGORY = logic)
    public:
        ItemStatesComponent() = default;
        ~ItemStatesComponent() override = default;

        BE_CPP_ONLY("engine: ItemStateRun") [[nodiscard]] const Vector<ItemState>& GetStates() const {
            return _states;
        }

        /// The paths of the nodes that are invisible while no state shows them
        BE_CPP_ONLY("engine: ItemStateRun") [[nodiscard]] const Vector<PoolString>& GetHiddenNodes() const {
            return _hidden;
        }

        bool HasOnDraw() const override {
            return false;
        }
        /// What an item looks like in a state is what the view says, so there is nothing to switch off
        bool CanBeDisabled() const override {
            return false;
        }

    private:
        BE_REFLECT_FIELD Vector<ItemState> _states;
        BE_REFLECT_FIELD Vector<PoolString> _hidden;
    };

}  // namespace BECore
