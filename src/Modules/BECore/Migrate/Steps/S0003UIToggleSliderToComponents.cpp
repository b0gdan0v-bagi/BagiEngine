// Step 3 to 4: a `UIToggle` and a `UISlider` become composed elements, like the buttons before them.
//
//     <element type="UIToggle" name="Sound" bind="soundOn" action="SetSound" text="Sound" fontSize="22" width="300" height="56"/>
// becomes
//     <element type="UIElement" name="Sound" width="300" height="56" layout="Stack" direction="Horizontal" spacing="8" crossAlign="Center">
//       <components>
//         <component type="UIInputClicker"/>
//         <component type="UIToggleComponent" bind="soundOn" action="SetSound"/>
//       </components>
//       <children>
//         <element type="UIElement" name="SoundCaption" flex="1" height="100%" fontSize="22">
//           <components><component type="UITextComponent" text="Sound" verticalAlign="Center" wrap="false" fadeWhenDisabled="true"/></components>
//         </element>
//         <element type="UIElement" name="SoundSwitch" height="100%" aspectRatio="1.25">
//           <components><component type="UISwitchComponent"/></components>
//         </element>
//       </children>
//     </element>
//
//     <element type="UISlider" name="Volume" bind="volume" action="SetVolume" minValue="0" maxValue="1" step="0.1" height="56"/>
// becomes
//     <element type="UIElement" name="Volume" height="56">
//       <components>
//         <component type="UIInputClicker" stateLook="false"/>
//         <component type="UISliderComponent" bind="volume" action="SetVolume" minValue="0" maxValue="1" step="0.1"/>
//       </components>
//     </element>
//
// The row of a toggle keeps the attributes of the element (`name`, size, `color`, `box`, `blocksInput`, `visible`, `flex` ...); `disabled` goes to the clicker, `bind`,
// `action`, `onValue` and `offValue` to the toggle component, the text attributes (with `verticalAlign="Center"` and `wrap="false"`, which `UIToggle` set in its
// constructor, and `fadeWhenDisabled="true"`: the class faded its caption while disabled) to the text component of the caption, `fontSize` to the caption element,
// `trackColor`, `fillColor`, `thumbColor` and `partShape` to the switch component. The class derived the off track (its `textColor` at 0.35 alpha) and the thumb (its
// `textColor`) from its own text colour, which the switch child cannot see: when `textColor` is a literal other than white the step writes `trackColor` and
// `thumbColor` (those the file gives stay). A slider's attributes go to its component and its `disabled` to the clicker, whose `stateLook="false"` keeps the plate
// still as the class did.
//
// Refused, with the reason (the file stays as it was): `<components>` or `<children>` already, `layout`, `direction`, `spacing`, `padding`, `crossAlign` or
// `wrapChildren` on a toggle (its row becomes a stack), `interactive="false"`, a `<set>` of a variant that names an attribute that moved, a `textColor` that is no
// colour, and a `textColor` that is a theme token without a `trackColor` (the alpha of a token cannot be written; with one the token goes to `thumbColor`).
//
// It matches `element type="UIToggle"` and `element type="UISlider"` at any depth.

#include <BECore/Migrate/MigrationStep.h>
#include <BECore/Migrate/Steps/ElementComposer.h>
#include <BECore/Migrate/Steps/StepFunctions.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>

namespace BECore::Migrate {

    namespace {

        constexpr StringView kToggleType = "UIToggle";
        constexpr StringView kSliderType = "UISlider";

        // The attributes by the component that takes them, in the order they are written
        constexpr StringView kToggleAttributes[] = {"bind", "action", "onValue", "offValue"};
        constexpr StringView kSwitchAttributes[] = {"trackColor", "fillColor", "thumbColor", "partShape"};
        constexpr StringView kSliderAttributes[] = {"bind", "action", "minValue", "maxValue", "step", "trackColor", "fillColor", "thumbColor", "partShape"};
        constexpr StringView kClickerAttributes[] = {"disabled"};
        /// A composed element with a clicker is always a hit target
        constexpr StringView kDroppedAttribute = "interactive";
        /// The size of the caption: on the caption child, not on the row
        constexpr StringView kCaptionSizeAttribute = "fontSize";
        constexpr StringView kTextColorAttribute = "textColor";
        constexpr StringView kTrackColorAttribute = "trackColor";
        constexpr StringView kThumbColorAttribute = "thumbColor";

