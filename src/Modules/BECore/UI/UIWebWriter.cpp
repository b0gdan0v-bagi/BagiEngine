#include "UIWebWriter.h"

#include <BECore/Config/StringXmlWriter.h>
#include <BECore/UI/UIImageComponent.h>
#include <BECore/UI/UISwitchComponent.h>
#include <BECore/UI/UIVariantCondition.h>
#include <BECore/UI/UIWebAttributes.h>

namespace BECore {

    using namespace UIWebDetail;

    namespace {

        // The composed button (`ui-controls.md`, "Components"): the attributes that live on its components and the name suffixes of the children of an icon button. A plain text element
        // carries the same text component, a picture the image one
        constexpr StringView kTextComponentKeys[] = {"text",     "font", "fontFamily",  "fontWeight",  "textColor",   "align",     "verticalAlign",
                                                     "overflow", "wrap", "lineSpacing", "minFontSize", "textOutline", "textShadow"};
        constexpr StringView kClickerKeys[] = {"action", "value", "disabled"};
        constexpr StringView kImageKeys[] = {"sprite", "stretch"};  // of the `UIImageComponent` of an `img`
        constexpr ComponentKey kBadgeKeys[] = {{"badgeBind", "bind"}, {"badgeKind", "kind"}, {"badgeColor", "color"}};
        constexpr ComponentKey kCounterKeys[] = {{"counterBind", "bind"}, {"counterDuration", "duration"}};
        constexpr ComponentKey kStatesKeys[] = {{"statesBind", "bind"}};  // of `data-state`, the states a variable turns on
        constexpr StringView kIconKeys[] = {"icon", "iconTint", "tint"};  // `tint` is the one the icon child ends with, which only a variant writes by that name
        constexpr StringView kStackKeys[] = {"layout", "direction", "spacing", "padding", "crossAlign", "wrapChildren"};
        // What a button or a toggle does with its text and a `UITextComponent` does not
        struct ButtonTextDefault {
            StringView key;
            StringView value;
        };
        constexpr ButtonTextDefault kButtonTextDefaults[] = {{"align", "Center"}, {"verticalAlign", "Center"}, {"wrap", "false"}};
        constexpr StringView kIconSuffix = "Icon";
        constexpr StringView kCaptionSuffix = "Caption";

        // The composed toggle and slider (`ui-controls.md`, "Components"): the attributes of their components and the row of a toggle, which step 3 of the content migration (`BECore/Migrate/Steps/`)
        // writes the same
        constexpr StringView kToggleKeys[] = {"bind", "action", "onValue", "offValue"};
        constexpr StringView kSwitchKeys[] = {"trackColor", "fillColor", "thumbColor", "partShape"};  // the switch of a toggle and the slider have them under the same names
        constexpr StringView kSliderKeys[] = {"bind", "action", "minValue", "maxValue", "step"};
        constexpr ButtonTextDefault kToggleTextDefaults[] = {{"verticalAlign", "Center"}, {"wrap", "false"}};  // what the caption of a toggle does with its text
        constexpr StringView kSwitchSuffix = "Switch";
        constexpr const char* kFadeWhenDisabledKey = "fadeWhenDisabled";  ///< the caption of a toggle fades while it is disabled

        // The component of an `<input>` and the values of its `data-filter`
        constexpr StringView kFieldKeys[] = {"bind",       "action",     "placeholder", "maxLength",        "filter",         "allowed",    "font",
                                             "fontFamily", "fontWeight", "textColor",   "placeholderColor", "selectionColor", "caretColor", "focusColor"};

        // The fields of the `UIChartComponent` of a chart, in the order they are written, and the `data-*` attributes of the element that give them
        constexpr StringView kChartKeys[] = {"xMin",   "xMax",      "yMin",    "yMax", "grid",    "axisColor", "gridColor", "xTitle",   "yTitle",
                                             "legend", "textColor", "readout", "zoom", "heatmap", "lowColor",  "highColor", "valueMin", "valueMax"};

