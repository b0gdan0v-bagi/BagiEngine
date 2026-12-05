#include "PatchPlaces.h"

namespace BECore::PatchPlaces {

    PathSegment NameSegment(StringView name) {
        PathSegment segment;
        segment.text = String(name);
        return segment;
    }

    PathSegment IndexSegment(size_t index) {
        PathSegment segment;
        segment.kind = PathSegmentKind::Index;
        segment.index = static_cast<uint32_t>(index);
        return segment;
    }

    String PathText(const PropertyPath& path) {
        return FormatPropertyPath(Span<const PathSegment>(path.segments.data(), path.segments.size()), path.segments.size());
    }

    FieldRef FindField(const TypeInfo& type, StringView name) {
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        size_t offset = 0;
        for (const TypeInfo* current = &type; current != nullptr; current = registry.Parent(*current)) {
            for (const FieldDesc& field : current->fields) {
                if (field.name == name) {
                    return FieldRef{&field, current, offset + field.offset};
                }
            }
            offset += current->parentOffset;
        }
        return {};
    }

    void* FieldValue(const TypedRef& object, const FieldRef& field) {
        // `address` takes the part of the object that declares the field
        void* owner = static_cast<char*>(object.object) + field.offset - field.field->offset;
        return field.field->address(owner);
    }

    TypedRef Pointee(const ValueAccess& access, void* pointer) {
        void* pointee = access.held(pointer);
        if (pointee == nullptr || access.objectMeta == nullptr) {
            return {};
        }
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        const TypeInfo* declared = registry.Find(access.objectMeta().typeHash);
        const TypeInfo* derived = registry.Find(access.pointeeMeta(pointer).typeHash);
        if (declared == nullptr || derived == nullptr) {
            return {};
        }
        const Optional<size_t> offset = registry.OffsetOfBase(*derived, *declared);
        if (!offset.has_value()) {
            return {};
        }
        return TypedRef{static_cast<char*>(pointee) - *offset, derived, false};
    }

    TypedRef ObjectValue(const ValueAccess& access, void* value) {
        const TypeInfo* type = TypeRegistry::GetInstance().Find(access.objectMeta().typeHash);
        return type != nullptr ? TypedRef{value, type, false} : TypedRef{};
    }

}  // namespace BECore::PatchPlaces