        /// What `UIToggle` set in its constructor and a `UITextComponent` does not
        constexpr Pair<StringView, StringView> kToggleTextDefaults[] = {{"verticalAlign", "Center"}, {"wrap", "false"}};

        // The row of a toggle and the shape of its switch, as `UISwitchComponent` had them at this version
        constexpr StringView kCaptionGap = "8";
        constexpr StringView kSwitchAreaAspect = "1.25";
        constexpr float kOffTrackAlpha = 0.35f;

        // The colour forms `UIToggle` read at this version
        constexpr char kTokenSign = '@';
        constexpr char kHexSign = '#';
        constexpr size_t kChannels = 4;
        constexpr size_t kRgbDigits = 6;
        constexpr size_t kRgbaDigits = 8;
        constexpr uint32_t kByteMax = 255;

        using Channels = Array<uint8_t, kChannels>;

        struct ColorRef {
            bool token = false;  ///< `@name`: the channels are the theme's
            Channels channels{kByteMax, kByteMax, kByteMax, kByteMax};
        };

        uint32_t HexValue(char letter) {
            return AsciiText::IsDigit(letter) ? static_cast<uint32_t>(letter - '0') : static_cast<uint32_t>(AsciiText::ToLower(letter) - 'a' + 10);
        }

        /// `RRGGBB` or `RRGGBBAA`
        Optional<ColorRef> ParseHexColor(StringView digits) {
            if ((digits.size() != kRgbDigits && digits.size() != kRgbaDigits) || !eastl::all_of(digits.begin(), digits.end(), &AsciiText::IsHexDigit)) {
                return std::nullopt;
            }
            ColorRef color;
            for (size_t i = 0; i * 2 < digits.size(); ++i) {
                color.channels[i] = static_cast<uint8_t>(HexValue(digits[i * 2]) * 16 + HexValue(digits[i * 2 + 1]));
            }
            return color;
        }

        /// `r,g,b,a`
        Optional<ColorRef> ParseByteColor(StringView text) {
            ColorRef color;
            for (size_t channel = 0; channel < kChannels; ++channel) {
                const size_t comma = text.find(',');
                if ((comma == StringView::npos) != (channel + 1 == kChannels)) {
                    return std::nullopt;
                }
                const StringView part = AsciiText::TrimBlanks(text.substr(0, comma));
                uint32_t value = 0;
                for (const char digit : part) {
                    if (!AsciiText::IsDigit(digit)) {
                        return std::nullopt;
                    }
                    value = value * 10 + static_cast<uint32_t>(digit - '0');
                    if (value > kByteMax) {
                        return std::nullopt;
                    }
                }
                if (part.empty()) {
                    return std::nullopt;
                }
                color.channels[channel] = static_cast<uint8_t>(value);
                text.remove_prefix(comma == StringView::npos ? text.size() : comma + 1);
            }
            return color;
        }

        /// "r,g,b,a", "#RRGGBB", "#RRGGBBAA" or "@name"; nothing for anything else
        Optional<ColorRef> ParseColor(StringView text) {
            text = AsciiText::TrimBlanks(text);
            if (!text.empty() && text.front() == kTokenSign) {
                return text.size() > 1 ? Optional<ColorRef>(ColorRef{true}) : std::nullopt;
            }
            if (!text.empty() && text.front() == kHexSign) {
                return ParseHexColor(text.substr(1));
            }
            return ParseByteColor(text);
        }

        String FormatColor(const Channels& color) {
            return Format("{},{},{},{}", color[0], color[1], color[2], color[3]);
        }

        /// The alpha times @p factor in single precision, cut to a byte as `WithAlpha` cut it
        Channels WithAlpha(Channels color, float factor) {
            color[3] = static_cast<uint8_t>(static_cast<float>(color[3]) * factor);
            return color;
        }

        /// Whether the file gives a colour that the class would use: a transparent literal is "derive me" to the class
        bool IsGiven(const XmlTextElement& element, StringView name) {
            const String text = element.Get(name).value_or(String{});
            if (text.empty()) {
                return false;
            }
            const Optional<ColorRef> color = ParseColor(text);
            return !color || color->token || color->channels[3] > 0;
        }