        /// A key that goes into a component of its own, so no writer puts it on the element
        bool IsComponentKey(StringView key) {
            const auto matches = [key](const ComponentKey& entry) { return entry.attribute == key; };
            if (key == kColumnKey || std::any_of(std::begin(kColumnFields), std::end(kColumnFields), matches) || std::any_of(std::begin(kRowClickerKeys), std::end(kRowClickerKeys), matches)) {
                return true;
            }
            return IsKeyOf(kTransitionKeys, key) || std::any_of(std::begin(kBadgeKeys), std::end(kBadgeKeys), matches) || std::any_of(std::begin(kCounterKeys), std::end(kCounterKeys), matches) ||
                   std::any_of(std::begin(kWindowButtonKeys), std::end(kWindowButtonKeys), matches) || std::any_of(std::begin(kStatesKeys), std::end(kStatesKeys), matches);
        }

        class Writer {
        public:
            Writer(const UIHtmlDocument& document, const UICssSheet& sheet, Vector<WebNode>& nodes, const Vector<Attrs>& baseAttrs, ElementNames& names, UIWebReport& report)
                : _document(document), _sheet(sheet), _nodes(nodes), _baseAttrs(baseAttrs), _names(names), _report(report) {}

            [[nodiscard]] String Write(const Vector<VariantOutput>& variants) {
                // An element a variant names needs a name to be found by
                for (const VariantOutput& variant : variants) {
                    for (const Override& entry : variant.overrides) {
                        if (_nodes[entry.node].name.empty()) {
                            _nodes[entry.node].name = _names.Unique(_document.nodes[_nodes[entry.node].html].tag);
                        }
                    }
                }

                pugi::xml_document document;
                pugi::xml_node ui = document.append_child("ui");
                pugi::xml_node elements = ui.append_child("elements");
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    if (_nodes[i].parent == -1) {
                        WriteNode(elements, static_cast<int>(i));
                    }
                }
                if (!variants.empty()) {
                    pugi::xml_node variantsNode = ui.append_child("variants");
                    for (const VariantOutput& variant : variants) {
                        if (variant.media == -1) {
                            WriteVariant(variantsNode, UIVariantCondition{}, variant);
                            continue;
                        }
                        for (const UIVariantCondition& alternative : _sheet.medias[variant.media].alternatives) {
                            WriteVariant(variantsNode, alternative, variant);
                        }
                    }
                }

                StringXmlWriter writer;
                document.save(writer, "  ", pugi::format_default | pugi::format_no_declaration);
                return writer.text;
            }

        private:
            /// A button with an icon and a text (a counter's number is one): the icon is left of the caption, in a child each
            [[nodiscard]] bool IsIconLeft(int index) const {
                const Attrs& attrs = _baseAttrs[index];
                const String* text = attrs.Find("text");
                return attrs.Find("icon") != nullptr && ((text != nullptr && !text->empty()) || attrs.Find("counterBind") != nullptr);
            }

            static void AddComponentAttribute(pugi::xml_node component, const Attrs& attrs, StringView key) {
                if (const String* value = attrs.Find(key)) {
                    component.append_attribute(String(key).c_str()) = value->c_str();
                }
            }

            static pugi::xml_node ComponentsOf(pugi::xml_node element) {
                const pugi::xml_node components = element.child("components");
                return components ? components : element.append_child("components");
            }

            /// The `UITransitionComponent` of an element, from the transition keys of its attributes; none when it has no duration
            static void AddTransitionComponent(pugi::xml_node element, const Attrs& attrs) {
                if (attrs.Find("duration") == nullptr) {
                    return;
                }
                pugi::xml_node component = ComponentsOf(element).append_child("component");
                component.append_attribute("type") = "UITransitionComponent";
                for (const StringView key : kTransitionKeys) {
                    AddComponentAttribute(component, attrs, key);
                }
            }

            /// The badge or the counter of an element; none when the attributes have no first key of @p keys
            template <size_t N>
            static void AddDataComponent(pugi::xml_node element, const Attrs& attrs, const char* type, const ComponentKey (&keys)[N]) {
                if (attrs.Find(keys[0].attribute) == nullptr) {
                    return;
                }
                pugi::xml_node component = ComponentsOf(element).append_child("component");
                component.append_attribute("type") = type;
                for (const ComponentKey& key : keys) {
                    if (const String* value = attrs.Find(key.attribute)) {
                        component.append_attribute(String(key.field).c_str()) = value->c_str();
                    }
                }
            }

