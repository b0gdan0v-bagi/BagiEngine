#include "ChangedFields.h"

#include <BECore/Reflection/Diff/CanonicalBytesSerializer.h>

namespace BECore {

    namespace {

        /// What `FieldDesc::save` and `address` of @p field take: the part of @p object that declares it
        void* FieldOwner(const TypedRef& object, const FieldRef& field) {
            return static_cast<char*>(object.object) + field.offset - field.field->offset;
        }

        /// A field that is written even when it saves as the base's: a load looks for its key, or does not leave the field alone without it
        bool IsAlwaysWritten(const FieldDesc& field) {
            // A load that finds no key empties an Optional, and an accessor of an opaque type may read the scope around its key
            return field.attributes.required || field.type->kind == TypeKind::Optional || field.type->kind == TypeKind::Opaque;
        }

        void SaveDifferences(ISerializer& serializer, const TypedRef& object, const TypedRef& base) {
            const TypeRegistry& registry = TypeRegistry::GetInstance();
            CanonicalBytesSerializer current;
            CanonicalBytesSerializer before;
            for (const FieldRef& ref : registry.AllFields(*object.type)) {
                const FieldDesc& field = *ref.field;
                if (field.save == nullptr) {
                    continue;
                }
                void* owner = FieldOwner(object, ref);
                if (!IsAlwaysWritten(field)) {
                    void* baseOwner = FieldOwner(base, ref);
                    current.Clear();
                    before.Clear();
                    field.save(owner, current);
                    field.save(baseOwner, before);
                    if (current.SameBytes(before)) {
                        continue;
                    }
                    // A struct held by value loads into what the base holds there, so it is compared with that, member by member
                    const TypeInfo* nested = field.access->shape == ValueShape::Object ? registry.Find(field.type->ObjectHash()) : nullptr;
                    if (nested != nullptr) {
                        if (serializer.BeginObject(field.name)) {
                            SaveDifferences(serializer, TypedRef{field.address(owner), nested, true}, TypedRef{field.address(baseOwner), nested, true});
                            serializer.EndObject();
                        }
                        continue;
                    }
                }
                field.save(owner, serializer);
            }
        }

    }  // namespace

    bool SaveChangedFields(ISerializer& serializer, const TypedRef& object, const TypedRef& base) {
        if (!object || !base || object.type->Hash() != base.type->Hash()) {
            return false;
        }
        SaveDifferences(serializer, object, base);
        return true;
    }

}  // namespace BECore
