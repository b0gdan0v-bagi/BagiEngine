#include "ReflectedCompare.h"

#include <BECore/Reflection/Diff/CanonicalBytesSerializer.h>
#include <BECore/Reflection/HashSerializer.h>

namespace BECore {

    namespace {

        /// The object in a scope of its type's name, so two types with the same fields differ; a type that writes nothing (a fieldless event) is its name alone
        void SaveNamed(ISerializer& serializer, const TypedRef& object) {
            if (serializer.BeginObject(object.type->Name())) {
                if (object.type->serialize != nullptr) {
                    object.type->serialize(object.ConstAddress(), serializer);
                }
                serializer.EndObject();
            }
        }

    }  // namespace

    bool ReflectedEquals(const TypedRef& left, const TypedRef& right) {
        if (!left || !right) {
            ASSERT(false, "ReflectedEquals: no object, or one of a type that is not registered");
            return false;
        }
        if (left.type->Hash() != right.type->Hash()) {
            return false;
        }
        CanonicalBytesSerializer leftBytes;
        CanonicalBytesSerializer rightBytes;
        SaveNamed(leftBytes, left);
        SaveNamed(rightBytes, right);
        return leftBytes.SameBytes(rightBytes);
    }

    uint64_t ReflectedHash(const TypedRef& object) {
        if (!object) {
            ASSERT(false, "ReflectedHash: no object, or one of a type that is not registered");
            return 0;
        }
        HashSerializer hash;
        SaveNamed(hash, object);
        return hash.Hash();
    }

}  // namespace BECore