            static void AddWindowButtonComponent(pugi::xml_node element, const Attrs& attrs) {
                if (std::none_of(std::begin(kWindowButtonKeys), std::end(kWindowButtonKeys), [&attrs](const ComponentKey& key) { return attrs.Find(key.attribute) != nullptr; })) {
                    return;
                }
                pugi::xml_node component = ComponentsOf(element).append_child("component");
                component.append_attribute("type") = "UIWindowButtonComponent";
                for (const ComponentKey& key : kWindowButtonKeys) {
                    if (const String* value = attrs.Find(key.attribute)) {
                        component.append_attribute(String(key.field).c_str()) = value->c_str();
                    }
                }
            }

            /// What goes on the element of a node itself, whatever it became
            static void AddElementComponents(pugi::xml_node element, const Attrs& attrs) {
                AddTransitionComponent(element, attrs);
                AddDataComponent(element, attrs, "UIBadgeComponent", kBadgeKeys);
                AddWindowButtonComponent(element, attrs);
                AddColumnComponent(element, attrs);
                AddDataComponent(element, attrs, "UIInputClicker", kRowClickerKeys);
                AddDataComponent(element, attrs, "UIStatesComponent", kStatesKeys);
            }

            static void AddColumnComponent(pugi::xml_node element, const Attrs& attrs) {
                if (attrs.Find(kColumnKey) == nullptr) {
                    return;
                }
                pugi::xml_node component = ComponentsOf(element).append_child("component");
                component.append_attribute("type") = "UITableColumnComponent";
                for (const ComponentKey& key : kColumnFields) {
                    if (const String* value = attrs.Find(key.attribute)) {
                        component.append_attribute(String(key.field).c_str()) = value->c_str();
                    }
                }
            }

            /// Goes where the `UITextComponent` is: on the element, or on the caption child
            static void AddCounterComponent(pugi::xml_node element, const Attrs& attrs) {
                AddDataComponent(element, attrs, "UICounterComponent", kCounterKeys);
            }

            /// The text of a control as a `UITextComponent`, with what a button or a toggle does by itself (@p defaults: a button centres its text, a toggle's caption centres it vertically and does
            /// not wrap);
            /// @p colorOnly writes the colour alone (the bar of a selected icon-only button takes it)
            template <size_t N>
            static void AddTextComponent(pugi::xml_node components, const Attrs& attrs, bool colorOnly, const ButtonTextDefault (&defaults)[N]) {
                if (colorOnly && attrs.Find("textColor") == nullptr) {
                    return;
                }
                pugi::xml_node component = components.append_child("component");
                component.append_attribute("type") = "UITextComponent";
                for (const StringView key : kTextComponentKeys) {
                    if (colorOnly && key != "textColor") {
                        continue;
                    }
                    if (attrs.Find(key) != nullptr) {
                        AddComponentAttribute(component, attrs, key);
                        continue;
                    }
                    const auto* centring = std::find_if(std::begin(defaults), std::end(defaults), [&](const ButtonTextDefault& entry) { return entry.key == key; });
                    if (!colorOnly && centring != std::end(defaults)) {
                        component.append_attribute(String(key).c_str()) = String(centring->value).c_str();
                    }
                }
            }

            static void AddTextComponent(pugi::xml_node components, const Attrs& attrs, bool colorOnly) {
                AddTextComponent(components, attrs, colorOnly, kButtonTextDefaults);
            }

            /// One child element that holds one component; its name is the button's with @p suffix, or none when the button has none
            pugi::xml_node AppendPartChild(pugi::xml_node children, const WebNode& node, StringView suffix) {
                pugi::xml_node element = children.append_child("element");
                element.append_attribute("type") = "UIElement";
                if (!node.name.empty()) {
                    element.append_attribute("name") = Format("{}{}", node.name.c_str(), String(suffix).c_str()).c_str();
                }
                ++_report.elements;
                return element;
            }

