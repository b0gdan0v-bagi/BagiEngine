#pragma once

#include <BECore/Migrate/XmlTextDocument.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <expected>

/// What the steps that compose a class into an element with components write with. A change here changes what those frozen steps write
namespace BECore::Migrate {

    class MigrationContext;

    inline constexpr StringView kComposedType = "UIElement";

    /// An attribute to write; the value is the text between the double quotes
    struct WrittenAttribute {
        StringView name;
        String value;
    };
    using WrittenAttributes = Vector<WrittenAttribute>;
    /// A component to write: its type and attributes
    using WrittenComponent = Pair<StringView, WrittenAttributes>;

    /// The value of an attribute as it can be written between double quotes: as it stands in the file when it can be (line breaks and tabs as the spaces they read as), else escaped
    [[nodiscard]] String AttributeValueText(const XmlTextElement& element, StringView name);
    /// Whether the element has the attribute and its value is not empty
    [[nodiscard]] bool HasValue(const XmlTextElement& element, StringView name);
    /// Appends those of @p names the element has, in the order of @p names
    void AppendGiven(WrittenAttributes& out, const XmlTextElement& element, Span<const StringView> names);

    /// The attributes of a text, which a `UITextComponent` has under the same names, in the order they are written
    [[nodiscard]] Span<const StringView> TextAttributeNames();
    /// The text attributes of the element, plus each of @p defaults (name, value) that the element does not name
    [[nodiscard]] WrittenAttributes TextAttributesOf(const XmlTextElement& element, Span<const Pair<StringView, StringView>> defaults);
    /// The attributes of a stack that the element has, as `a, b`; empty when none
    [[nodiscard]] String StackAttributesOf(const XmlTextElement& element);

    /// Removes every attribute that @p moved says leaves the element
    void RemoveAttributes(XmlTextElement& element, FunctionRef<bool(StringView)> moved);

    /// The fragment of a child element with one component
    [[nodiscard]] String ChildElementText(const WrittenAttributes& attributes, StringView component, const WrittenAttributes& componentAttributes);
    /// Adds `<components>` as the first child of the element
    std::expected<void, XmlTextError> AddComponents(XmlTextElement& element, Span<const WrittenComponent> components);
    /// Adds `<children>` with the elements of @p fragments after the content of the element
    std::expected<void, XmlTextError> AddChildElements(XmlTextElement& element, Span<const String> fragments);

    /**
     * @brief What the variant `<set>` elements of each canvas name, by the element they name
     *
     * A canvas is read once: composing adds no `<set>`, and a walk for each element is quadratic in a large file.
     */
    class VariantOverrides {
    public:
        explicit VariantOverrides(XmlTextDocument& document) : _document(document) {}

        /// Why @p element cannot lose the attributes @p moved names: a `<set>` of its canvas writes one on @p name. Nothing when
        /// none does, or for an element without a name
        [[nodiscard]] Optional<String> Refusal(XmlTextElement& element, StringView label, const String& name, FunctionRef<bool(StringView)> moved);

    private:
        using ByElement = HashMap<String, Vector<String>>;

        const Vector<String>& AttributesSetOn(XmlTextElement& canvas, const String& name);

        XmlTextDocument& _document;
        HashMap<const XmlTextElement*, ByElement> _canvases;
    };

    /// Reports what composing @p element made of it, or fails it when the model refused an edit
    void ReportComposed(MigrationContext& context, const XmlTextElement& element, StringView label, StringView name, const std::expected<String, XmlTextError>& became);

}  // namespace BECore::Migrate
