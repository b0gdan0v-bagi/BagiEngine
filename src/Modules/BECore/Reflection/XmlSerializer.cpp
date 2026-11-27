#include <BECore/Config/StringXmlWriter.h>
#include <BECore/File/File.h>
#include <BECore/Reflection/XmlSerializer.h>

namespace BECore {

    namespace {

        /// The shortest text that reads back to the same number. pugixml's own `set_value(float)` is `%.9g` (116.67f becomes
        /// 116.669998), which rewrites every number a person typed in a file the editors save.
        template <typename T>
        String ShortestText(T value) {
            return Format("{}", value);
        }

        // The lookups of pugixml's child(name) and attribute(name) over a view, so no name is copied to get a NUL
        pugi::xml_node FindChild(pugi::xml_node parent, StringView name) {
            if (name.empty()) {
                return pugi::xml_node();
            }
            for (pugi::xml_node child = parent.first_child(); child; child = child.next_sibling()) {
                if (StringView(child.name()) == name) {
                    return child;
                }
            }
            return pugi::xml_node();
        }

        pugi::xml_attribute FindAttribute(pugi::xml_node node, StringView name) {
            if (name.empty()) {
                return pugi::xml_attribute();
            }
            for (pugi::xml_attribute attribute = node.first_attribute(); attribute; attribute = attribute.next_attribute()) {
                if (StringView(attribute.name()) == name) {
                    return attribute;
                }
            }
            return pugi::xml_attribute();
        }

        pugi::xml_node AppendElement(pugi::xml_node parent, StringView name) {
            pugi::xml_node element = parent.append_child(pugi::node_element);
            element.set_name(name.data(), name.size());
            return element;
        }

        /// Calls @p set with the arguments of the pugixml setter that spells @p value, the same for an element's text and an attribute
        template <typename T, typename TSet>
        void SetXmlText(const T& value, TSet set) {
            if constexpr (std::is_same_v<T, bool>) {
                set(value ? "true" : "false");
            } else if constexpr (std::is_floating_point_v<T>) {
                set(ShortestText(value).c_str());
            } else if constexpr (std::is_same_v<T, StringView>) {
                set(value.data(), value.size());
            } else if constexpr (std::is_same_v<T, PoolString>) {
                const StringView text = value.ToStringView();
                set(text.data(), text.size());
            } else if constexpr (std::is_signed_v<T> && sizeof(T) > sizeof(int)) {
                set(static_cast<long long>(value));
            } else if constexpr (std::is_signed_v<T>) {
                set(static_cast<int>(value));
            } else if constexpr (sizeof(T) > sizeof(unsigned int)) {
                set(static_cast<unsigned long long>(value));
            } else {
                set(static_cast<unsigned int>(value));
            }
        }

    }  // namespace

    XmlSerializer::XmlSerializer() {
        _nodeStack.push_back(_document.append_child("root"));
    }

    bool XmlSerializer::SaveToFile(const Path& path) const {
        // In place like pugi::save_file did; the path goes in as UTF-8, which save_file(const char*) is not on Windows
        auto file = File::Open(path, FileMode::Write);
        if (!file || !file->Write(SaveToString())) {
            return false;
        }
        return file->Close().has_value();
    }

    String XmlSerializer::SaveToString() const {
        StringXmlWriter writer;
        _document.save(writer, "  ");
        return eastl::move(writer.text);
    }

    pugi::xml_node XmlSerializer::GetOrCreateChild(StringView name) {
        if (_nodeStack.empty()) {
            return pugi::xml_node();
        }

        pugi::xml_node parent = _nodeStack.back();

        pugi::xml_node child = FindChild(parent, name);
        if (!child) {
            child = AppendElement(parent, name);
        }
        return child;
    }

    pugi::xml_attribute XmlSerializer::GetOrCreateAttribute(StringView name) {
        if (_nodeStack.empty()) {
            return pugi::xml_attribute();
        }

        pugi::xml_node node = _nodeStack.back();

        pugi::xml_attribute attr = FindAttribute(node, name);
        if (!attr) {
            attr = node.append_attribute("");
            attr.set_name(name.data(), name.size());
        }
        return attr;
    }

    template <typename T>
    void XmlSerializer::WriteValue(StringView name, const T& value) {
        pugi::xml_node node = GetOrCreateChild(name);
        SetXmlText(value, [&node](auto... args) { node.text().set(args...); });
    }

    template <typename T>
    void XmlSerializer::WriteAttributeValue(StringView name, const T& value) {
        pugi::xml_attribute attr = GetOrCreateAttribute(name);
        SetXmlText(value, [&attr](auto... args) { attr.set_value(args...); });
    }