            /// A button as an element with the components of a button: the text, always a clicker, a tooltip, and for an icon one child (the image) or two (the image and the caption).
            /// `ui-controls.md` ("Components") has the forms; step 1 of the content migration (`Migrate/Steps/ButtonComposer.h`) writes the same ones
            void WriteButton(pugi::xml_node parent, int index) {
                const WebNode& node = _nodes[index];
                const Attrs& attrs = _baseAttrs[index];
                const bool hasIcon = attrs.Find("icon") != nullptr;
                const bool iconLeft = IsIconLeft(index);

                pugi::xml_node element = parent.append_child("element");
                element.append_attribute("type") = TypeName(WebKind::Group);
                if (!node.name.empty()) {
                    element.append_attribute("name") = node.name.c_str();
                }
                bool ownStack = false;
                for (const auto& [key, value] : attrs.Entries()) {
                    const bool moved =
                        IsKeyOf(kTextComponentKeys, key) || IsKeyOf(kClickerKeys, key) || IsKeyOf(kIconKeys, key) || IsComponentKey(key) || key == "tooltip" || (iconLeft && key == "fontSize");
                    // The children of an icon button are a stack of their own, so its own stack attributes would fight them
                    const bool stack = hasIcon && IsKeyOf(kStackKeys, key);
                    ownStack |= stack;
                    if (!moved && !stack) {
                        element.append_attribute(key.c_str()) = value.c_str();
                    }
                }
                if (ownStack) {
                    _report.AddOnce(kHtmlSource, _document.nodes[node.html].line,
                                    "a <button> with data-icon lays its icon and caption out itself: display: flex, gap, padding, flex-direction, flex-wrap and align-items on it are left out");
                }
                if (iconLeft) {
                    element.append_attribute("layout") = "Stack";
                    element.append_attribute("direction") = "Horizontal";
                    element.append_attribute("padding") = Format("{},0,0,0", UIImageComponent::kIconPadding).c_str();
                    element.append_attribute("spacing") = Number(UIImageComponent::kIconGap).c_str();
                    element.append_attribute("crossAlign") = "Center";
                }
                ++_report.elements;

                pugi::xml_node components = element.append_child("components");
                if (!hasIcon) {
                    AddTextComponent(components, attrs, false);
                    AddCounterComponent(element, attrs);
                } else if (!iconLeft) {
                    AddTextComponent(components, attrs, true);
                }
                pugi::xml_node clicker = components.append_child("component");
                clicker.append_attribute("type") = "UIInputClicker";
                for (const StringView key : kClickerKeys) {
                    AddComponentAttribute(clicker, attrs, key);
                }
                if (const String* tooltip = attrs.Find("tooltip")) {
                    pugi::xml_node component = components.append_child("component");
                    component.append_attribute("type") = "UITooltipComponent";
                    component.append_attribute("text") = tooltip->c_str();
                }
                AddElementComponents(element, attrs);
                if (!hasIcon) {
                    return;
                }

                const String* tint = attrs.Find("tint");
                pugi::xml_node children = element.append_child("children");
                pugi::xml_node icon = AppendPartChild(children, node, kIconSuffix);
                if (iconLeft) {
                    icon.append_attribute("height") = Percent(UIImageComponent::kIconWithTextShare).c_str();
                } else {
                    icon.append_attribute("anchor") = "Center";
                    const String side = Percent(UIImageComponent::kIconOnlyShare);
                    icon.append_attribute("width") = side.c_str();
                    icon.append_attribute("height") = side.c_str();
                }
                icon.append_attribute("aspectRatio") = "1";
                pugi::xml_node image = icon.append_child("components").append_child("component");
                image.append_attribute("type") = "UIImageComponent";
                image.append_attribute("sprite") = attrs.Find("icon")->c_str();
                if (tint != nullptr) {
                    image.append_attribute("tint") = tint->c_str();
                }
                if (iconLeft) {
                    pugi::xml_node caption = AppendPartChild(children, node, kCaptionSuffix);
                    caption.append_attribute("flex") = "1";
                    caption.append_attribute("height") = "100%";
                    if (const String* fontSize = attrs.Find("fontSize")) {
                        caption.append_attribute("fontSize") = fontSize->c_str();
                    }
                    AddTextComponent(caption.append_child("components"), attrs, false);
                    AddCounterComponent(caption, attrs);
                }
            }

