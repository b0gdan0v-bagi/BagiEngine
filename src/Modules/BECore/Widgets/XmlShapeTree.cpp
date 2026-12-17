#include "XmlShapeTree.h"

#include <BECore/Config/StringXmlWriter.h>
#include <BECore/Reflection/ReaderLimits.h>

namespace BECore {

    namespace {

        constexpr StringView kRootPlace = "the document element";

        [[nodiscard]] String Join(StringView place, StringView name) {
            return place.empty() ? String(name) : Format("{}.{}", place, name);
        }

        [[nodiscard]] StringView PlaceText(StringView place) {
            return place.empty() ? kRootPlace : place;
        }

        [[nodiscard]] PropertyError Refuse(PropertyErrorCode code, String message) {
            return PropertyError{code, eastl::move(message)};
        }

        [[nodiscard]] StringView Quoted(StringView text) {
            return text.substr(0, ReaderLimits::kMaxQuotedValueBytes);
        }

        /// The canonical text of a number attribute's text, or nothing when the whole text is not a number of that kind
        [[nodiscard]] Optional<String> CanonicalNumber(XmlAttributeKind kind, StringView text) {
            if (kind == XmlAttributeKind::Integer) {
                if (const Optional<int64_t> value = StringUtils::ParseNumber<int64_t>(text)) {
                    return ToString(*value);
                }
            } else if (const Optional<uint64_t> value = StringUtils::ParseNumber<uint64_t>(text)) {
                return ToString(*value);
            }
            return std::nullopt;
        }

        [[nodiscard]] std::expected<XmlShapeElement, String> ReadElement(pugi::xml_node node, const XmlShape& shape, const String& place) {
            XmlShapeElement out = MakeShapeElement(shape);
            for (size_t i = 0; i < shape.attributes.size(); ++i) {
                const XmlShapeAttribute& attribute = shape.attributes[i];
                const pugi::xml_attribute found = node.attribute(attribute.name.data());
                if (!found) {
                    continue;
                }
                if (attribute.kind == XmlAttributeKind::Text) {
                    out.attributes[i] = String(found.value());
                    continue;
                }
                Optional<String> canonical = CanonicalNumber(attribute.kind, found.value());
                if (!canonical) {
                    return std::unexpected(Format("{}: '{}' is not {} ('{}')", Join(place, attribute.name), attribute.name,
                                                  attribute.kind == XmlAttributeKind::Integer ? "a whole number" : "an unsigned whole number", Quoted(found.value())));
                }
                out.attributes[i] = eastl::move(*canonical);
            }
            for (size_t i = 0; i < shape.lists.size(); ++i) {
                const XmlShapeList& list = shape.lists[i];
                const pugi::xml_node holder = list.wrapper.empty() ? node : node.child(list.wrapper.data());
                size_t count = 0;
                for (pugi::xml_node child = holder.child(list.element.data()); child; child = child.next_sibling(list.element.data())) {
                    auto element = ReadElement(child, *list.shape, Format("{}[{}]", Join(place, list.name), count));
                    if (!element) {
                        return element;
                    }
                    out.lists[i].push_back(eastl::move(*element));
                    ++count;
                }
            }
            return out;
        }

        template <typename E>
        [[nodiscard]] std::expected<XmlShapeTargetOf<E>, PropertyError> Resolve(E& root, StringView text) {
            XmlShapeTargetOf<E> target;
            target.element = &root;
            if (text.empty()) {
                return target;
            }
            auto parsed = ParsePropertyPath(text);
            if (!parsed) {
                return std::unexpected(Refuse(parsed.error().code, Format("path '{}': {}", text, parsed.error().message)));
            }
            const Vector<PathSegment>& segments = parsed->segments;
            const auto refuse = [&](PropertyErrorCode code, size_t count, StringView why) {
                return std::unexpected(Refuse(code, Format("path '{}': {} (at '{}')", text, why, FormatPropertyPath(segments, count))));
            };

            E* current = &root;
            size_t at = 0;
            while (at < segments.size()) {
                const PathSegment& step = segments[at];
                if (step.kind != PathSegmentKind::Field) {
                    return refuse(PropertyErrorCode::invalid_path, at + 1, "expected a name here, not an index or a key");
                }
                const XmlShape& shape = *current->shape;
                if (const Optional<size_t> attribute = shape.FindAttribute(step.text)) {
                    if (at + 1 != segments.size()) {
                        return refuse(PropertyErrorCode::not_found, at + 2, Format("'{}' is a value and has nothing below it", step.text));
                    }
                    target.kind = XmlShapeTargetKind::Attribute;
                    target.element = current;
                    target.member = *attribute;
                    return target;
                }
                const Optional<size_t> list = shape.FindList(step.text);
                if (!list) {
                    return refuse(PropertyErrorCode::not_found, at + 1, Format("there is no attribute or list '{}' here", step.text));
                }
                if (at + 1 == segments.size()) {
                    target.kind = XmlShapeTargetKind::List;
                    target.element = current;
                    target.member = *list;
                    return target;
                }
                const PathSegment& position = segments[at + 1];
                if (position.kind != PathSegmentKind::Index) {
                    return refuse(PropertyErrorCode::invalid_path, at + 2, Format("'{}' is a list: an index `[i]` follows it", step.text));
                }
                auto& elements = current->lists[*list];
                if (position.index >= elements.size()) {
                    return refuse(PropertyErrorCode::not_found, at + 2, Format("the list '{}' has {} elements", step.text, elements.size()));
                }
                target.parent = current;
                target.member = *list;
                target.index = position.index;
                current = &elements[position.index];
                target.element = current;
                target.kind = XmlShapeTargetKind::Element;
                at += 2;
            }
            return target;
        }