    // =============================================================================
    // Write methods (child elements)
    // =============================================================================

    void XmlSerializer::Write(StringView name, bool value) {
        WriteValue(name, value);
    }

    void XmlSerializer::Write(StringView name, int8_t value) {
        WriteValue(name, value);
    }

    void XmlSerializer::Write(StringView name, uint8_t value) {
        WriteValue(name, value);
    }

    void XmlSerializer::Write(StringView name, int16_t value) {
        WriteValue(name, value);
    }

    void XmlSerializer::Write(StringView name, uint16_t value) {
        WriteValue(name, value);
    }

    void XmlSerializer::Write(StringView name, int32_t value) {
        WriteValue(name, value);
    }

    void XmlSerializer::Write(StringView name, uint32_t value) {
        WriteValue(name, value);
    }

    void XmlSerializer::Write(StringView name, int64_t value) {
        WriteValue(name, value);
    }

    void XmlSerializer::Write(StringView name, uint64_t value) {
        WriteValue(name, value);
    }

    void XmlSerializer::Write(StringView name, float value) {
        WriteValue(name, value);
    }

    void XmlSerializer::Write(StringView name, double value) {
        WriteValue(name, value);
    }

    void XmlSerializer::Write(StringView name, StringView value) {
        WriteValue(name, value);
    }

    void XmlSerializer::Write(StringView name, const PoolString& value) {
        WriteValue(name, value);
    }

    // =============================================================================
    // WriteAttribute methods (XML attributes)
    // =============================================================================

    void XmlSerializer::WriteAttribute(StringView name, bool value) {
        WriteAttributeValue(name, value);
    }

    void XmlSerializer::WriteAttribute(StringView name, int8_t value) {
        WriteAttributeValue(name, value);
    }

    void XmlSerializer::WriteAttribute(StringView name, uint8_t value) {
        WriteAttributeValue(name, value);
    }

    void XmlSerializer::WriteAttribute(StringView name, int16_t value) {
        WriteAttributeValue(name, value);
    }

    void XmlSerializer::WriteAttribute(StringView name, uint16_t value) {
        WriteAttributeValue(name, value);
    }

    void XmlSerializer::WriteAttribute(StringView name, int32_t value) {
        WriteAttributeValue(name, value);
    }

    void XmlSerializer::WriteAttribute(StringView name, uint32_t value) {
        WriteAttributeValue(name, value);
    }

    void XmlSerializer::WriteAttribute(StringView name, int64_t value) {
        WriteAttributeValue(name, value);
    }

    void XmlSerializer::WriteAttribute(StringView name, uint64_t value) {
        WriteAttributeValue(name, value);
    }

    void XmlSerializer::WriteAttribute(StringView name, float value) {
        WriteAttributeValue(name, value);
    }

    void XmlSerializer::WriteAttribute(StringView name, double value) {
        WriteAttributeValue(name, value);
    }

    void XmlSerializer::WriteAttribute(StringView name, StringView value) {
        WriteAttributeValue(name, value);
    }

    void XmlSerializer::WriteAttribute(StringView name, const PoolString& value) {
        WriteAttributeValue(name, value);
    }

    // =============================================================================
    // Object nesting
    // =============================================================================

    bool XmlSerializer::BeginObject(StringView name) {
        pugi::xml_node node = GetOrCreateChild(name);
        _nodeStack.push_back(node);
        return true;
    }

    void XmlSerializer::EndObject() {
        if (_nodeStack.size() > 1) {
            _nodeStack.pop_back();
        }
    }

    // =============================================================================
    // Array support
    // =============================================================================

    bool XmlSerializer::BeginArray(StringView name, StringView elementName, size_t& count) {
        pugi::xml_node node = GetOrCreateChild(name);
        _nodeStack.push_back(node);

        ArrayContext ctx;
        ctx.parentNode = node;
        ctx.elementName = String(elementName.data(), elementName.size());
        ctx.currentIndex = 0;
        _arrayStack.push_back(eastl::move(ctx));

        return true;
    }

    void XmlSerializer::EndArray() {
        if (!_arrayStack.empty()) {
            _arrayStack.pop_back();
        }
        if (_nodeStack.size() > 1) {
            _nodeStack.pop_back();
        }
    }

    bool XmlSerializer::BeginArrayElement() {
        if (_arrayStack.empty()) {
            return false;
        }
        const ArrayContext& ctx = _arrayStack.back();
        pugi::xml_node elem = AppendElement(_nodeStack.back(), ctx.elementName);
        _nodeStack.push_back(elem);
        return true;
    }

    void XmlSerializer::EndArrayElement() {
        if (_nodeStack.size() > 1) {
            _nodeStack.pop_back();
        }
    }

}  // namespace BECore