        /// What to write for `trackColor` and `thumbColor`; nothing where the file's own or the component's fallback stands
        struct SwitchColors {
            Optional<String> track;
            Optional<String> thumb;
        };

        /// The colours the class derived from its own text colour, or why they cannot be written
        std::expected<SwitchColors, String> DerivedColors(const XmlTextElement& toggle) {
            const String text = toggle.Get(kTextColorAttribute).value_or(String{});
            if (text.empty()) {
                return SwitchColors{};
            }
            const Optional<ColorRef> color = ParseColor(text);
            if (!color) {
                return std::unexpected(Format("textColor=\"{}\" is not a colour", text));
            }
            SwitchColors colors;
            if (color->token) {
                if (!IsGiven(toggle, kTrackColorAttribute)) {
                    return std::unexpected(Format("textColor=\"{}\" is a theme token and the alpha of a token cannot be written: give a trackColor", text));
                }
                if (!IsGiven(toggle, kThumbColorAttribute)) {
                    colors.thumb = AttributeValueText(toggle, kTextColorAttribute);
                }
                return colors;
            }
            if (color->channels == Channels{kByteMax, kByteMax, kByteMax, kByteMax}) {
                return colors;
            }
            if (!IsGiven(toggle, kTrackColorAttribute)) {
                colors.track = FormatColor(WithAlpha(color->channels, kOffTrackAlpha));
            }
            if (!IsGiven(toggle, kThumbColorAttribute)) {
                colors.thumb = FormatColor(color->channels);
            }
            return colors;
        }

        bool IsOneOf(StringView name, Span<const StringView> names) {
            return eastl::find(names.begin(), names.end(), name) != names.end();
        }

        /// Whether the attribute leaves the element for a component or a child
        bool IsMoved(StringView attribute, bool toggle) {
            if (IsOneOf(attribute, kClickerAttributes) || attribute == kDroppedAttribute) {
                return true;
            }
            if (toggle) {
                return IsOneOf(attribute, TextAttributeNames()) || attribute == kCaptionSizeAttribute || IsOneOf(attribute, kToggleAttributes) || IsOneOf(attribute, kSwitchAttributes);
            }
            return IsOneOf(attribute, kSliderAttributes);
        }

        StringView KindOf(bool toggle) {
            return toggle ? StringView("toggle") : StringView("slider");
        }

        String Label(const String& name, bool toggle) {
            return name.empty() ? Format("a {} without a name", KindOf(toggle)) : Format("{} \"{}\"", KindOf(toggle), name);
        }

        /// Why @p element cannot be composed, or nothing
        Optional<String> Refusal(XmlTextElement& element, bool toggle, const String& name, VariantOverrides& overrides) {
            const String label = Label(name, toggle);
            if (element.Child("components") != nullptr) {
                return Format("{} has <components> already: write the composed form by hand", label);
            }
            if (element.Child("children") != nullptr) {
                return Format("{} has <children>: the composed form lays out or draws nothing else: write it by hand", label);
            }
            if (const Optional<String> interactive = element.Get(kDroppedAttribute); interactive) {
                const StringView value = AsciiText::TrimWhitespace(*interactive);
                if (AsciiText::EqualsIgnoreCase(value, "false") || value == "0") {
                    return Format("{} has interactive=\"{}\": a composed {} is always a hit target", label, *interactive, KindOf(toggle));
                }
            }
            if (toggle) {
                if (const String own = StackAttributesOf(element); !own.empty()) {
                    return Format("{} has {}: the row of a toggle becomes a stack of its own: write it by hand", label, own);
                }
                if (const std::expected<SwitchColors, String> colors = DerivedColors(element); !colors) {
                    return Format("{}: {}", label, colors.error());
                }
            }
            return overrides.Refusal(element, label, name, [toggle](StringView attribute) { return IsMoved(attribute, toggle); });
        }

