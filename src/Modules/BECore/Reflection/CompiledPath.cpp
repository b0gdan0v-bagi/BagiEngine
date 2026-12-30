#include "CompiledPath.h"

#include <BECore/Reflection/LeafConvert.h>

namespace BECore {

    namespace {

        std::unexpected<PropertyError> Refuse(PropertyErrorCode code, StringView path, const String& reason) {
            return std::unexpected(PropertyError{code, Format("path '{}': {}", path, reason)});
        }

        /// A value the fixed part cannot enter: what follows it needs the live object
        bool NeedsTheLiveObject(TypeKind kind) {
            switch (kind) {
                case TypeKind::List:
                case TypeKind::Map:
                case TypeKind::Optional:
                case TypeKind::Variant:
                case TypeKind::Pair:
                case TypeKind::Pointer:
                    return true;
                default:
                    return false;
            }
        }

        template <typename T>
        T Load(const char* address) {
            T value;
            std::memcpy(&value, address, sizeof(T));
            return value;
        }

        /// A bool or a number at @p address, read by its kind; empty for every other kind
        Optional<PropertyValue> ReadByKind(TypeKind kind, const char* address) {
            switch (kind) {
                case TypeKind::Bool:
                    return PropertyValue(std::in_place_type<bool>, Load<bool>(address));
                case TypeKind::Int8:
                    return PropertyValue(std::in_place_type<int64_t>, Load<int8_t>(address));
                case TypeKind::Int16:
                    return PropertyValue(std::in_place_type<int64_t>, Load<int16_t>(address));
                case TypeKind::Int32:
                    return PropertyValue(std::in_place_type<int64_t>, Load<int32_t>(address));
                case TypeKind::Int64:
                    return PropertyValue(std::in_place_type<int64_t>, Load<int64_t>(address));
                case TypeKind::UInt8:
                    return PropertyValue(std::in_place_type<uint64_t>, Load<uint8_t>(address));
                case TypeKind::UInt16:
                    return PropertyValue(std::in_place_type<uint64_t>, Load<uint16_t>(address));
                case TypeKind::UInt32:
                    return PropertyValue(std::in_place_type<uint64_t>, Load<uint32_t>(address));
                case TypeKind::UInt64:
                    return PropertyValue(std::in_place_type<uint64_t>, Load<uint64_t>(address));
                case TypeKind::Float:
                    return PropertyValue(std::in_place_type<double>, static_cast<double>(Load<float>(address)));
                case TypeKind::Double:
                    return PropertyValue(std::in_place_type<double>, Load<double>(address));
                default:
                    return std::nullopt;
            }
        }

        /// The `range` applies to a number only; nothing is written on a refusal
        template <typename T>
        std::expected<void, LeafRefusal> Store(char* address, const PropertyValue& value, const FieldAttributes& attributes) {
            const auto converted = ConvertLeaf<T>(value);
            if (!converted) {
                return std::unexpected(converted.error());
            }
            if constexpr (!std::is_same_v<T, bool>) {
                if (const auto inside = CheckLeafRange(attributes, static_cast<double>(*converted)); !inside) {
                    return inside;
                }
            }
            std::memcpy(address, &*converted, sizeof(T));
            return {};
        }

        /// A bool or a number written at @p address by its kind; empty for every other kind
        Optional<std::expected<void, LeafRefusal>> WriteByKind(TypeKind kind, char* address, const PropertyValue& value, const FieldAttributes& attributes) {
            switch (kind) {
                case TypeKind::Bool:
                    return Store<bool>(address, value, attributes);
                case TypeKind::Int8:
                    return Store<int8_t>(address, value, attributes);
                case TypeKind::Int16:
                    return Store<int16_t>(address, value, attributes);
                case TypeKind::Int32:
                    return Store<int32_t>(address, value, attributes);
                case TypeKind::Int64:
                    return Store<int64_t>(address, value, attributes);
                case TypeKind::UInt8:
                    return Store<uint8_t>(address, value, attributes);
                case TypeKind::UInt16:
                    return Store<uint16_t>(address, value, attributes);
                case TypeKind::UInt32:
                    return Store<uint32_t>(address, value, attributes);
                case TypeKind::UInt64:
                    return Store<uint64_t>(address, value, attributes);
                case TypeKind::Float:
                    return Store<float>(address, value, attributes);
                case TypeKind::Double:
                    return Store<double>(address, value, attributes);
                default:
                    return std::nullopt;
            }
        }

