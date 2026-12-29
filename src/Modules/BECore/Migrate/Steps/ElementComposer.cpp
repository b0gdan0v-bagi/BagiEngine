#include "ElementComposer.h"

#include <BECore/Migrate/MigrationStep.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore::Migrate {

    namespace {

        constexpr StringView kCanvasType = "UICanvasComponent";

        /// The fields of `UILabel` that `UITextComponent` has under the same names; `textEffects` is the last two
        constexpr StringView kTextAttributes[] = {
            "text", "font", "fontFamily", "fontWeight", "textColor", "align", "verticalAlign", "overflow", "wrap", "lineSpacing", "minFontSize", "textOutline", "textShadow",
        };
        constexpr StringView kStackAttributes[] = {"layout", "direction", "spacing", "padding", "crossAlign", "wrapChildren"};

        String AttributeText(const WrittenAttributes& attributes) {
            String out;
            for (const WrittenAttribute& attribute : attributes) {
                out += Format(" {}=\"{}\"", attribute.name, attribute.value);
            }
            return out;
        }

        String ComponentText(StringView type, const WrittenAttributes& attributes) {
            return Format("<component type=\"{}\"{}/>", type, AttributeText(attributes));
        }

        /// The raw text with each line break or tab as the space a parser reads there: indenting a fragment would else add to the value
        String OnOneLine(StringView raw) {
            String out;
            out.reserve(raw.size());
            for (size_t i = 0; i < raw.size(); ++i) {
                const char c = raw[i];
                if (c == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n') {
                    continue;
                }
                out.push_back(c == '\r' || c == '\n' || c == '\t' ? ' ' : c);
            }
            return out;
        }

        XmlTextElement& CanvasOf(XmlTextElement& element, XmlTextDocument& document) {
            for (XmlTextElement* node = element.Parent(); node != nullptr; node = node->Parent()) {
                if (StringView(node->Name()) == "component" && StringView(node->Get("type").value_or(String{})) == kCanvasType) {
                    return *node;
                }
            }
            return document.Root();
        }

    }  // namespace

    String AttributeValueText(const XmlTextElement& element, StringView name) {
        if (Optional<String> raw = element.GetRaw(name); raw && raw->find('"') == String::npos) {
            return OnOneLine(*raw);
        }
        return EscapeXmlAttribute(element.Get(name).value_or(String{}));
    }

    bool HasValue(const XmlTextElement& element, StringView name) {
        return !element.Get(name).value_or(String{}).empty();
    }

    void AppendGiven(WrittenAttributes& out, const XmlTextElement& element, Span<const StringView> names) {
        for (const StringView name : names) {
            if (element.Has(name)) {
                out.push_back({name, AttributeValueText(element, name)});
            }
        }
    }

    Span<const StringView> TextAttributeNames() {
        return kTextAttributes;
    }

    WrittenAttributes TextAttributesOf(const XmlTextElement& element, Span<const Pair<StringView, StringView>> defaults) {
        WrittenAttributes text;
        for (const StringView name : kTextAttributes) {
            if (element.Has(name)) {
                text.push_back({name, AttributeValueText(element, name)});
                continue;
            }
            for (const auto& [attribute, value] : defaults) {
                if (attribute == name) {
                    text.push_back({name, String(value)});
                }
            }
        }
        return text;
    }

    String StackAttributesOf(const XmlTextElement& element) {
        String own;
        for (const StringView attribute : kStackAttributes) {
            if (element.Has(attribute)) {
                own = own.empty() ? String(attribute) : Format("{}, {}", own, attribute);
            }
        }
        return own;
    }

    void RemoveAttributes(XmlTextElement& element, FunctionRef<bool(StringView)> moved) {
        for (const String& name : element.AttributeNames()) {
            if (moved(name)) {
                element.Remove(name);
            }
        }
    }

    String ChildElementText(const WrittenAttributes& attributes, StringView component, const WrittenAttributes& componentAttributes) {
        return Format("<element type=\"{}\"{}><components>{}</components></element>", kComposedType, AttributeText(attributes), ComponentText(component, componentAttributes));
    }

    std::expected<void, XmlTextError> AddComponents(XmlTextElement& element, Span<const WrittenComponent> components) {
        auto holder = element.AddChild("<components/>", size_t{0});
        if (!holder) {
            return std::unexpected(std::move(holder.error()));
        }
        for (const auto& [type, attributes] : components) {
            if (auto added = (*holder)->AddChild(ComponentText(type, attributes)); !added) {
                return std::unexpected(std::move(added.error()));
            }
        }
        return {};
    }

    std::expected<void, XmlTextError> AddChildElements(XmlTextElement& element, Span<const String> fragments) {
        auto holder = element.AddChild("<children/>");
        if (!holder) {
            return std::unexpected(std::move(holder.error()));
        }
        for (const String& fragment : fragments) {
            if (auto added = (*holder)->AddChild(fragment); !added) {
                return std::unexpected(std::move(added.error()));
            }
        }
        return {};
    }

    Optional<String> VariantOverrides::Refusal(XmlTextElement& element, StringView label, const String& name, FunctionRef<bool(StringView)> moved) {
        if (name.empty()) {
            return std::nullopt;
        }
        Vector<String> named;
        for (const String& attribute : AttributesSetOn(CanvasOf(element, _document), name)) {
            if (moved(attribute) && eastl::find(named.begin(), named.end(), attribute) == named.end()) {
                named.push_back(attribute);
            }
        }
        if (named.empty()) {
            return std::nullopt;
        }
        eastl::sort(named.begin(), named.end());
        String joined;
        for (const String& attribute : named) {
            if (!joined.empty()) {
                joined += ", ";
            }
            joined += attribute;
        }
        return Format("{} is composed, and a variant sets {} on it: after the move that override names an attribute the element no longer has", label, joined);
    }

    const Vector<String>& VariantOverrides::AttributesSetOn(XmlTextElement& canvas, const String& name) {
        auto found = _canvases.find(&canvas);
        if (found == _canvases.end()) {
            ByElement read;
            for (const XmlTextElement* set : canvas.FindAll([](const XmlTextElement& element) { return StringView(element.Name()) == "set"; })) {
                if (const Optional<String> target = set->Get("element"); target) {
                    Vector<String>& attributes = read[*target];
                    for (String& attribute : set->AttributeNames()) {
                        attributes.push_back(std::move(attribute));
                    }
                }
            }
            found = _canvases.insert({&canvas, std::move(read)}).first;
        }
        return found->second[name];
    }

    void ReportComposed(MigrationContext& context, const XmlTextElement& element, StringView label, StringView name, const std::expected<String, XmlTextError>& became) {
        if (!became) {
            context.Fail(&element, Format("{} cannot be composed: {}", label, became.error().message));
            return;
        }
        context.Report(&element, Format("{}: {}", name.empty() ? StringView("(no name)") : name, *became));
    }

}  // namespace BECore::Migrate
