/*
 * Step 2 to 3: a `UIButton` that is a segment of a `UISegmented` or an option of a `UIDropdown` becomes a composed element, like any button.
 *
 *     <element type="UISegmented" name="Language" bind="language">
 *       <children>
 *         <element type="UIButton" name="LangEn" text="English" value="en" selectedColor="..."/>
 * becomes
 *         <element type="UIElement" name="LangEn" selectedColor="...">
 *           <components>
 *             <component type="UITextComponent" text="English" align="Center" verticalAlign="Center" wrap="false"/>
 *             <component type="UIInputClicker" value="en"/>
 *           </components>
 *         </element>
 *
 * The groups find their children through `UIChoice` (a `UIButton` or an element with a `UIInputClicker`), so the composed child behaves as the `UIButton`
 * did. What moves, what stays and what is refused is step 1's (`S0001UIButtonToComponents.cpp`). Two details of a group child:
 * - an option of a `UIDropdown` has no `action` (the dropdown emits it): its clicker has `value` (and `disabled`) only;
 * - `selected` is the group's runtime flag, not a file attribute; `selectedColor` stays an attribute of the element (the style of the chosen segment) and the
 *   bar takes its accent from the caption.
 *
 * It matches only a `UIButton` whose `<children>` parent is a `UISegmented` or a `UIDropdown`: a button anywhere else is step 1's, and a file already at
 * version 2 keeps it.
 */

#include <BECore/Migrate/Steps/ButtonComposer.h>
#include <BECore/Migrate/Steps/StepFunctions.h>
#include <BECore/Migrate/XmlTextDocument.h>

namespace BECore::Migrate {

    void MigrateUIGroupChildren(XmlTextDocument& document, MigrationContext& context) {
        const Vector<XmlTextElement*> buttons = document.Root().FindAll([](const XmlTextElement& element) { return IsButtonElement(element) && IsGroupChild(element); });
        ComposeButtons(document, context, buttons);
    }

}  // namespace BECore::Migrate