        /// The subobject of the compiled type in @p object, or the reason there is none
        std::expected<TypedRef, PropertyError> CompiledBase(const CompiledPath& path, TypedRef object, const TypeRegistry& registry) {
            // The text is made for a refusal only: a long one allocates
            const auto text = [&path] { return FormatPropertyPath(path.tail.segments, path.tail.segments.size()); };
            if (!object || path.root == nullptr) {
                return Refuse(PropertyErrorCode::not_found, text(), "there is no object");
            }
            const TypedRef base = CompiledBaseOf(path, object, registry);
            if (!base) {
                return Refuse(PropertyErrorCode::type_mismatch, text(), Format("the object is a '{}', the path was compiled for '{}'", object.type->Name(), path.root->Name()));
            }
            return base;
        }

        /// The embedded object where the fixed part of @p path ended, in @p base
        TypedRef EmbeddedOwner(const CompiledPath& path, TypedRef base) {
            return TypedRef{static_cast<char*>(base.object) + path.ownerOffset, path.owner, base.isConst};
        }

        std::unexpected<PropertyError> RefuseCompiled(const CompiledPath& path, PropertyErrorCode code, const String& reason) {
            return Refuse(code, FormatPropertyPath(path.tail.segments, path.tail.segments.size()), reason);
        }

        /// What refuses any write through @p path: nothing below the embedded object sees the attributes of the fields above it
        std::expected<void, PropertyError> CheckCompiledWrite(const CompiledPath& path, TypedRef base) {
            if (base.isConst) {
                return RefuseCompiled(path, PropertyErrorCode::read_only, "the object is const");
            }
            if (path.hidden) {
                return RefuseCompiled(path, PropertyErrorCode::hidden, "a hidden field cannot be written");
            }
            if (path.readOnly) {
                return RefuseCompiled(path, PropertyErrorCode::read_only, "the field is read-only");
            }
            return {};
        }

    }  // namespace

    std::expected<CompiledPath, PropertyError> CompilePath(const TypeInfo& root, StringView path, const TypeRegistry& registry) {
        const auto parsed = ParsePropertyPath(path);
        if (!parsed.has_value()) {
            return Refuse(parsed.error().code, path, parsed.error().message);
        }
        const Vector<PathSegment>& segments = parsed->segments;

        CompiledPath compiled;
        compiled.root = &root;
        compiled.owner = &root;

        const TypeInfo* owner = &root;
        size_t ownerFirst = 0;
        for (size_t i = 0; i < segments.size(); ++i) {
            const PathSegment& segment = segments[i];
            if (segment.kind != PathSegmentKind::Field) {
                return Refuse(PropertyErrorCode::not_found, path, Format("'{}' is a struct or a value, it has no elements", FormatPropertyPath(segments, i)));
            }
            // The first match is the one the visitor finds: the root's own fields come first
            const FieldRef* found = nullptr;
            const Vector<FieldRef> fields = registry.AllFields(*owner);
            for (const FieldRef& candidate : fields) {
                if (candidate.field->name == StringView(segment.text.data(), segment.text.size())) {
                    found = &candidate;
                    break;
                }
            }
            if (found == nullptr) {
                return Refuse(PropertyErrorCode::not_found, path, Format("unknown field: type '{}' has no field '{}'", owner->Name(), segment.text));
            }

            const FieldAttributes& attributes = found->field->attributes;
            compiled.offset = compiled.ownerOffset + found->offset;
            compiled.type = found->field->type;
            compiled.fixedSegments = i + 1;
            compiled.readOnly = compiled.readOnly || attributes.readOnly;
            compiled.hidden = compiled.hidden || attributes.hidden;
            compiled.leaf = attributes;
            if (i + 1 == segments.size()) {
                break;
            }

            const TypeKind kind = found->field->type->kind;
            if (kind == TypeKind::Object) {
                const TypeInfo* embedded = registry.Find(found->field->type->ObjectHash());
                if (embedded == nullptr) {
                    return Refuse(PropertyErrorCode::not_found, path, Format("the type of '{}' is not registered", FormatPropertyPath(segments, i + 1)));
                }
                owner = embedded;
                compiled.owner = embedded;
                compiled.ownerOffset = compiled.offset;
                ownerFirst = i + 1;
            } else if (NeedsTheLiveObject(kind)) {
                const String whole = FormatPropertyPath(segments, segments.size());
                compiled.rest = whole.substr(FormatPropertyPath(segments, i + 1).size());
                break;
            } else {
                return Refuse(PropertyErrorCode::not_found, path, Format("'{}' is a value and has no members", FormatPropertyPath(segments, i + 1)));
            }
        }

        for (size_t i = ownerFirst; i < segments.size(); ++i) {
            compiled.tail.segments.push_back(segments[i]);
        }
        return compiled;
    }

