#include "ContentSnapshot.h"

#include <BECore/Control/ControlProperty.h>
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

}  // namespace BECore
