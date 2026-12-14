// Step 4 to 5: a `UILabel` and a `UIImage` become composed elements and the header text of a `UIDropdown` a `UITextComponent`, like the controls before them.
//
//     <element type="UILabel" name="Score" x="96" y="12" text="Score: {score}" fontSize="28" verticalAlign="Center" color="0,0,0,80"/>
// becomes
//     <element type="UIElement" name="Score" x="96" y="12" fontSize="28" color="0,0,0,80">
//       <components><component type="UITextComponent" text="Score: {score}" verticalAlign="Center"/></components>
//     </element>
//
//     <element type="UIImage" name="Icon" sprite="icons.star" tint="255,200,0,255" stretch="true" width="24" height="24"/>
// becomes
//     <element type="UIElement" name="Icon" width="24" height="24">
//       <components><component type="UIImageComponent" sprite="icons.star" tint="255,200,0,255" stretch="true"/></components>
//     </element>
//
//     <element type="UIDropdown" name="Level" bind="level" action="SetLevel" text="Pick one" fontSize="22" overflow="AutoFit" color="70,70,100,255">...</element>
// becomes
//     <element type="UIDropdown" name="Level" bind="level" action="SetLevel" fontSize="22" color="70,70,100,255">
//       <components><component type="UITextComponent" text="Pick one" verticalAlign="Center" overflow="AutoFit" wrap="false" fadeWhenDisabled="true"/></components>
//       ...
//     </element>
//
// The text attributes (`text`, `font`, `fontFamily`, `fontWeight`, `textColor`, `align`, `verticalAlign`, `overflow`, `wrap`, `lineSpacing`, `minFontSize`,
// `textOutline`, `textShadow`) and the picture attributes (`sprite`, `tint`, `stretch`) go to the component with the values as written; an attribute the file does
// not name is not written (the class and the component have the same defaults). The component is always made, even without an attribute: code sets the text of a
// label later. Everything else (`name`, size, `color`, `box`, `fontSize`, `visible`, `flex`, `bind`, `action`, `arrowColor`, `<children>` ...) stays on the element,
// in its place. A dropdown shows the chosen option's caption and its `text` is the placeholder; its constructor set `verticalAlign="Center"` and `wrap="false"` and
// faded the header while disabled, which the component says (`fadeWhenDisabled="true"`) unless the file names the attribute.
//
// It matches `element type="UILabel"`, `"UIImage"` and `"UIDropdown"` at any depth. A dropdown that has a `UITextComponent` already is not matched again (the step
// is idempotent).
//
// A `UIImage` with an ancestor that has a `UIInputClicker` in the same file (a tile picture on a claim button) is given `hoverTint`, `pressedTint` and `disabledTint`
// equal to its `tint` (`255,255,255,255` when it names none; a theme token is copied as written): a picture component follows the state of the clicker above it and
// would derive a lighter, darker or half transparent tint, the class never did, and a tint that is given replaces the derived one.
//
// Refused, with the reason (the file stays as it was): `<components>` already (other than a dropdown's `UITextComponent`), and a variant `<set element="NAME" .../>`
// of the same canvas that sets an attribute that moved on a migrated element NAME (after the move it names an attribute the element no longer has).

#include <BECore/Migrate/MigrationStep.h>
#include <BECore/Migrate/Steps/ElementComposer.h>
#include <BECore/Migrate/Steps/StepFunctions.h>
#include <EASTL/algorithm.h>

namespace BECore::Migrate {

    namespace {

        constexpr StringView kLabelType = "UILabel";
        constexpr StringView kImageType = "UIImage";
        constexpr StringView kDropdownType = "UIDropdown";
        constexpr StringView kTextComponent = "UITextComponent";
        constexpr StringView kImageComponent = "UIImageComponent";
        constexpr StringView kClickerComponent = "UIInputClicker";

        constexpr StringView kImageAttributes[] = {"sprite", "tint", "stretch"};
        /// Under a clicker these are written equal to `tint` (a token too), which the component takes as given
        constexpr StringView kStateTints[] = {"hoverTint", "pressedTint", "disabledTint"};
        /// The tint of a `UIImage` that names none
        constexpr StringView kDefaultTint = "255,255,255,255";
        /// What the constructor of `UIDropdown` set and a `UITextComponent` does not
        constexpr Pair<StringView, StringView> kDropdownTextDefaults[] = {{"verticalAlign", "Center"}, {"wrap", "false"}};

        CORE_ENUM(Kind, uint8_t, Label, Picture, Dropdown)

