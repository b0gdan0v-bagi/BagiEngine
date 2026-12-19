#pragma once

#include <BECore/Math/Vec3.h>

namespace BECore {

    /**
     * @brief A 3D field of a physics component: a Vec3 whose zero z stays out of what is written, so flat content names two numbers
     *
     * An element that is read without a z gives 0 and not the value the field held, so what was written reads back whatever the default of the field is.
     */
    struct PhysicsVec3 : Vec3 {
        using MathBase = Vec3;  ///< code working by name takes and gives it whole, as a Vec3 (`Reflection/MathTypes.h`)

        constexpr PhysicsVec3() = default;
        constexpr PhysicsVec3(float x_, float y_, float z_) : Vec3(x_, y_, z_) {}
        constexpr PhysicsVec3(const Vec3& value) : Vec3(value) {}

        template <typename Serializer>
        void Serialize(Serializer& s) const {
            s.WriteAttribute("x", x);
            s.WriteAttribute("y", y);
            if (z != 0.0f) {
                s.WriteAttribute("z", z);
            }
        }

        template <typename Deserializer>
        void Deserialize(Deserializer& d) {
            z = 0.0f;
            Vec3::Deserialize(d);
        }
    };

}  // namespace BECore
