#pragma once

#include <BECore/Math/Vec3d.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>

namespace BECore {

    /// One piece of a streamed world: a node file and where it stands (`Scene/Streaming/CLAUDE.md`)
    struct WorldPiece {
        BE_CLASS(WorldPiece)

        BE_REFLECT_FIELD PoolString node;      // the reference of its node file, as `<node ref>` writes it
        BE_REFLECT_FIELD Vec3d place;          // counted from the zero the scene started with (`Scene/Origin/CLAUDE.md`)
        BE_REFLECT_FIELD float radius = 0.0f;  // how far the piece reaches from its place, in world units
    };

}  // namespace BECore
