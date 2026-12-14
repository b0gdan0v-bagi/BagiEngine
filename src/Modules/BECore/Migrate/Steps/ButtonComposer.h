#pragma once

#include <BECore/Types/Types.h>

/// The mapping of a `UIButton` to a composed element, shared by the steps that compose one. What it writes and refuses is in
/// `S0001UIButtonToComponents.cpp`; a segment or an option of a group maps the same way (step 2)
namespace BECore::Migrate {

    class MigrationContext;
    class XmlTextDocument;
    class XmlTextElement;

    [[nodiscard]] bool IsButtonElement(const XmlTextElement& element);
    /// A direct child of the `<children>` of a `UISegmented` or a `UIDropdown`
    [[nodiscard]] bool IsGroupChild(const XmlTextElement& button);

    /// Composes each of @p buttons (elements of @p document), or fails it with the reason; one note per button composed
    void ComposeButtons(XmlTextDocument& document, MigrationContext& context, Span<XmlTextElement* const> buttons);

}  // namespace BECore::Migrate
