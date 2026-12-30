#include "ContentSnapshot.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// What @p path names in @p json, which holds an object of @p type; empty where the walk cannot follow ("WriteSnapshotPart")
        Optional<JsonView> FindInSnapshot(JsonView json, const TypeInfo& type, const PropertyPath& path) {
            const TypeInfo* object = &type;  // of `json`, while that is an object of a known type
            const TypeDesc* held = nullptr;  // of `json`, below the first step
            for (const PathSegment& segment : path.segments) {
                if (segment.kind == PathSegmentKind::Field && object != nullptr) {
                    const Vector<FieldRef> fields = TypeRegistry::GetInstance().AllFields(*object);
                    const auto field = eastl::find_if(fields.begin(), fields.end(), [&segment](const FieldRef& ref) { return ref.field->name == StringView(segment.text); });
                    const Optional<JsonView> member = json.Find(segment.text);
                    if (field == fields.end() || !member) {
                        return std::nullopt;
                    }
                    held = field->field->type;
                    json = *member;
                } else if (segment.kind == PathSegmentKind::Index && held != nullptr && held->kind == TypeKind::List && segment.index < json.Size()) {
                    uint32_t at = 0;
                    for (const JsonView item : json.Items()) {
                        if (at++ == segment.index) {
                            json = item;
                            break;
                        }
                    }
                    held = held->element;
                } else {
                    return std::nullopt;
                }
                const bool isObject = held->kind == TypeKind::Object || held->kind == TypeKind::Pointer;
                object = isObject ? TypeRegistry::GetInstance().Find(held->ObjectHash()) : nullptr;
            }
            return json;
        }

    }  // namespace

    std::expected<void, ControlError> WriteSnapshotPart(StringView object, const TypeInfo& type, const PropertyPath& path, StringView shownPath, JsonWriter& writer) {
        JsonTape tape;
        if (const auto parsed = tape.Parse(object); !parsed) {
            return std::unexpected(MakeControlError(ControlErrors::kInternalError, Format("the object cannot be written as JSON: {}", parsed.error().message)));
        }
        const Optional<JsonView> found = FindInSnapshot(JsonView(tape, 0), type, path);
        if (!found) {
            return std::unexpected(MakePropertyControlError({PropertyErrorCode::not_a_value, Format("'{}' cannot be read on its own: read the value around it", shownPath)}));
        }
        WriteJson(writer, *found);
        return {};
    }

    std::expected<String, ControlError> ReplaceAtPath(StringView whole, const PropertyPath& path, StringView raw) {
        JsonTape replacement;
        if (const auto parsed = replacement.Parse(raw); !parsed) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("the value is no JSON: {}", parsed.error().message)));
        }
        if (path.segments.empty()) {
            return String(raw);
        }
        JsonTape tape;
        if (const auto parsed = tape.Parse(whole); !parsed) {
            return std::unexpected(MakeControlError(ControlErrors::kInternalError, Format("the object cannot be written as JSON: {}", parsed.error().message)));
        }
        JsonView at(tape, 0);
        for (size_t i = 0; i < path.segments.size(); ++i) {
            const PathSegment& segment = path.segments[i];
            const bool last = i + 1 == path.segments.size();
            const String place = FormatPropertyPath(path.segments, i + 1);
            if (segment.kind == PathSegmentKind::Field) {
                if (!at.IsObject()) {
                    return RefuseProperty(PropertyErrorCode::invalid_path, Format("'{}': the value above is no object", place));
                }
                const Optional<JsonView> member = at.Find(segment.text);
                if (!member && last) {
                    // The object's closing brace is its last byte: a new member goes in front of it
                    String key;
                    JsonWriter keyWriter(key);
                    keyWriter.Value(StringView(segment.text));
                    const StringView object = at.Raw();
                    const size_t close = static_cast<size_t>(object.data() - whole.data()) + object.size() - 1;
                    String made(whole.data(), close);
                    made += at.Size() == 0 ? "" : ",";
                    made += key;
                    made += ":";
                    made.append(raw.data(), raw.size());
                    made.append(whole.data() + close, whole.size() - close);
                    return made;
                }
                if (!member) {
                    return RefuseProperty(PropertyErrorCode::not_found, Format("'{}' is not in the value", place));
                }
                at = *member;
            } else if (segment.kind == PathSegmentKind::Index) {
                if (!at.IsArray()) {
                    return RefuseProperty(PropertyErrorCode::invalid_path, Format("'{}': the value above is no list", place));
                }
                if (segment.index >= at.Size()) {
                    return RefuseProperty(PropertyErrorCode::out_of_range, Format("'{}': the list holds {}", place, at.Size()));
                }
                uint32_t position = 0;
                for (const JsonView item : at.Items()) {
                    if (position++ == segment.index) {
                        at = item;
                        break;
                    }
                }
            } else {
                return RefuseProperty(PropertyErrorCode::invalid_path, Format("'{}': a map is not put by key", place));
            }
        }
        const StringView old = at.Raw();
        const size_t from = static_cast<size_t>(old.data() - whole.data());
        String made(whole.data(), from);
        made.append(raw.data(), raw.size());
        made.append(whole.data() + from + old.size(), whole.size() - from - old.size());
        return made;
    }

    std::expected<String, ControlError> ElementOfType(JsonView element, StringView type) {
        if (type.empty()) {
            return String(element.Raw());
        }
        if (!element.IsObject()) {
            return RefuseInvalidParams("'value' is an object when 'type' is given");
        }
        if (const Optional<JsonView> own = element.Find("type")) {
            String text;
            // By the decoded text: a JSON escape spells the same class
            if (!own->ReadText(text) || StringView(text) != type) {
                const StringView said = own->IsString() ? StringView(text) : own->Raw();
                return RefuseInvalidParams(Format("'type' is '{}' and 'value.type' is '{}': give one, or the same", ShownClientText(type), ShownClientText(said)));
            }
            return String(element.Raw());
        }
        const StringView raw = element.Raw();
        String made("{\"type\":");
        JsonWriter quotedWriter(made);
        quotedWriter.Value(type);
        made += element.Size() == 0 ? "" : ",";
        made.append(raw.data() + 1, raw.size() - 1);
        return made;
    }

    void SetUpClientReader(IDeserializer& reader) {
        reader.SetDiagnostics(DiagnosticsMode::Error);
        reader.SetPoolNameMode(PoolNameMode::Intern);
        reader.SetRefusesNul(true);
    }

    ControlError UnreadValueError(StringView place, const IDeserializer& reader) {
        const DeserializeError& first = reader.GetErrors().front();
        return MakeControlError(ControlErrors::kInvalidParams, Format("{}: the value does not read: {}: {}", place, first.path, first.errorMessage));
    }

    std::expected<void, ControlError> ReadClientField(const FieldDesc& field, void* owner, JsonView value, StringView place) {
        const String wrapped = Format(R"({{"{}":{}}})", field.name, value.Raw());
        JsonDeserializer reader;
        SetUpClientReader(reader);
        reader.Load(StringView(wrapped));
        field.load(owner, reader);
        reader.FinishLoad();
        if (reader.HasErrors()) {
            return std::unexpected(UnreadValueError(place, reader));
        }
        return {};
    }

}  // namespace BECore