    std::expected<ResolvedObject, PropertyError> ResolveObject(TypedRef root, StringView path, const TypeRegistry& registry) {
        if (!root) {
            return Refuse(PropertyErrorCode::not_found, path, "there is no object");
        }
        if (path.empty()) {
            return ResolvedObject{root, false, false};
        }
        const auto compiled = CompilePath(*root.type, path, registry);
        if (!compiled.has_value()) {
            return std::unexpected(compiled.error());
        }
        const TypeKind kind = compiled->type->kind;
        if (!compiled->IsFixed() || NeedsTheLiveObject(kind)) {
            return Refuse(PropertyErrorCode::not_found, path, "the path does not follow a pointer, a list, a map, an optional, a variant or a pair");
        }
        if (kind != TypeKind::Object) {
            return Refuse(PropertyErrorCode::type_mismatch, path, "it is not an object");
        }
        const TypeInfo* type = registry.Find(compiled->type->ObjectHash());
        if (type == nullptr) {
            return Refuse(PropertyErrorCode::not_found, path, Format("the type '{}' of the object is not registered", compiled->type->ObjectName()));
        }
        return ResolvedObject{TypedRef{static_cast<char*>(root.object) + compiled->offset, type, root.isConst}, compiled->readOnly, compiled->hidden};
    }

    TypedRef CompiledBaseOf(const CompiledPath& path, TypedRef object, const TypeRegistry& registry) {
        if (!object || path.root == nullptr) {
            return {};
        }
        return object.type->Hash() == path.root->Hash() ? object : object.Base(*path.root, registry);
    }

    std::expected<PropertyValue, PropertyError> ReadCompiled(const CompiledPath& path, TypedRef object, const TypeRegistry& registry) {
        const auto base = CompiledBase(path, object, registry);
        if (!base) {
            return std::unexpected(base.error());
        }

        if (path.IsFixed()) {
            if (const Optional<PropertyValue> value = ReadByKind(path.type->kind, static_cast<const char*>(base->ConstAddress()) + path.offset)) {
                return *value;
            }
        }
        return GetProperty(EmbeddedOwner(path, *base), path.tail);
    }

    std::expected<void, PropertyError> WriteCompiled(const CompiledPath& path, TypedRef object, const PropertyValue& value, const SetOptions& options, const TypeRegistry& registry) {
        const auto base = CompiledBase(path, object, registry);
        if (!base) {
            return std::unexpected(base.error());
        }
        if (auto allowed = CheckCompiledWrite(path, *base); !allowed) {
            return allowed;
        }

        if (path.IsFixed()) {
            if (const auto written = WriteByKind(path.type->kind, static_cast<char*>(base->object) + path.offset, value, path.leaf)) {
                if (!written->has_value()) {
                    return RefuseCompiled(path, written->error().code, written->error().reason);
                }
                return {};
            }
        }
        return SetProperty(EmbeddedOwner(path, *base), path.tail, value, options);
    }

    std::expected<void, PropertyError> AccessCompiled(const CompiledPath& path, TypedRef object, FieldTypeId type, bool write, FunctionRef<void(void*)> access, const TypeRegistry& registry) {
        const auto base = CompiledBase(path, object, registry);
        if (!base) {
            return std::unexpected(base.error());
        }
        if (write) {
            if (auto allowed = CheckCompiledWrite(path, *base); !allowed) {
                return allowed;
            }
        }
        return AccessValue(EmbeddedOwner(path, *base), path.tail, type, write, access);
    }

}  // namespace BECore
