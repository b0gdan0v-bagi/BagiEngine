#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>

namespace BECore {

    /// What the hooks of an origin shift are handed (`Scene/Origin/CLAUDE.md`)
    struct OriginShift {
        Vec3 offset;   ///< every scene position loses it
        Vec3d origin;  ///< Scene::GetOrigin() once the shift is made
    };

}  // namespace BECore