        Optional<Kind> KindOf(const XmlTextElement& element) {
            if (StringView(element.Name()) != "element") {
                return std::nullopt;
            }
            const String type = element.Get("type").value_or(String{});
            if (StringView(type) == kLabelType) {
                return Kind::Label;
            }
            if (StringView(type) == kImageType) {
                return Kind::Picture;
            }
            if (StringView(type) == kDropdownType) {
                return Kind::Dropdown;
            }
            return std::nullopt;
        }

        String Label(Kind kind, const String& name) {
            const StringView noun = kind == Kind::Label ? "label" : kind == Kind::Picture ? "picture" : "dropdown";
            return name.empty() ? Format("a {} without a name", noun) : Format("{} \"{}\"", noun, name);
        }

        /// Whether the attribute leaves the element for the component
        bool IsMoved(StringView attribute, Kind kind) {
            const Span<const StringView> moved = kind == Kind::Picture ? Span<const StringView>(kImageAttributes) : TextAttributeNames();
            return eastl::find(moved.begin(), moved.end(), attribute) != moved.end();
        }

        /// Whether `<components>` of the element holds a component of @p type
        bool HasComponent(const XmlTextElement& element, StringView type) {
            const XmlTextElement* holder = element.Child("components");
            if (holder == nullptr) {
                return false;
            }
            const Vector<XmlTextElement*> components = holder->Elements();
            return eastl::any_of(components.begin(), components.end(),
                                 [type](const XmlTextElement* component) { return StringView(component->Name()) == "component" && StringView(component->Get("type").value_or(String{})) == type; });
        }

        bool SitsUnderClicker(const XmlTextElement& element) {
            for (const XmlTextElement* node = element.Parent(); node != nullptr; node = node->Parent()) {
                if (StringView(node->Name()) == "element" && HasComponent(*node, kClickerComponent)) {
                    return true;
                }
            }
            return false;
        }

        /// Why @p element cannot be composed, or nothing
        Optional<String> Refusal(XmlTextElement& element, Kind kind, const String& name, VariantOverrides& overrides) {
            const String label = Label(kind, name);
            if (element.Child("components") != nullptr) {
                return Format("{} has <components> already: write the composed form by hand", label);
            }
            return overrides.Refusal(element, label, name, [kind](StringView attribute) { return IsMoved(attribute, kind); });
        }

        /// Rewrites one element in place; returns what it became, for the note
        std::expected<String, XmlTextError> Compose(XmlTextElement& element, Kind kind) {
            WrittenComponent component{kind == Kind::Picture ? kImageComponent : kTextComponent, {}};
            String became;
            if (kind == Kind::Picture) {
                AppendGiven(component.second, element, kImageAttributes);
                became = "UIElement + UIImageComponent";
                if (SitsUnderClicker(element)) {
                    const String tint = element.Has("tint") ? AttributeValueText(element, "tint") : String(kDefaultTint);
                    for (const StringView state : kStateTints) {
                        component.second.push_back({state, tint});
                    }
                    became += " (state tints = tint: it sits under a clicker)";
                }
            } else if (kind == Kind::Label) {
                component.second = TextAttributesOf(element, {});
                became = "UIElement + UITextComponent";
            } else {
                component.second = TextAttributesOf(element, kDropdownTextDefaults);
                // The class faded its header while disabled; the component says so for a colour of any kind
                component.second.push_back({"fadeWhenDisabled", "true"});
                became = "UIDropdown + UITextComponent";
            }

            RemoveAttributes(element, [kind](StringView name) { return IsMoved(name, kind); });
            // A dropdown stays one: only its header text moves
            if (kind != Kind::Dropdown) {
                element.Set("type", kComposedType);
            }
            if (auto added = AddComponents(element, Span<const WrittenComponent>(&component, 1)); !added) {
                return std::unexpected(std::move(added.error()));
            }
            return became;
        }

    }  // namespace

    void MigrateUITextsAndImages(XmlTextDocument& document, MigrationContext& context) {
        VariantOverrides overrides(document);
        for (XmlTextElement* element : document.Root().FindAll([](const XmlTextElement& candidate) { return KindOf(candidate).has_value(); })) {
            const Optional<Kind> kind = KindOf(*element);
            if (!kind || (*kind == Kind::Dropdown && HasComponent(*element, kTextComponent))) {
                continue;
            }
            const String name = element->Get("name").value_or(String{});
            if (const Optional<String> reason = Refusal(*element, *kind, name, overrides); reason) {
                context.Fail(element, *reason);
                continue;
            }
            ReportComposed(context, *element, Label(*kind, name), name, Compose(*element, *kind));
        }
    }

}  // namespace BECore::Migrate
