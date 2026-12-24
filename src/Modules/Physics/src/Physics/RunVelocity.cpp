#include "RunVelocity.h"

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>

namespace BECore {

    namespace {

        constexpr StringView kXAttribute = "x";
        constexpr StringView kYAttribute = "y";
        constexpr StringView kZAttribute = "z";

    }  // namespace

    void WriteRunVelocity(ISerializer& serializer, StringView name, const Vec3& velocity) {
        if (serializer.BeginObject(name)) {
            serializer.WriteAttribute(kXAttribute, velocity.x);
            serializer.WriteAttribute(kYAttribute, velocity.y);
            serializer.WriteAttribute(kZAttribute, velocity.z);
            serializer.EndObject();
        }
    }

    bool ReadRunVelocity(IDeserializer& deserializer, StringView name, Optional<Vec3>& velocity) {
        velocity.reset();
        if (!deserializer.BeginObject(name)) {
            return true;
        }
        Vec3 read;
        const bool hasX = deserializer.ReadAttribute(kXAttribute, read.x);
        const bool hasY = deserializer.ReadAttribute(kYAttribute, read.y);
        const bool hasZ = deserializer.ReadAttribute(kZAttribute, read.z);
        deserializer.EndObject();
        if (!hasX || !hasY || !hasZ) {
            return false;
        }
        velocity = read;
        return true;
    }

}  // namespace BECore
