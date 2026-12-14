#include "ButtonComposer.h"

#include <BECore/Migrate/MigrationStep.h>
#include <BECore/Migrate/Steps/ElementComposer.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>

namespace BECore::Migrate {

    namespace {

        constexpr StringView kButtonType = "UIButton";
        constexpr StringView kGroupTypes[] = {"UISegmented", "UIDropdown"};

        constexpr StringView kClickerAttributes[] = {"action", "value", "disabled"};
        constexpr StringView kIconAttributes[] = {"icon", "iconTint", "iconSize", "iconPlacement"};
        constexpr StringView kTooltipAttribute = "tooltip";
        /// Stays on the button, and goes to the caption child of an icon-left one
        constexpr StringView kCaptionAttribute = "fontSize";
        constexpr StringView kDroppedAttribute = "interactive";

        // The forms of an icon, as `UIImageComponent` draws them
        constexpr StringView kIconOnlyShare = "60%";
        constexpr StringView kIconWithTextShare = "50%";
        constexpr StringView kIconPadding = "8,0,0,0";
        constexpr StringView kIconGap = "6";

        /// What `UIButton` set in its constructor and a `UITextComponent` does not
        constexpr Pair<StringView, StringView> kButtonTextDefaults[] = {{"align", "Center"}, {"verticalAlign", "Center"}, {"wrap", "false"}};

        bool IsOneOf(StringView name, Span<const StringView> names) {
            return eastl::find(names.begin(), names.end(), name) != names.end();
        }

        bool IsIconLeft(const XmlTextElement& button) {
            return HasValue(button, "icon") && HasValue(button, "text");
        }

        /// Whether the attribute leaves the button for a component or a child
        bool IsMoved(StringView attribute, bool iconLeft) {
            return IsOneOf(attribute, TextAttributeNames()) || IsOneOf(attribute, kClickerAttributes) || IsOneOf(attribute, kIconAttributes) || attribute == kTooltipAttribute ||
                   (iconLeft && attribute == kCaptionAttribute);
        }

        String Label(const String& name) {
            return name.empty() ? String("a button without a name") : Format("button \"{}\"", name);
        }

        /// Why @p button cannot be composed, or nothing
        Optional<String> Refusal(XmlTextElement& button, const String& name, VariantOverrides& overrides) {
            const String label = Label(name);
            if (button.Child("components") != nullptr) {
                return Format("{} has <components> already: write the composed form by hand", label);
            }
            if (const Optional<String> interactive = button.Get(kDroppedAttribute); interactive) {
                const StringView value = AsciiText::TrimWhitespace(*interactive);
                if (AsciiText::EqualsIgnoreCase(value, "false") || value == "0") {
                    return Format("{} has interactive=\"{}\": a composed button is always a hit target", label, *interactive);
                }
            }
            if (HasValue(button, "icon")) {
                if (HasValue(button, "text") && StringView(button.Get("iconPlacement").value_or(String{})) == "Above") {
                    return Format("{} has iconPlacement=\"Above\": a vertical stack cannot give the icon a share of the height with a top padding (the owner decides): write it by hand", label);
                }
                const String own = StackAttributesOf(button);
                const bool hasChildren = button.Child("children") != nullptr;
                if (hasChildren || !own.empty()) {
                    return Format("{} has an icon and {}: the form of an icon is a stack of its own children: write it by hand", label, hasChildren ? StringView("<children>") : StringView(own));
                }
            }
            const bool iconLeft = IsIconLeft(button);
            return overrides.Refusal(button, label, name, [iconLeft](StringView attribute) { return IsMoved(attribute, iconLeft); });
        }

        /// `<N>Icon`, the child that holds the image; @p caption says that a caption stands to its right
        String IconChild(const XmlTextElement& button, bool caption) {
            WrittenAttributes attributes;
            if (HasValue(button, "name")) {
                attributes.push_back({"name", Format("{}Icon", AttributeValueText(button, "name"))});
            }
            if (!caption) {
                attributes.push_back({"anchor", "Center"});
            }
            const bool sized = HasValue(button, "iconSize");
            if (sized) {
                attributes.push_back({"width", AttributeValueText(button, "iconSize")});
                attributes.push_back({"height", AttributeValueText(button, "iconSize")});
            } else if (caption) {
                attributes.push_back({"height", String(kIconWithTextShare)});
                attributes.push_back({"aspectRatio", "1"});
            } else {
                attributes.push_back({"width", String(kIconOnlyShare)});
                attributes.push_back({"height", String(kIconOnlyShare)});
                attributes.push_back({"aspectRatio", "1"});
            }
            if (sized && !caption) {
                attributes.push_back({"maxWidth", "100%"});
                attributes.push_back({"maxHeight", "100%"});
            }
            WrittenAttributes image{{"sprite", AttributeValueText(button, "icon")}};
            for (const StringView tint : {StringView("iconTint"), StringView("textColor")}) {
                if (HasValue(button, tint)) {
                    image.push_back({"tint", AttributeValueText(button, tint)});
                    break;
                }
            }
            return ChildElementText(attributes, "UIImageComponent", image);
        }

