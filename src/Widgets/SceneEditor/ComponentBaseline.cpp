#include "ComponentBaseline.h"

#include <BECore/Reflection/TypeRegistry.h>

namespace BECore {

    namespace {

        /// The longest text of a value, in bytes: it is one line of a tooltip
        constexpr size_t kMaxValueTextBytes = 96;

        String JoinAttributes(pugi::xml_node element) {
            String text;
            for (const pugi::xml_attribute attribute : element.attributes()) {
                if (!text.empty()) {
                    text += ", ";
                }
                text += "{}={}"_format(attribute.name(), attribute.value());
            }
            return text;
        }

        String Describe(const TypeDesc& type, StringView name, pugi::xml_node root) {
            for (const pugi::xml_attribute attribute : root.attributes()) {
                if (name == attribute.name()) {
                    return *attribute.value() != '\0' ? String(attribute.value()) : String("empty");
                }
            }
            for (const pugi::xml_node child : root.children()) {
                if (name != child.name()) {
                    continue;
                }
                const TypeDesc& shown = type.kind == TypeKind::Optional && type.element != nullptr ? *type.element : type;
                if (shown.kind == TypeKind::List || shown.kind == TypeKind::Map) {
                    size_t items = 0;
                    for (pugi::xml_node item = child.first_child(); item; item = item.next_sibling()) {
                        ++items;
                    }
                    return items == 0 ? String("empty") : "{} items"_format(items);
                }
                String text = JoinAttributes(child);
                if (child.first_child()) {
                    text += text.empty() ? "..." : ", ...";
                }
                return text.empty() ? String("empty") : text;
            }
            return "none";
        }

        /// Cuts @p text to the longest text of a value, never inside a UTF-8 sequence
        void CutToOneTooltipLine(String& text) {
            if (text.size() <= kMaxValueTextBytes) {
                return;
            }
            constexpr uint8_t kContinuationMask = 0xC0;
            constexpr uint8_t kContinuationBits = 0x80;
            size_t size = kMaxValueTextBytes;
            while (size > 0 && (static_cast<uint8_t>(text[size]) & kContinuationMask) == kContinuationBits) {
                --size;
            }
            text.resize(size);
            text += "...";
        }

    }  // namespace

    String DescribeSavedValue(const TypeDesc& type, StringView name, pugi::xml_node root) {
        String text = Describe(type, name, root);
        CutToOneTooltipLine(text);
        return text;
    }

}  // namespace BECore
