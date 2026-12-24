#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>

/**
 * @file RunVelocity.h
 * @brief A velocity in the run state of a physics component (IComponent::SaveRunState())
 */

namespace BECore {

    class IDeserializer;
    class ISerializer;

    /// Writes @p velocity as the object @p name
    void WriteRunVelocity(ISerializer& serializer, StringView name, const Vec3& velocity);

    /// Reads what WriteRunVelocity() wrote into @p velocity, which stays empty where there is no such object; false for one that is not whole
    [[nodiscard]] bool ReadRunVelocity(IDeserializer& deserializer, StringView name, Optional<Vec3>& velocity);

}  // namespace BECore