        /// `<N>Caption`, the child that holds the text of an icon-left button
        String CaptionChild(const XmlTextElement& button, const WrittenAttributes& text) {
            WrittenAttributes attributes;
            if (HasValue(button, "name")) {
                attributes.push_back({"name", Format("{}Caption", AttributeValueText(button, "name"))});
            }
            attributes.push_back({"flex", "1"});
            attributes.push_back({"height", "100%"});
            if (button.Has(kCaptionAttribute)) {
                attributes.push_back({kCaptionAttribute, AttributeValueText(button, kCaptionAttribute)});
            }
            return ChildElementText(attributes, "UITextComponent", text);
        }

        /// Rewrites one button in place; returns what it became, for the note
        std::expected<String, XmlTextError> Compose(XmlTextElement& button) {
            const bool hasIcon = HasValue(button, "icon");
            const bool iconLeft = IsIconLeft(button);
            const Span<const StringView> textNames = TextAttributeNames();
            WrittenAttributes text;
            if (eastl::any_of(textNames.begin(), textNames.end(), [&button](StringView name) { return button.Has(name); })) {
                text = TextAttributesOf(button, kButtonTextDefaults);
            }
            WrittenAttributes clicker;
            AppendGiven(clicker, button, kClickerAttributes);

            Vector<String> children;
            if (hasIcon) {
                children.push_back(IconChild(button, iconLeft));
                if (iconLeft) {
                    children.push_back(CaptionChild(button, text));
                }
                // The text went to the caption child, or means nothing without one, except the colour: the bar of a selected button takes it from the
                // element's own text component or from the one of a child
                text.clear();
                if (!iconLeft && HasValue(button, "textColor")) {
                    text.push_back({"textColor", AttributeValueText(button, "textColor")});
                }
            }

            Vector<WrittenComponent> components;
            if (!text.empty()) {
                components.push_back({"UITextComponent", std::move(text)});
            }
            components.push_back({"UIInputClicker", std::move(clicker)});
            if (HasValue(button, kTooltipAttribute)) {
                components.push_back({"UITooltipComponent", WrittenAttributes{{"text", AttributeValueText(button, kTooltipAttribute)}}});
            }

            button.Set("type", kComposedType);
            RemoveAttributes(button, [iconLeft](StringView name) { return IsMoved(name, iconLeft) || name == kDroppedAttribute; });
            if (iconLeft) {
                button.Set("layout", "Stack");
                button.Set("direction", "Horizontal");
                button.Set("padding", kIconPadding);
                button.Set("spacing", kIconGap);
                button.Set("crossAlign", "Center");
            }

            if (auto added = AddComponents(button, components); !added) {
                return std::unexpected(std::move(added.error()));
            }
            String became(kComposedType);
            for (const auto& [type, attributes] : components) {
                became += Format(" + {}", type);
            }
            if (!children.empty()) {
                if (auto added = AddChildElements(button, children); !added) {
                    return std::unexpected(std::move(added.error()));
                }
                became += " + icon child";
                if (iconLeft) {
                    became += " + caption child";
                }
            }
            return became;
        }

    }  // namespace

    bool IsButtonElement(const XmlTextElement& element) {
        return StringView(element.Name()) == "element" && StringView(element.Get("type").value_or(String{})) == kButtonType;
    }

    bool IsGroupChild(const XmlTextElement& button) {
        const XmlTextElement* holder = button.Parent();
        const XmlTextElement* owner = holder != nullptr && StringView(holder->Name()) == "children" ? holder->Parent() : nullptr;
        return owner != nullptr && StringView(owner->Name()) == "element" && IsOneOf(owner->Get("type").value_or(String{}), kGroupTypes);
    }

    void ComposeButtons(XmlTextDocument& document, MigrationContext& context, Span<XmlTextElement* const> buttons) {
        VariantOverrides overrides(document);
        for (XmlTextElement* button : buttons) {
            const String name = button->Get("name").value_or(String{});
            if (const Optional<String> reason = Refusal(*button, name, overrides); reason) {
                context.Fail(button, *reason);
                continue;
            }
            ReportComposed(context, *button, Label(name), name, Compose(*button));
        }
    }

}  // namespace BECore::Migrate