        /// The canonical text of @p value for @p attribute, by the rules of SetShapeAttribute() except the read only one
        [[nodiscard]] std::expected<String, PropertyError> ConvertValue(const XmlShapeAttribute& attribute, const PropertyValue& value, StringView place) {
            const String where = Join(place, attribute.name);
            if (attribute.kind == XmlAttributeKind::Text) {
                const String* text = std::get_if<String>(&value);
                if (text == nullptr) {
                    return std::unexpected(Refuse(PropertyErrorCode::type_mismatch, Format("{}: a text is expected", where)));
                }
                if (text->size() > XmlShapeLimits::kMaxTextBytes) {
                    return std::unexpected(Refuse(PropertyErrorCode::out_of_range, Format("{}: the text of {} bytes is over the limit of {}", where, text->size(), XmlShapeLimits::kMaxTextBytes)));
                }
                if (text->find('\0') != String::npos) {
                    return std::unexpected(Refuse(PropertyErrorCode::out_of_range, Format("{}: the text holds a NUL character", where)));
                }
                return *text;
            }

            // A number is held as int64 when it fits, so the range is compared in one kind; `big` is an unsigned value past int64
            int64_t number = 0;
            bool big = false;
            if (const int64_t* signedValue = std::get_if<int64_t>(&value)) {
                if (attribute.kind == XmlAttributeKind::Unsigned && *signedValue < 0) {
                    return std::unexpected(Refuse(PropertyErrorCode::out_of_range, Format("{}: {} is below zero", where, *signedValue)));
                }
                number = *signedValue;
            } else if (const uint64_t* unsignedValue = std::get_if<uint64_t>(&value)) {
                if (*unsignedValue > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
                    if (attribute.kind == XmlAttributeKind::Integer) {
                        return std::unexpected(Refuse(PropertyErrorCode::out_of_range, Format("{}: {} does not fit a signed number", where, *unsignedValue)));
                    }
                    big = true;
                } else {
                    number = static_cast<int64_t>(*unsignedValue);
                }
            } else {
                return std::unexpected(Refuse(PropertyErrorCode::type_mismatch, Format("{}: a whole number is expected", where)));
            }
            if (attribute.range && (big || number < attribute.range->min || number > attribute.range->max)) {
                return std::unexpected(Refuse(PropertyErrorCode::out_of_range, Format("{}: the value is outside {}..{}", where, attribute.range->min, attribute.range->max)));
            }
            return big ? ToString(std::get<uint64_t>(value)) : ToString(number);
        }

        /// The JSON value @p json as the property value @p attribute takes
        [[nodiscard]] std::expected<PropertyValue, PropertyError> ReadAttributeJson(const XmlShapeAttribute& attribute, JsonView json, StringView place) {
            const String where = Join(place, attribute.name);
            if (attribute.kind == XmlAttributeKind::Text) {
                String text;
                if (!json.IsString() || !json.ReadText(text)) {
                    return std::unexpected(Refuse(PropertyErrorCode::type_mismatch, Format("{}: a text is expected", where)));
                }
                return PropertyValue(eastl::move(text));
            }
            if (!json.IsInteger()) {
                return std::unexpected(Refuse(PropertyErrorCode::type_mismatch, Format("{}: a whole number is expected", where)));
            }
            if (attribute.kind == XmlAttributeKind::Integer) {
                if (const Optional<int64_t> value = json.AsInt64()) {
                    return PropertyValue(*value);
                }
            } else if (const Optional<uint64_t> value = json.AsUint64()) {
                return PropertyValue(*value);
            }
            return std::unexpected(Refuse(PropertyErrorCode::out_of_range, Format("{}: the number does not fit", where)));
        }