            /// A toggle as a row: an element with a clicker (`disabled`) and the toggle component (`bind`, `action`, `onValue`, `offValue`), laid out as a horizontal stack of the caption and the
            /// switch, each a child. `ui-controls.md` ("Components") has the form; step 3 of the content migration (`Migrate/Steps/`) writes the same one
            void WriteToggle(pugi::xml_node parent, int index) {
                const WebNode& node = _nodes[index];
                const Attrs& attrs = _baseAttrs[index];

                pugi::xml_node element = parent.append_child("element");
                element.append_attribute("type") = TypeName(WebKind::Group);
                if (!node.name.empty()) {
                    element.append_attribute("name") = node.name.c_str();
                }
                bool ownStack = false;
                for (const auto& [key, value] : attrs.Entries()) {
                    const bool moved = IsKeyOf(kTextComponentKeys, key) || IsKeyOf(kToggleKeys, key) || IsKeyOf(kSwitchKeys, key) || IsComponentKey(key) || key == "disabled" || key == "fontSize";
                    const bool stack = IsKeyOf(kStackKeys, key);  // the row is a stack of its own
                    ownStack |= stack;
                    if (!moved && !stack) {
                        element.append_attribute(key.c_str()) = value.c_str();
                    }
                }
                if (ownStack) {
                    _report.AddOnce(kHtmlSource, _document.nodes[node.html].line,
                                    "a toggle lays its caption and switch out itself: display: flex, gap, padding, flex-direction, flex-wrap and align-items on it are left out");
                }
                element.append_attribute("layout") = "Stack";
                element.append_attribute("direction") = "Horizontal";
                element.append_attribute("spacing") = Number(UISwitchComponent::kCaptionGap).c_str();
                element.append_attribute("crossAlign") = "Center";
                ++_report.elements;

                pugi::xml_node components = element.append_child("components");
                pugi::xml_node clicker = components.append_child("component");
                clicker.append_attribute("type") = "UIInputClicker";
                AddComponentAttribute(clicker, attrs, "disabled");
                pugi::xml_node toggle = components.append_child("component");
                toggle.append_attribute("type") = "UIToggleComponent";
                for (const StringView key : kToggleKeys) {
                    AddComponentAttribute(toggle, attrs, key);
                }
                AddElementComponents(element, attrs);

                pugi::xml_node children = element.append_child("children");
                pugi::xml_node caption = AppendPartChild(children, node, kCaptionSuffix);
                caption.append_attribute("flex") = "1";
                caption.append_attribute("height") = "100%";
                if (const String* fontSize = attrs.Find("fontSize")) {
                    caption.append_attribute("fontSize") = fontSize->c_str();
                }
                pugi::xml_node captionComponents = caption.append_child("components");
                AddTextComponent(captionComponents, attrs, false, kToggleTextDefaults);
                captionComponents.last_child().append_attribute(kFadeWhenDisabledKey) = "true";
                AddCounterComponent(caption, attrs);
                pugi::xml_node track = AppendPartChild(children, node, kSwitchSuffix);
                track.append_attribute("height") = "100%";
                track.append_attribute("aspectRatio") = Number(UISwitchComponent::kAreaAspect).c_str();
                pugi::xml_node look = track.append_child("components").append_child("component");
                look.append_attribute("type") = "UISwitchComponent";
                for (const StringView key : kSwitchKeys) {
                    AddComponentAttribute(look, attrs, key);
                }
            }

            /// A slider as one element with a clicker that leaves its plate still (`disabled`) and the slider component. The same form as the step
            void WriteSlider(pugi::xml_node parent, int index) {
                const WebNode& node = _nodes[index];
                const Attrs& attrs = _baseAttrs[index];

                pugi::xml_node element = parent.append_child("element");
                element.append_attribute("type") = TypeName(WebKind::Group);
                if (!node.name.empty()) {
                    element.append_attribute("name") = node.name.c_str();
                }
                for (const auto& [key, value] : attrs.Entries()) {
                    if (!IsKeyOf(kSliderKeys, key) && !IsKeyOf(kSwitchKeys, key) && !IsComponentKey(key) && key != "disabled") {
                        element.append_attribute(key.c_str()) = value.c_str();
                    }
                }
                ++_report.elements;

                pugi::xml_node components = element.append_child("components");
                pugi::xml_node clicker = components.append_child("component");
                clicker.append_attribute("type") = "UIInputClicker";
                clicker.append_attribute("stateLook") = "false";
                AddComponentAttribute(clicker, attrs, "disabled");
                pugi::xml_node slider = components.append_child("component");
                slider.append_attribute("type") = "UISliderComponent";
                for (const StringView key : kSliderKeys) {
                    AddComponentAttribute(slider, attrs, key);
                }
                for (const StringView key : kSwitchKeys) {
                    AddComponentAttribute(slider, attrs, key);
                }
                AddElementComponents(element, attrs);
            }

