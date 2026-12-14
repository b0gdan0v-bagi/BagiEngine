/*
 * Step 1 to 2: a `UIButton` becomes a composed element, a `UIElement` with the components of a button.
 *
 *     <element type="UIButton" name="Play" text="Play" action="Go" color="..."/>
 * becomes
 *     <element type="UIElement" name="Play" color="...">
 *       <components>
 *         <component type="UITextComponent" text="Play" align="Center" verticalAlign="Center" wrap="false"/>
 *         <component type="UIInputClicker" action="Go"/>
 *       </components>
 *     </element>
 *
 * What moves:
 * - the text fields go to a `UITextComponent`, made when the button has any of them. A `UIButton` centres its text and does not wrap, a `UITextComponent`
 *   is a `UILabel` (left, top, wrapping), so the step writes `align="Center" verticalAlign="Center" wrap="false"` unless the file says otherwise;
 * - `action`, `value` and `disabled` go to a `UIInputClicker`, always made: a button is a hit target even without an action, and the clicker is what makes
 *   the element one. `interactive` is dropped for the same reason;
 * - `tooltip` becomes a `UITooltipComponent`. `iconTint`, `iconSize` and `iconPlacement` of a button with no `icon` mean nothing and are dropped;
 * - everything else (name, layout, `fontSize`, the colours of the fill and of its states, `box`, `blocksInput`, `<children>`) stays on the element.
 *
 * A button with an `icon` becomes one of two forms. The icon is an image in a child element, and a child follows the hover, press and disabled state of the
 * button it is in. `<N>` is the button's `name`; a button without one has children without. The element keeps its box, colours and style and loses `icon`,
 * `iconTint`, `iconSize`, `iconPlacement`, `text` and the other text attributes. The tint `T` of the image is `iconTint`, else `textColor` as written (a
 * token stays a token), else nothing (white).
 * - Icon only (no `text`): one child `<N>Icon`, `UIImageComponent sprite=icon tint=T`, a centred square that takes a share of the shorter side; with `iconSize`
 *   S it is S by S, no larger than the button. A `textColor` of the button stays on the element as the colour of a `UITextComponent` with no text, so that the bar of a
 *   selected button keeps its colour (the element takes the accent from it).
 * - Icon left of a caption (`text`, `iconPlacement` absent or `Left`): the button becomes a horizontal stack of `<N>Icon` (a share of the height, or S by S) and
 *   `<N>Caption` (the rest of the width, the `UITextComponent`, the `fontSize` of the button). An `iconSize` taller than the button is the one case where the
 *   stack and `UIButton`, which clamps the icon to the rect, differ.
 *
 * It does not match a `UIButton` that is a direct child of a `UISegmented` or a `UIDropdown` (step 2) nor an element already composed, so it is idempotent.
 *
 * What it refuses, naming the element:
 * - `iconPlacement="Above"` of a button with an icon and a caption: a vertical stack cannot give the icon a share of the button's height under a top
 *   padding, which changes the base of a percent;
 * - a button with an icon that has `<children>` or any of `layout`, `direction`, `spacing`, `padding`, `crossAlign`, `wrapChildren`: the form is a stack of
 *   its own children;
 * - `interactive="false"`: a composed button is always a target;
 * - a button that already has `<components>`;
 * - a variant `<set element="NAME" .../>` of the same canvas that sets an attribute that moved (a text, a clicker, a tooltip or an icon attribute, and
 *   `fontSize` of an icon-left button, whose caption is another element now): the override would name an attribute the element no longer has.
 */

#include <BECore/Migrate/Steps/ButtonComposer.h>
#include <BECore/Migrate/Steps/StepFunctions.h>
#include <BECore/Migrate/XmlTextDocument.h>

namespace BECore::Migrate {

    void MigrateUIButtons(XmlTextDocument& document, MigrationContext& context) {
        const Vector<XmlTextElement*> buttons = document.Root().FindAll([](const XmlTextElement& element) { return IsButtonElement(element) && !IsGroupChild(element); });
        ComposeButtons(document, context, buttons);
    }

}  // namespace BECore::Migrate
