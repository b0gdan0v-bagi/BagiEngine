#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class ControlService;

    /// Error codes of `ui_tree`, `ui_click` and `ui_type` (the protocol part that is not shared with other methods; the common ones are in ControlErrors)
    namespace UIControlErrors {
        inline constexpr StringView kNoScene = "no_scene";
        inline constexpr StringView kNotFound = "not_found";
        inline constexpr StringView kNotClickable = "not_clickable";
        inline constexpr StringView kNotTextField = "not_text_field";
        inline constexpr StringView kNoFocus = "no_focus";
    }  // namespace UIControlErrors

    /**
     * @brief Registers the control API methods that look at the in-game UI, press its buttons, type into its fields and press Back: `ui_tree`, `ui_click`, `ui_type` and `ui_back`.
     *
     * All but `ui_back` work on the canvases (`UICanvasComponent`) of the active scene, by the layout of their last draw, so a client that wants the rects of this
     * moment `step`s a frame first. Handlers run at frame stage 1b, before this frame's draw.
     *
     * | Method | Params | Result |
     * |--------|--------|--------|
     * | ui_tree  | none | {"scene", "canvases": [Canvas], "windows": {"stack": [id, the top last], "queue": [{"window", "value"}]}} |
     * | ui_click | {"name": element name, "canvas": node name (optional), "index": item of a list (optional), "at": 0..1 (optional), "node"?, "expand"?: bool, "select"?, "rename"?: bool} |
     * {"clicked", "canvas", "x", "y", "consumed", "takenBy", "action"?, "value"?, "node"?, "index"?, "expanded"?}; errors `no_scene`, `not_found`, `not_clickable`, `invalid_params`,
     * `no_active_app` (`FailClickWhileEditing`) |
     * | ui_type  | {"name"?, "canvas"?, "index"?, "clear"?: bool, "text"?, "keys"?: [key name]} | {"canvas", "element", "focused", "text"}; errors `no_scene`, `not_found`, `not_clickable`,
     * `not_text_field`, `no_focus`, `invalid_params` |
     * | ui_back  | none | {"taken"}; error `no_active_app` (`FailClickWhileEditing`) |
     *
     * `ui_back` is the Back of a phone (`AppLifecycle::OfferBack`): a focused text field loses the focus, else the top window that a canvas shows closes, else the app's handlers are asked, then
     * `InputEvents::BackEvent` is delivered; a Back nobody takes quits nothing. "windows" is `UIWindows` at this moment, also the ids that no canvas shows; the layers and their `WindowDim` element
     * are in "elements" in draw order, as of the last draw.
     *
     * Canvas: {"node", "space", "visible", "modal", "inputEnabled", "takesInput", "inputOrder", "laidOut"} and, once laid out, "scale" (output pixels per UI
     * unit), "bounds", "safeBounds", "contentBounds" (rects in UI units), "elements" (the tree) and "issues" (the layout validator's findings: {"kind",
     * "element", "other", "rect"}). A canvas that was never drawn has no layout, so it has the structure of the tree and no rects. "regions" (the set the game published with `SetRegion`:
     * [{"name", "rect"}] in canvas units, sorted by name, `[]` when none) is there also before the first draw.
     * Element: {"type", "name", "visible", "interactive" (a button, or an element with a `UIInputClicker`), "blocksInput", "hovered", "pressed", "rect" (UI units of the canvas), "outputRect" (render
     * output pixels, the pixels of a `screenshot`), "children", "truncated" (true on an element at the depth cap, whose children are left out), "clipped" (true on an element whose rect is cut
     * away whole by the scroll views above it: it is "visible" and nobody sees it)}; a scroll view adds, once laid out, "scroll": {"axis", "offset", "maxOffset", "contentExtent", "viewExtent",
     * "moving", "snap"} (canvas units along "axis", as of this moment; the rects are those of the last draw, or of the last scroll from code); plus, for an element made of components
     * (`UIElement::components`; a text, a picture, a button, a toggle and a slider are not classes): "components" (the type names in list order, only when it has any), "text" (the
     * `UITextComponent`'s, as shown), "icon" (the sprite of its `UIImageComponent`; an element with a `UIInputClicker` and none of its own takes them from the first descendant that has one, not going
     * through another clicker: the caption and the icon child of a button), "tooltip" (its `UITooltipComponent`'s source) and, with a `UIInputClicker`, "action", "disabled" (the clicker's flag or its
     * group's: whether a click does anything), "value" (what the click emits with the action; "" for a plain button) and "selected" (a segment of a choice group that the bound variable names), and
     * "bind" (the variable), "selectedValue" (its value:
     * "" when unset) and "disabled" for a `UISegmented`. The value controls add: for a toggle (the row with a `UIToggleComponent`; "text" is its caption, from its first descendant with a text)
     * "bind", "onValue", "offValue", "checked" (the variable equals `onValue`), "action" (the component's own, not the empty one of the row's clicker) and "disabled"; for a `UIProgressBar` "bind",
     * "minValue", "maxValue" and "fraction" (0..1, how much is filled); for a `UIDropdown` ("text" is the header as shown, the chosen option or the placeholder) "bind", "selectedValue", "open" (the
     * list is open), "action" and "disabled", and its options are its children (elements with a `UIInputClicker`, each with "value" and "selected", hidden, with no rect, while the list is closed);
     * for a slider (an element with a `UISliderComponent`) "bind", "minValue", "maxValue", "step", "sliderValue" (a number: the variable as the slider reads it, clamped, the minimum when unset),
     * "fraction" (0..1, where the thumb stands), "action" and "disabled". (A slider has no "value" in the tree: its number is "sliderValue"; the `ui_click` answer's "value" is the text that the click
     * emits. A button's "value" is its text in both.) A rect is {"x","y","w","h"}. An element is visible when its rect is not empty.
     *
     * **Touch controls.** A `UITouchStickComponent` adds "axisX", "axisY" ("" for none) and "disabled", a `UITouchButtonComponent` "action" and "disabled", a `UITouchLookComponent` "sensitivity" and
     * "disabled". `ui_click` presses and releases within one call, so it answers a touch button's "action" (empty when disabled or not in the input map) with an empty "value"; a clicker beside any of
     * the three emits nothing. It moves nothing on a look area: that takes `drag_at` over it, then `step`.
     *
     * **Window buttons** (a `UIWindowButtonComponent`): "window": {"open", "close"}, "" for the one it leaves alone.
     *
     * **Lists** (`UIListView`). Only the items near the view exist, so a list's "children" are those, never its item template. A list adds "list": {"bind", "count", "first", "shown",
     * "columns"} (as of the last layout: "shown" items from item "first" of "count" exist, "columns" side by side) and the root element of each item "index". `ui_click` and `ui_type` take
     * "index": "name" is then looked for inside that item of a list whose template has an element of that name (the item itself may be the target). `not_clickable` when the list does not
     * show the item (the message says which it shows: turn `wheel_at` over it, `step`, ask again), `not_found` when no such list has that many items. Without "index" a name that every item
     * has takes the first clickable one in index order. `ui_type` refuses "index" without "name".
     *
     * **Tree views** (`UITreeView`). A tree view is a list of its visible rows: beside "list" it adds "treeView": {"multiSelect", "renaming"?: the node whose row shows the rename field}, and each row
     * says "node" (its key), "depth", "selected" (as the data is now) and, for a node with children, "expanded". `ui_click` with "node" takes the tree's "name": it expands the node's ancestors,
     * scrolls its row into view and presses the row right of its indent ("at" runs over that part), or, with one of "expand" (sets the expansion), "select" ("add", "remove", "toggle", "range": a
     * modified click) and "rename" (true: then `step`, `ui_type` with no name), does that and presses nothing. "action" and "value" are those of the choice (the row's own clicker is not in them),
     * "index" is the node's row. `invalid_params` for "node" with "index", two of the three, or one without "node"; `not_found` for a node the tree does not have; `not_clickable` for a tree
     * that is hidden or disabled and for a node that cannot be renamed.
     *
     * **Tables** (`UITable`). A table adds "table": {"columns": [{"name", "width", "resizable", "sortKey"?, "sort"?: "asc" or "desc"}]}, a column per header cell: "width" as of the last layout (0
     * for a hidden column), "sort" the column `sortBind` names now. Its children are the header row and, as a list, the rows, each with "index"; a header cell and a row cell say "column", the
     * name of theirs. A sortable header cell and, with a `selectionBind`, a row say "selected" whether or not they have a clicker. `ui_click` with "index" presses inside that row as in an item
     * of a list, without it a header cell; a message about the rows names the table. A column is resized by `drag_at` from just inside the right edge of its header cell.
     *
     * `selected` and `selectedValue` are those of **this moment**: `ui_tree` calls `UISegmented::SyncChildren()` on every group before it describes the
     * segments, and `UITable::SyncState()` on every table, so a variable that the game set since the last draw is already in the answer (the rects are still those of the last draw). So are `checked`,
     * `value` and `fraction` of the toggle, the slider and the progress bar: they read the variable when asked, no draw or `Sync` call is needed.
     *
     * `ui_click` presses the left mouse button on the middle (or at "at") of the first visible, interactive element of that name (in the scene's node order, or only on
     * the node named by "canvas") as a user would: a mouse move, the press and the release go through `CoreManager::GetUIInput()`, so a modal canvas above takes
     * the click, a scene target (`ClickableComponent`) drawn above the canvas takes it before the element (the target emits its action and the element gets nothing) and a click that no handler takes
     * reaches game code. `not_found`: no element has the name; `not_clickable` (the message says why): the ones that do are hidden, not interactive (a progress bar always), scrolled out of view (the
     * message names the scroll view to turn `wheel_at` over), under the shown bar of a scroll view at that point, covered by another element of their canvas, locked by a running transition (the
     * element's or the canvas's show: `step` until it ends), or in a canvas that takes no input. Of an element that scroll views show in part, the press lands on that part: "at" is moved into it.
     * "consumed" says whether a handler took the press and "takenBy" which one: "element" (the element's own canvas), "target" (a handler above it, a scene target or another canvas: "action" and
     * "value" are then empty, the element emitted nothing) or "none". "action" and "value" (empty for a plain button) are what the control emits with the click, the pair of the `ActionEvent`; a
     * disabled control or option answers both empty (it emitted nothing), and a choice group does not change by the click: the game answers by setting the variable. A click on a dropdown's header
     * toggles the list and answers neither; one on an option of an open list answers the dropdown's "action" and the option's "value", and the list closes at the next frame (`ui_click` the header,
     * `step`, `ui_tree`, `ui_click` the option, `step`). A press elsewhere while a list is open closes it and is consumed, so "consumed" is true with "action" and "value" empty, whatever the element;
     * so is a press that only stops a coasting scroll view or takes its thumb. A toggle that emits answers its "action" and the value it asks for (`offValue` while it is on, `onValue` while it is
     * off, read before the click; both "" when disabled or without an "action"), a slider its "action" and the text of the value the press emitted (both "" when nothing was).
     *
     * "at" is a number from 0 to 1, the horizontal position of the press inside the element's rect (default 0.5; 0 and 1 are a hair inside the left and the right edge, so the
     * point still hits the element); the vertical position is always the middle. It sets a slider with one click: 0 asks for the minimum, 1 for the maximum, and the answer's
     * "value" says what that came to. Anything else (a string, null, a number outside 0..1) is `invalid_params`, checked before anything is pressed. `at` also serves the
     * covered-by check. The answer comes after the click: its handlers (an action that switches the scene) have run.
     *
     * A text field (an element with a `UITextFieldComponent`) answers in the tree "text" (its value now), "bind", "action" (the component's, emitted by Enter), "disabled", "focused", "caret" (the
     * code point before which it stands), "anchor" (the other end of a selection, only with one), "composition", "placeholder" (as shown) and "maxLength" (each only when there is one); it has no
     * "value".
     *
     * `ui_type` with a "name" finds the field as `ui_click` does, clicks it as a person would (`not_clickable` when the click gave it no focus) and puts the caret at the end; without one it
     * types into the field that holds the focus (`no_focus`; "canvas" restricts it to that node). Then "clear" empties it, "text" is typed and "keys" are pressed in order: Backspace, Delete,
     * Left, Right, Home, End, Enter, Escape, SelectAll, Shift+Left, Shift+Right, Shift+Home, Shift+End. All of it goes through `UITextInput`, as SDL's events do, so the limit and the filter
     * of the field apply; what comes after the focus was lost (Enter, Escape) is ignored. Every param is checked before anything is clicked. The answer is the field after the last key; Enter's
     * handlers have run by then.
     *
     * Not seen: the documents of `RmlUiDocumentComponent` have a DOM of their own.
     *
     * Registering twice replaces the handlers, so calling this again is harmless.
     */
    void RegisterUIControl(ControlService& service);

}  // namespace BECore