            /// A text field as one element with a clicker (`disabled`, the states of the box) and the field component
            void WriteInput(pugi::xml_node parent, int index) {
                const WebNode& node = _nodes[index];
                const Attrs& attrs = _baseAttrs[index];

                pugi::xml_node element = parent.append_child("element");
                element.append_attribute("type") = TypeName(WebKind::Group);
                if (!node.name.empty()) {
                    element.append_attribute("name") = node.name.c_str();
                }
                for (const auto& [key, value] : attrs.Entries()) {
                    if (!IsKeyOf(kFieldKeys, key) && !IsComponentKey(key) && key != "disabled") {
                        element.append_attribute(key.c_str()) = value.c_str();
                    }
                }
                ++_report.elements;

                pugi::xml_node components = element.append_child("components");
                pugi::xml_node clicker = components.append_child("component");
                clicker.append_attribute("type") = "UIInputClicker";
                AddComponentAttribute(clicker, attrs, "disabled");
                pugi::xml_node field = components.append_child("component");
                field.append_attribute("type") = "UITextFieldComponent";
                for (const StringView key : kFieldKeys) {
                    AddComponentAttribute(field, attrs, key);
                }
                AddElementComponents(element, attrs);
            }

            /// A chart as a plain element with the chart component, its series the items of the component
            void WriteChart(pugi::xml_node parent, int index) {
                const WebNode& node = _nodes[index];
                const Attrs& attrs = _baseAttrs[index];

                pugi::xml_node element = parent.append_child("element");
                element.append_attribute("type") = TypeName(WebKind::Group);
                if (!node.name.empty()) {
                    element.append_attribute("name") = node.name.c_str();
                }
                for (const auto& [key, value] : attrs.Entries()) {
                    const bool series = StringView(key).substr(0, kSeriesColorKey.size()) == kSeriesColorKey;
                    if (!series && !IsKeyOf(kChartKeys, key) && !IsComponentKey(key)) {
                        element.append_attribute(key.c_str()) = value.c_str();
                    }
                }
                ++_report.elements;

                pugi::xml_node chart = ComponentsOf(element).append_child("component");
                chart.append_attribute("type") = "UIChartComponent";
                for (const StringView key : kChartKeys) {
                    AddComponentAttribute(chart, attrs, key);
                }
                pugi::xml_node series = node.series.empty() ? pugi::xml_node() : chart.append_child("series");
                for (size_t i = 0; i < node.series.size(); ++i) {
                    const UIHtmlNode& html = _document.nodes[node.series[i]];
                    pugi::xml_node item = series.append_child("item");
                    item.append_attribute("data") = html.FindAttribute(kSeriesAttribute)->c_str();
                    if (const String* label = html.FindAttribute("data-label"); label != nullptr && !label->empty()) {
                        item.append_attribute("label") = label->c_str();
                    }
                    if (const String* color = attrs.Find(Format("{}{}", kSeriesColorKey, i + 1))) {
                        item.append_attribute("color") = color->c_str();
                    }
                    if (const String* text = html.FindAttribute("data-mode")) {
                        if (const auto mode = ModeOf(*text)) {
                            item.append_attribute("mode") = Format("{}", *mode).c_str();
                        }
                    }
                    if (const auto width = ReadSeriesWidth(html)) {
                        item.append_attribute("width") = Number(*width).c_str();
                    }
                }
                AddElementComponents(element, attrs);
            }

