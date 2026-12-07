#include "NodeOverridePath.h"

namespace BECore {

    namespace {

        bool IsNameStart(char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
        }

        /// A field or an attribute name. Narrower than XML: no step separator, and a patch may make an element of it
        bool IsName(StringView text) {
            if (text.empty() || !IsNameStart(text.front())) {
                return false;
            }
            for (const char c : text) {
                if (!IsNameStart(c) && !(c >= '0' && c <= '9') && c != '-') {
                    return false;
                }
            }
            return true;
        }

        bool IsFieldEnd(char c) {
            return c == kOverrideStepSeparator || c == kOverrideSelectorOpen;
        }

    }  // namespace

    std::expected<NodeOverrideSelector, String> ParseNodeOverrideSelector(StringView text) {
        if (text.find(kOverrideSelectorOpen) != StringView::npos || text.find(kOverrideSelectorClose) != StringView::npos) {
            return std::unexpected(Format("the selector '{}' holds a bracket", text));
        }
        NodeOverrideSelector selector;
        selector.value = text;
        if (const size_t assign = text.find(kOverrideSelectorAssign); assign != StringView::npos) {
            selector.attribute = text.substr(0, assign);
            selector.value = text.substr(assign + 1);
            if (!IsName(selector.attribute)) {
                return std::unexpected(Format("'{}' of the selector '{}' is not an attribute name", selector.attribute, text));
            }
        }
        if (selector.value.empty()) {
            return std::unexpected(Format("the selector '{}' has no value", text));
        }
        return selector;
    }

    std::expected<NodeOverridePath, String> ParseNodeOverridePath(StringView text) {
        NodeOverridePath path;
        size_t at = 0;
        while (true) {
            size_t end = at;
            while (end < text.size() && !IsFieldEnd(text[end])) {
                ++end;
            }
            NodeOverrideStep step;
            step.field = text.substr(at, end - at);
            if (!IsName(step.field)) {
                return std::unexpected(Format("'{}' is not a field name", step.field));
            }
            if (end < text.size() && text[end] == kOverrideSelectorOpen) {
                const size_t close = text.find(kOverrideSelectorClose, end + 1);
                if (close == StringView::npos) {
                    return std::unexpected(Format("the selector of '{}' is not closed", step.field));
                }
                const auto selector = ParseNodeOverrideSelector(text.substr(end + 1, close - end - 1));
                if (!selector) {
                    return std::unexpected(selector.error());
                }
                step.selector = *selector;
                end = close + 1;
            }
            path.push_back(step);
            if (end == text.size()) {
                return path;
            }
            if (text[end] != kOverrideStepSeparator) {
                return std::unexpected(Format("'{}' follows the selector of '{}'", text.substr(end), step.field));
            }
            at = end + 1;
        }
    }

    void AppendNodeOverrideSelector(String& out, const NodeOverrideSelector& selector) {
        // A value with a `=` is written with its attribute, or the part before it would be read as one
        if (selector.attribute != kOverrideKeyAttribute || selector.value.find(kOverrideSelectorAssign) != StringView::npos) {
            out.append(selector.attribute.begin(), selector.attribute.end());
            out.push_back(kOverrideSelectorAssign);
        }
        out.append(selector.value.begin(), selector.value.end());
    }

    String WriteNodeOverridePath(Span<const NodeOverrideStep> steps) {
        String out;
        for (const NodeOverrideStep& step : steps) {
            if (!out.empty()) {
                out.push_back(kOverrideStepSeparator);
            }
            out.append(step.field.begin(), step.field.end());
            if (step.selector) {
                out.push_back(kOverrideSelectorOpen);
                AppendNodeOverrideSelector(out, *step.selector);
                out.push_back(kOverrideSelectorClose);
            }
        }
        return out;
    }

    pugi::xml_node FindOnlyChildElement(pugi::xml_node parent, StringView name) {
        pugi::xml_node found;
        for (pugi::xml_node child = parent.first_child(); child; child = child.next_sibling()) {
            if (child.type() != pugi::node_element || StringView{child.name()} != name) {
                continue;
            }
            if (found) {
                return {};
            }
            found = child;
        }
        return found;
    }

    pugi::xml_node FindSelectedElement(pugi::xml_node list, const NodeOverrideSelector& selector) {
        for (pugi::xml_node item = list.first_child(); item; item = item.next_sibling()) {
            if (item.type() != pugi::node_element) {
                continue;
            }
            for (pugi::xml_attribute attr = item.first_attribute(); attr; attr = attr.next_attribute()) {
                if (StringView{attr.name()} == selector.attribute && StringView{attr.value()} == selector.value) {
                    return item;
                }
            }
        }
        return {};
    }

    pugi::xml_node ResolveNodeOverridePath(pugi::xml_node root, Span<const NodeOverrideStep> steps) {
        pugi::xml_node element = root;
        for (const NodeOverrideStep& step : steps) {
            element = FindOnlyChildElement(element, step.field);
            if (step.selector) {
                element = FindSelectedElement(element, *step.selector);
            }
            if (!element) {
                break;
            }
        }
        return element;
    }

}  // namespace BECore