        /// Rewrites one toggle in place; returns what it became, for the note
        std::expected<String, XmlTextError> ComposeToggle(XmlTextElement& toggle, const SwitchColors& derived) {
            WrittenAttributes clicker;
            AppendGiven(clicker, toggle, kClickerAttributes);
            WrittenAttributes own;
            AppendGiven(own, toggle, kToggleAttributes);
            WrittenAttributes text = TextAttributesOf(toggle, kToggleTextDefaults);
            // The class faded its caption while disabled, for a colour of any kind, a theme token too
            text.push_back({"fadeWhenDisabled", "true"});

            WrittenAttributes colors;
            for (const StringView name : kSwitchAttributes) {
                if (name == kTrackColorAttribute && derived.track) {
                    colors.push_back({name, *derived.track});
                } else if (name == kThumbColorAttribute && derived.thumb) {
                    colors.push_back({name, *derived.thumb});
                } else if (toggle.Has(name)) {
                    colors.push_back({name, AttributeValueText(toggle, name)});
                }
            }

            const bool named = HasValue(toggle, "name");
            WrittenAttributes caption;
            if (named) {
                caption.push_back({"name", Format("{}Caption", AttributeValueText(toggle, "name"))});
            }
            caption.push_back({"flex", "1"});
            caption.push_back({"height", "100%"});
            if (toggle.Has(kCaptionSizeAttribute)) {
                caption.push_back({kCaptionSizeAttribute, AttributeValueText(toggle, kCaptionSizeAttribute)});
            }
            WrittenAttributes switchElement;
            if (named) {
                switchElement.push_back({"name", Format("{}Switch", AttributeValueText(toggle, "name"))});
            }
            switchElement.push_back({"height", "100%"});
            switchElement.push_back({"aspectRatio", String(kSwitchAreaAspect)});

            RemoveAttributes(toggle, [](StringView name) { return IsMoved(name, true); });
            toggle.Set("type", kComposedType);
            toggle.Set("layout", "Stack");
            toggle.Set("direction", "Horizontal");
            toggle.Set("spacing", kCaptionGap);
            toggle.Set("crossAlign", "Center");

            const WrittenComponent components[] = {{"UIInputClicker", std::move(clicker)}, {"UIToggleComponent", std::move(own)}};
            if (auto added = AddComponents(toggle, components); !added) {
                return std::unexpected(std::move(added.error()));
            }
            const String children[] = {
                ChildElementText(caption, "UITextComponent", text),
                ChildElementText(switchElement, "UISwitchComponent", colors),
            };
            if (auto added = AddChildElements(toggle, children); !added) {
                return std::unexpected(std::move(added.error()));
            }
            return String("UIElement + UIInputClicker + UIToggleComponent + caption child + switch child");
        }

        /// Rewrites one slider in place; returns what it became, for the note
        std::expected<String, XmlTextError> ComposeSlider(XmlTextElement& slider) {
            WrittenAttributes clicker{{"stateLook", "false"}};
            AppendGiven(clicker, slider, kClickerAttributes);
            WrittenAttributes own;
            AppendGiven(own, slider, kSliderAttributes);

            RemoveAttributes(slider, [](StringView name) { return IsMoved(name, false); });
            slider.Set("type", kComposedType);
            const WrittenComponent components[] = {{"UIInputClicker", std::move(clicker)}, {"UISliderComponent", std::move(own)}};
            if (auto added = AddComponents(slider, components); !added) {
                return std::unexpected(std::move(added.error()));
            }
            return String("UIElement + UIInputClicker + UISliderComponent");
        }

    }  // namespace

    void MigrateUITogglesAndSliders(XmlTextDocument& document, MigrationContext& context) {
        const Vector<XmlTextElement*> controls = document.Root().FindAll([](const XmlTextElement& element) {
            const String type = element.Get("type").value_or(String{});
            return StringView(element.Name()) == "element" && (StringView(type) == kToggleType || StringView(type) == kSliderType);
        });
        VariantOverrides overrides(document);
        for (XmlTextElement* control : controls) {
            const bool toggle = StringView(control->Get("type").value_or(String{})) == kToggleType;
            const String name = control->Get("name").value_or(String{});
            if (const Optional<String> reason = Refusal(*control, toggle, name, overrides); reason) {
                context.Fail(control, *reason);
                continue;
            }
            // A toggle whose colours cannot be derived was refused above
            ReportComposed(context, *control, Label(name, toggle), name, toggle ? ComposeToggle(*control, DerivedColors(*control).value_or(SwitchColors{})) : ComposeSlider(*control));
        }
    }

}  // namespace BECore::Migrate
