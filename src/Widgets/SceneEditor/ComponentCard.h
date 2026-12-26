#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ComponentDefaults;
    class IComponent;
    class TouchHighlights;

    /// What the card of a component belongs to; every part must outlive the draw
    struct ComponentCardContext {
        ComponentDefaults& defaults;
        TouchHighlights& highlights;
        /// The runtime id of the node, the key of the marks
        uint64_t nodeId = 0;
    };

    /// What the user did with a card in this frame
    struct ComponentCardAnswer {
        /// A field changed: the body said so, "Reset" of the menu changed one, or the checkbox switched the component
        bool changed = false;
        /// "Remove" was chosen; the caller removes the component, the card changes no node
        bool remove = false;
        /// "Apply to prefab" was chosen; the caller applies, the card writes nothing
        bool applyToPrefab = false;
        /// "Move up" or "Move down" was chosen: the index SceneNode::MoveComponent takes; the card moves nothing
        Optional<size_t> moveTo;
    };

    /// The "Apply to prefab" item of the card's menu: shown for a component the node file has, enabled while a field of it was edited
    struct ComponentApplyOffer {
        bool shown = false;
        bool enabled = false;
    };

    /**
     * @brief Draws the card of one component: a section header with no fill or frame (the class icon in its category's colour, the name, the flash of a touched
     * component, a checkbox and a "..." menu) and, while it is open, what @p body draws, with a gap above the card
     *
     * The header's item label is `<glyph> <type name>##card`; of a component whose class AllowsSeveral() it is `<glyph> <type name> (<instance label>)###card`,
     * without the parentheses when the label is empty. The checkbox's ends with `##card_enabled` and the menu button's with `##card_menu`
     * (`tools/qa/bagi_qa_editor.py` reads them). The checkbox is there when the component CanBeDisabled(); a click calls SetEnabled() and
     * OnPropertyWritten("enabled") and drops the touch mark of that field. The header text of a disabled component is dimmed. The menu has
     * "Reset" (every differing field, `ComponentDefaults::ResetAll`, disabled while none can be reset; the component's marks are dropped), "Copy" (the element a
     * scene file would hold, to the engine's clipboard, with a toast that says whether it went), "Apply to prefab" (item label ends `##card_apply_prefab`; only when
     * @p apply is shown, disabled unless it is enabled), "Move up" and "Move down" (only while the node holds several of the class; each disabled at its end)
     * and "Remove". Needs a frame in progress; under `BeginDisabled` the
     * whole card is disabled. Allocates nothing in a frame with no click.
     *
     * Whether the card is open is kept per component type and its place among that type, so it holds for every node that has such a component.
     *
     * @param index Tells the cards of one window apart: the ImGui ids of the card's items and of its body are under it
     * @param apply What the menu offers of "Apply to prefab"
     * @param body Draws the fields; returns true when it changed one
     */
    ComponentCardAnswer DrawComponentCard(int index, IComponent& component, const ComponentCardContext& context, const ComponentApplyOffer& apply, FunctionRef<bool()> body);

}  // namespace BECore