            void WriteNode(pugi::xml_node parent, int index) {
                const WebNode& node = _nodes[index];
                if (node.kind == WebKind::Chart) {
                    WriteChart(parent, index);
                    return;
                }
                if (node.kind == WebKind::Button) {
                    WriteButton(parent, index);
                    return;
                }
                if (node.kind == WebKind::Toggle) {
                    WriteToggle(parent, index);
                    return;
                }
                if (node.kind == WebKind::Slider) {
                    WriteSlider(parent, index);
                    return;
                }
                if (node.kind == WebKind::Input) {
                    WriteInput(parent, index);
                    return;
                }
                pugi::xml_node element = parent.append_child("element");
                element.append_attribute("type") = TypeName(node.kind);
                if (!node.name.empty()) {
                    element.append_attribute("name") = node.name.c_str();
                }
                const Attrs& attrs = _baseAttrs[index];
                const bool isText = node.kind == WebKind::Label;
                const bool isImage = node.kind == WebKind::Image;
                for (const auto& [key, value] : attrs.Entries()) {
                    if (!(isText && IsKeyOf(kTextComponentKeys, key)) && !(isImage && IsKeyOf(kImageKeys, key)) && !IsComponentKey(key)) {
                        element.append_attribute(key.c_str()) = value.c_str();
                    }
                }
                ++_report.elements;
                if (isText || isImage) {
                    pugi::xml_node component = element.append_child("components").append_child("component");
                    component.append_attribute("type") = isText ? "UITextComponent" : "UIImageComponent";
                    if (isText) {
                        for (const StringView key : kTextComponentKeys) {
                            AddComponentAttribute(component, attrs, key);
                        }
                    } else {
                        for (const StringView key : kImageKeys) {
                            AddComponentAttribute(component, attrs, key);
                        }
                    }
                }
                AddCounterComponent(element, attrs);
                AddElementComponents(element, attrs);
                if (!node.children.empty()) {
                    pugi::xml_node children = element.append_child("children");
                    for (const int child : node.children) {
                        WriteNode(children, child);
                    }
                }
            }

            static void AppendSet(pugi::xml_node overrides, const String& element, const Vector<Pair<String, String>>& values) {
                if (values.empty()) {
                    return;
                }
                pugi::xml_node set = overrides.append_child("set");
                set.append_attribute("element") = element.c_str();
                for (const auto& [key, value] : values) {
                    set.append_attribute(key.c_str()) = value.c_str();
                }
            }

            /// @p when is the condition of the media block, to which the states of @p variant are added
            void WriteVariant(pugi::xml_node variants, UIVariantCondition when, const VariantOutput& variant) const {
                if (variant.states != nullptr) {
                    for (const String& name : variant.states->names) {
                        when.states.push_back(PoolString::Intern(StringView(name)));
                    }
                }
                pugi::xml_node node = variants.append_child("variant");
                const String text = when.ToText();
                if (!text.empty()) {
                    node.append_attribute("when") = text.c_str();
                }
                pugi::xml_node overrides = node.append_child("overrides");
                for (const Override& entry : variant.overrides) {
                    const String& element = _nodes[entry.node].name;
                    // The text of an icon-left button and of a toggle is the caption's, and the tint of a button is its icon's
                    const bool captionHolds = IsIconLeft(entry.node) || _nodes[entry.node].kind == WebKind::Toggle;
                    Vector<Pair<String, String>> own;
                    Vector<Pair<String, String>> caption;
                    Vector<Pair<String, String>> icon;
                    for (const auto& value : entry.values) {
                        const bool ofCaption = captionHolds && (value.first == "fontSize" || value.first == "textColor");
                        (ofCaption ? caption : value.first == "tint" ? icon : own).push_back(value);
                    }
                    AppendSet(overrides, element, own);
                    AppendSet(overrides, Format("{}{}", element.c_str(), String(kCaptionSuffix).c_str()), caption);
                    AppendSet(overrides, Format("{}{}", element.c_str(), String(kIconSuffix).c_str()), icon);
                }
            }

            const UIHtmlDocument& _document;
            const UICssSheet& _sheet;
            Vector<WebNode>& _nodes;
            const Vector<Attrs>& _baseAttrs;
            ElementNames& _names;
            UIWebReport& _report;
        };

    }  // namespace

    namespace UIWebDetail {

        String WriteDocument(const UIHtmlDocument& document, const UICssSheet& sheet, Vector<WebNode>& nodes, const Vector<Attrs>& baseAttrs, const Vector<VariantOutput>& variants,
                             ElementNames& names, UIWebReport& report) {
            return Writer(document, sheet, nodes, baseAttrs, names, report).Write(variants);
        }

    }  // namespace UIWebDetail

}  // namespace BECore