        [[nodiscard]] std::expected<XmlShapeElement, PropertyError> ReadElementJson(JsonView value, const XmlShape& shape, StringView place) {
            if (!value.IsObject()) {
                return std::unexpected(Refuse(PropertyErrorCode::type_mismatch, Format("{}: an object is expected", PlaceText(place))));
            }
            XmlShapeElement out = MakeShapeElement(shape);
            Vector<uint8_t> listRead(shape.lists.size(), 0);
            String key;
            for (const JsonMember member : value.Members()) {
                key.clear();
                member.key.ReadText(key);
                if (const Optional<size_t> attribute = shape.FindAttribute(key)) {
                    if (out.attributes[*attribute]) {
                        return std::unexpected(Refuse(PropertyErrorCode::type_mismatch, Format("{}: '{}' is given twice", PlaceText(place), key)));
                    }
                    auto read = ReadAttributeJson(shape.attributes[*attribute], member.value, place);
                    if (!read) {
                        return std::unexpected(eastl::move(read.error()));
                    }
                    auto text = ConvertValue(shape.attributes[*attribute], *read, place);
                    if (!text) {
                        return std::unexpected(eastl::move(text.error()));
                    }
                    out.attributes[*attribute] = eastl::move(*text);
                } else if (const Optional<size_t> list = shape.FindList(key)) {
                    if (listRead[*list] != 0) {
                        return std::unexpected(Refuse(PropertyErrorCode::type_mismatch, Format("{}: '{}' is given twice", PlaceText(place), key)));
                    }
                    listRead[*list] = 1;
                    auto elements = ReadShapeListJson(member.value, *shape.lists[*list].shape, Join(place, key));
                    if (!elements) {
                        return std::unexpected(eastl::move(elements.error()));
                    }
                    out.lists[*list] = eastl::move(*elements);
                } else {
                    return std::unexpected(Refuse(PropertyErrorCode::not_found, Format("{}: there is no attribute or list '{}'", PlaceText(place), Quoted(key))));
                }
            }
            for (size_t i = 0; i < shape.attributes.size(); ++i) {
                if (shape.attributes[i].required && !out.attributes[i]) {
                    return std::unexpected(Refuse(PropertyErrorCode::not_found, Format("{}: the required '{}' is missing", PlaceText(place), shape.attributes[i].name)));
                }
            }
            return out;
        }

    }  // namespace

    const String* XmlShapeElement::FindAttribute(StringView name) const {
        if (shape == nullptr) {
            return nullptr;
        }
        const Optional<size_t> index = shape->FindAttribute(name);
        return index && attributes[*index] ? &*attributes[*index] : nullptr;
    }

    const Vector<XmlShapeElement>* XmlShapeElement::FindList(StringView name) const {
        if (shape == nullptr) {
            return nullptr;
        }
        const Optional<size_t> index = shape->FindList(name);
        return index ? &lists[*index] : nullptr;
    }

    XmlShapeElement MakeShapeElement(const XmlShape& shape) {
        XmlShapeElement element;
        element.shape = &shape;
        element.attributes.resize(shape.attributes.size());
        element.lists.resize(shape.lists.size());
        return element;
    }

    std::expected<XmlShapeElement, String> ReadShapeTree(pugi::xml_node root, const XmlShape& shape) {
        return ReadElement(root, shape, String());
    }

    void AppendShapeElement(pugi::xml_node parent, StringView name, const XmlShapeElement& element) {
        pugi::xml_node node = parent.append_child(name.data());
        const XmlShape& shape = *element.shape;
        for (size_t i = 0; i < shape.attributes.size(); ++i) {
            if (const Optional<String>& value = element.attributes[i]) {
                node.append_attribute(shape.attributes[i].name.data()).set_value(value->c_str(), value->size());
            }
        }
        for (size_t i = 0; i < shape.lists.size(); ++i) {
            if (element.lists[i].empty()) {
                continue;
            }
            const XmlShapeList& list = shape.lists[i];
            pugi::xml_node holder = list.wrapper.empty() ? node : node.append_child(list.wrapper.data());
            for (const XmlShapeElement& item : element.lists[i]) {
                AppendShapeElement(holder, list.element, item);
            }
        }
    }

    String WriteShapeForm(const XmlShapeElement& root, StringView rootElement) {
        pugi::xml_document document;
        AppendShapeElement(document, rootElement, root);
        StringXmlWriter writer;
        document.print(writer, "", pugi::format_raw);
        return eastl::move(writer.text);
    }

