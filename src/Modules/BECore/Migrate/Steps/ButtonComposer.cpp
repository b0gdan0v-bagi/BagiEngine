#include "ButtonComposer.h"

#include <BECore/Migrate/MigrationStep.h>
#include <BECore/Migrate/XmlTextDocument.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore::Migrate {

    namespace {

        constexpr StringView kButtonType = "UIButton";
        constexpr StringView kComposedType = "UIElement";
        constexpr StringView kCanvasType = "UICanvasComponent";
        constexpr StringView kGroupTypes[] = {"UISegmented", "UIDropdown"};

        /// The fields of `UILabel` that `UITextComponent` has under the same names; `textEffects` is the last two
        constexpr StringView kTextAttributes[] = {
            "text", "font", "fontFamily", "fontWeight", "textColor", "align", "verticalAlign", "overflow", "wrap", "lineSpacing", "minFontSize", "textOutline", "textShadow",
        };
        constexpr StringView kClickerAttributes[] = {"action", "value", "disabled"};
        constexpr StringView kIconAttributes[] = {"icon", "iconTint", "iconSize", "iconPlacement"};
        /// What makes a button with an icon a stack of its own children
        constexpr StringView kStackAttributes[] = {"layout", "direction", "spacing", "padding", "crossAlign", "wrapChildren"};
        constexpr StringView kTooltipAttribute = "tooltip";
        /// Stays on the button, and goes to the caption child of an icon-left one
        constexpr StringView kCaptionAttribute = "fontSize";
        constexpr StringView kDroppedAttribute = "interactive";

        // The forms of an icon, as `UIImageComponent` draws them
        constexpr StringView kIconOnlyShare = "60%";
        constexpr StringView kIconWithTextShare = "50%";
        constexpr StringView kIconPadding = "8,0,0,0";
        constexpr StringView kIconGap = "6";

        /// An attribute to write; the value is the text between the double quotes
        struct Written {
            StringView name;
            String value;
        };
        using Attributes = Vector<Written>;

        /// What `UIButton` set in its constructor and a `UITextComponent` does not
        constexpr Pair<StringView, StringView> kButtonTextDefaults[] = {{"align", "Center"}, {"verticalAlign", "Center"}, {"wrap", "false"}};

        bool IsOneOf(StringView name, Span<const StringView> names) {
            return eastl::find(names.begin(), names.end(), name) != names.end();
        }

        /// The value of an attribute as it can be written between double quotes: as it stands in the file when it can be, else escaped
        String TextOf(const XmlTextElement& element, StringView name) {
            if (Optional<String> raw = element.GetRaw(name); raw && raw->find('"') == String::npos) {
                return std::move(*raw);
            }
            return EscapeXmlAttribute(element.Get(name).value_or(String{}));
        }

        bool HasValue(const XmlTextElement& element, StringView name) {
            return !element.Get(name).value_or(String{}).empty();
        }

        bool IsIconLeft(const XmlTextElement& button) {
            return HasValue(button, "icon") && HasValue(button, "text");
        }

        /// Whether the attribute leaves the button for a component or a child
        bool IsMoved(StringView attribute, bool iconLeft) {
            return IsOneOf(attribute, kTextAttributes) || IsOneOf(attribute, kClickerAttributes) || IsOneOf(attribute, kIconAttributes) || attribute == kTooltipAttribute ||
                   (iconLeft && attribute == kCaptionAttribute);
        }

        String Label(const String& name) {
            return name.empty() ? String("a button without a name") : Format("button \"{}\"", name);
        }

        XmlTextElement& CanvasOf(XmlTextElement& button, XmlTextDocument& document) {
            for (XmlTextElement* node = button.Parent(); node != nullptr; node = node->Parent()) {
                if (StringView(node->Name()) == "component" && StringView(node->Get("type").value_or(String{})) == kCanvasType) {
                    return *node;
                }
            }
            return document.Root();
        }

        /**
         * @brief What the variant `<set>` elements of each canvas name, by the element they name
         *
         * A canvas is read once: composing adds no `<set>`, and a walk for each button is quadratic in a large file.
         */
        class VariantOverrides {
        public:
            /// The attributes a `<set>` of @p canvas writes on the element @p name, in document order
            const Vector<String>& AttributesSetOn(XmlTextElement& canvas, const String& name) {
                auto found = _canvases.find(&canvas);
                if (found == _canvases.end()) {
                    found = _canvases.insert({&canvas, Read(canvas)}).first;
                }
                return found->second[name];
            }

        private:
            using ByElement = HashMap<String, Vector<String>>;

            static ByElement Read(XmlTextElement& canvas) {
                ByElement read;
                for (const XmlTextElement* set : canvas.FindAll([](const XmlTextElement& element) { return StringView(element.Name()) == "set"; })) {
                    if (const Optional<String> name = set->Get("element"); name) {
                        Vector<String>& attributes = read[*name];
                        for (String& attribute : set->AttributeNames()) {
                            attributes.push_back(std::move(attribute));
                        }
                    }
                }
                return read;
            }

            HashMap<const XmlTextElement*, ByElement> _canvases;
        };

        /// The attributes of @p set that move off the button, sorted and joined; empty when none does
        String MovedOverrides(const Vector<String>& set, bool iconLeft) {
            Vector<String> moved;
            for (const String& attribute : set) {
                if (IsMoved(attribute, iconLeft) && eastl::find(moved.begin(), moved.end(), attribute) == moved.end()) {
                    moved.push_back(attribute);
                }
            }
            eastl::sort(moved.begin(), moved.end());
            String joined;
            for (const String& attribute : moved) {
                if (!joined.empty()) {
                    joined += ", ";
                }
                joined += attribute;
            }
            return joined;
        }

        /// Why @p button cannot be composed, or nothing
        Optional<String> Refusal(XmlTextElement& button, const String& name, XmlTextDocument& document, VariantOverrides& overrides) {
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
                String own;
                for (const StringView attribute : kStackAttributes) {
                    if (button.Has(attribute)) {
                        own = own.empty() ? String(attribute) : Format("{}, {}", own, attribute);
                    }
                }
                const bool hasChildren = button.Child("children") != nullptr;
                if (hasChildren || !own.empty()) {
                    return Format("{} has an icon and {}: the form of an icon is a stack of its own children: write it by hand", label, hasChildren ? StringView("<children>") : StringView(own));
                }
            }
            if (name.empty()) {
                return std::nullopt;
            }
            const String moved = MovedOverrides(overrides.AttributesSetOn(CanvasOf(button, document), name), IsIconLeft(button));
            if (!moved.empty()) {
                return Format("{} is composed, and a variant sets {} on it: after the move that override names an attribute the element no longer has", label, moved);
            }
            return std::nullopt;
        }

        String AttributeText(const Attributes& attributes) {
            String out;
            for (const Written& attribute : attributes) {
                out += Format(" {}=\"{}\"", attribute.name, attribute.value);
            }
            return out;
        }

        String ComponentText(StringView type, const Attributes& attributes) {
            return Format("<component type=\"{}\"{}/>", type, AttributeText(attributes));
        }

        /// A child element of the composed button with one component
        String ChildText(const Attributes& attributes, StringView component, const Attributes& componentAttributes) {
            return Format("<element type=\"{}\"{}><components>{}</components></element>", kComposedType, AttributeText(attributes), ComponentText(component, componentAttributes));
        }

        /// `<N>Icon`, the child that holds the image; @p caption says that a caption stands to its right
        String IconChild(const XmlTextElement& button, bool caption) {
            Attributes attributes;
            if (HasValue(button, "name")) {
                attributes.push_back({"name", Format("{}Icon", TextOf(button, "name"))});
            }
            if (!caption) {
                attributes.push_back({"anchor", "Center"});
            }
            const bool sized = HasValue(button, "iconSize");
            if (sized) {
                attributes.push_back({"width", TextOf(button, "iconSize")});
                attributes.push_back({"height", TextOf(button, "iconSize")});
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
            Attributes image{{"sprite", TextOf(button, "icon")}};
            for (const StringView tint : {StringView("iconTint"), StringView("textColor")}) {
                if (HasValue(button, tint)) {
                    image.push_back({"tint", TextOf(button, tint)});
                    break;
                }
            }
            return ChildText(attributes, "UIImageComponent", image);
        }

        /// `<N>Caption`, the child that holds the text of an icon-left button
        String CaptionChild(const XmlTextElement& button, const Attributes& text) {
            Attributes attributes;
            if (HasValue(button, "name")) {
                attributes.push_back({"name", Format("{}Caption", TextOf(button, "name"))});
            }
            attributes.push_back({"flex", "1"});
            attributes.push_back({"height", "100%"});
            if (button.Has(kCaptionAttribute)) {
                attributes.push_back({kCaptionAttribute, TextOf(button, kCaptionAttribute)});
            }
            return ChildText(attributes, "UITextComponent", text);
        }

        /// The text attributes of the button with the defaults of a `UIButton`; none when the button has no text attribute at all
        Attributes TextAttributesOf(const XmlTextElement& button) {
            if (eastl::none_of(eastl::begin(kTextAttributes), eastl::end(kTextAttributes), [&](StringView name) { return button.Has(name); })) {
                return {};
            }
            Attributes text;
            for (const StringView name : kTextAttributes) {
                if (button.Has(name)) {
                    text.push_back({name, TextOf(button, name)});
                    continue;
                }
                for (const auto& [attribute, value] : kButtonTextDefaults) {
                    if (attribute == name) {
                        text.push_back({name, String(value)});
                    }
                }
            }
            return text;
        }

        /// Rewrites one button in place; returns what it became, for the note
        std::expected<String, XmlTextError> Compose(XmlTextElement& button) {
            const bool hasIcon = HasValue(button, "icon");
            const bool iconLeft = IsIconLeft(button);
            Attributes text = TextAttributesOf(button);
            Attributes clicker;
            for (const StringView name : kClickerAttributes) {
                if (button.Has(name)) {
                    clicker.push_back({name, TextOf(button, name)});
                }
            }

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
                    text.push_back({"textColor", TextOf(button, "textColor")});
                }
            }

            Vector<Pair<StringView, Attributes>> components;
            if (!text.empty()) {
                components.push_back({"UITextComponent", std::move(text)});
            }
            components.push_back({"UIInputClicker", std::move(clicker)});
            if (HasValue(button, kTooltipAttribute)) {
                components.push_back({"UITooltipComponent", Attributes{{"text", TextOf(button, kTooltipAttribute)}}});
            }

            button.Set("type", kComposedType);
            for (const String& name : button.AttributeNames()) {
                if (IsMoved(name, iconLeft) || StringView(name) == kDroppedAttribute) {
                    button.Remove(name);
                }
            }
            if (iconLeft) {
                button.Set("layout", "Stack");
                button.Set("direction", "Horizontal");
                button.Set("padding", kIconPadding);
                button.Set("spacing", kIconGap);
                button.Set("crossAlign", "Center");
            }

            auto holder = button.AddChild("<components/>", size_t{0});
            if (!holder) {
                return std::unexpected(std::move(holder.error()));
            }
            String became(kComposedType);
            for (const auto& [type, attributes] : components) {
                if (auto added = (*holder)->AddChild(ComponentText(type, attributes)); !added) {
                    return std::unexpected(std::move(added.error()));
                }
                became += Format(" + {}", type);
            }
            if (!children.empty()) {
                auto container = button.AddChild("<children/>");
                if (!container) {
                    return std::unexpected(std::move(container.error()));
                }
                for (const String& child : children) {
                    if (auto added = (*container)->AddChild(child); !added) {
                        return std::unexpected(std::move(added.error()));
                    }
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
        VariantOverrides overrides;
        for (XmlTextElement* button : buttons) {
            const String name = button->Get("name").value_or(String{});
            if (const Optional<String> reason = Refusal(*button, name, document, overrides); reason) {
                context.Fail(button, *reason);
                continue;
            }
            const std::expected<String, XmlTextError> became = Compose(*button);
            if (!became) {
                context.Fail(button, Format("{} cannot be composed: {}", Label(name), became.error().message));
                continue;
            }
            context.Report(button, Format("{}: {}", name.empty() ? StringView("(no name)") : StringView(name), *became));
        }
    }

}  // namespace BECore::Migrate