    std::expected<XmlShapeElement, String> ParseShapeForm(StringView form, const XmlShape& shape) {
        pugi::xml_document document;
        const pugi::xml_parse_result parsed = document.load_buffer(form.data(), form.size(), pugi::parse_default, pugi::encoding_utf8);
        if (!parsed) {
            return std::unexpected(String(parsed.description()));
        }
        return ReadShapeTree(document.document_element(), shape);
    }

    std::expected<XmlShapeTarget, PropertyError> ResolveShapePath(XmlShapeElement& root, StringView path) {
        return Resolve(root, path);
    }

    std::expected<XmlShapeConstTarget, PropertyError> ResolveShapePath(const XmlShapeElement& root, StringView path) {
        return Resolve(root, path);
    }

    Optional<PropertyValue> GetShapeAttribute(const XmlShapeElement& element, size_t attribute) {
        const Optional<String>& text = element.attributes[attribute];
        if (!text) {
            return std::nullopt;
        }
        switch (element.shape->attributes[attribute].kind) {
            case XmlAttributeKind::Integer:
                return PropertyValue(*StringUtils::ParseNumber<int64_t>(*text));
            case XmlAttributeKind::Unsigned:
                return PropertyValue(*StringUtils::ParseNumber<uint64_t>(*text));
            case XmlAttributeKind::Text:
                break;
        }
        return PropertyValue(*text);
    }

    std::expected<void, PropertyError> SetShapeAttribute(XmlShapeElement& element, size_t attribute, const PropertyValue& value, StringView place) {
        const XmlShapeAttribute& declared = element.shape->attributes[attribute];
        if (declared.readOnly) {
            return std::unexpected(Refuse(PropertyErrorCode::read_only, Format("{}: the attribute is read only", Join(place, declared.name))));
        }
        auto text = ConvertValue(declared, value, place);
        if (!text) {
            return std::unexpected(eastl::move(text.error()));
        }
        element.attributes[attribute] = eastl::move(*text);
        return {};
    }

    void WriteShapeJson(const XmlShapeElement& element, JsonWriter& writer) {
        const XmlShape& shape = *element.shape;
        writer.BeginObject();
        for (size_t i = 0; i < shape.attributes.size(); ++i) {
            const Optional<PropertyValue> value = GetShapeAttribute(element, i);
            if (!value) {
                continue;
            }
            writer.Key(shape.attributes[i].name);
            if (const int64_t* signedValue = std::get_if<int64_t>(&*value)) {
                writer.Value(*signedValue);
            } else if (const uint64_t* unsignedValue = std::get_if<uint64_t>(&*value)) {
                writer.Value(*unsignedValue);
            } else {
                writer.Value(StringView(std::get<String>(*value)));
            }
        }
        for (size_t i = 0; i < shape.lists.size(); ++i) {
            writer.Key(shape.lists[i].name);
            WriteShapeListJson(element.lists[i], writer);
        }
        writer.EndObject();
    }

    void WriteShapeListJson(const Vector<XmlShapeElement>& elements, JsonWriter& writer) {
        writer.BeginArray();
        for (const XmlShapeElement& element : elements) {
            WriteShapeJson(element, writer);
        }
        writer.EndArray();
    }

    std::expected<PropertyValue, PropertyError> ReadShapeAttributeJson(const XmlShapeAttribute& attribute, JsonView json, StringView place) {
        return ReadAttributeJson(attribute, json, place);
    }

    std::expected<XmlShapeElement, PropertyError> ReadShapeJson(JsonView value, const XmlShape& shape, StringView place) {
        return ReadElementJson(value, shape, place);
    }

    std::expected<Vector<XmlShapeElement>, PropertyError> ReadShapeListJson(JsonView value, const XmlShape& shape, StringView place) {
        if (!value.IsArray()) {
            return std::unexpected(Refuse(PropertyErrorCode::type_mismatch, Format("{}: an array is expected", PlaceText(place))));
        }
        if (value.Size() > XmlShapeLimits::kMaxListElements) {
            return std::unexpected(Refuse(PropertyErrorCode::out_of_range, Format("{}: {} elements are over the limit of {}", PlaceText(place), value.Size(), XmlShapeLimits::kMaxListElements)));
        }
        Vector<XmlShapeElement> out;
        out.reserve(value.Size());
        size_t count = 0;
        for (const JsonView item : value.Items()) {
            auto element = ReadElementJson(item, shape, Format("{}[{}]", place, count));
            if (!element) {
                return std::unexpected(eastl::move(element.error()));
            }
            out.push_back(eastl::move(*element));
            ++count;
        }
        return out;
    }

}  // namespace BECore
