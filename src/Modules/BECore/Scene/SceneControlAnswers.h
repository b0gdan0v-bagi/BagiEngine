#pragma once

#include <BECore/Math/Vec3d.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    // The answers of `scene_tree` (`SceneControl.cpp`). A `TextView` looks at a name that outlives the answer: the pool's, a type's

    /// A node of `scene_tree`
    struct SceneTreeNodeAnswer {
        BE_CLASS(SceneTreeNodeAnswer)

        /// The type names of its components, in their order
        BE_REFLECT_FIELD ArenaVector<TextView> components;
        /// SceneNode::GetRuntimeId(): names the node while `path` may come to name another
        BE_REFLECT_FIELD uint64_t id = 0;
        BE_REFLECT_FIELD int32_t layer = 0;
        BE_REFLECT_FIELD TextView name;
        BE_REFLECT_FIELD ArenaString path;
    };

    /// The size of the default view of a scene, in scene units
    struct SceneViewSizeAnswer {
        BE_CLASS(SceneViewSizeAnswer)

        BE_REFLECT_FIELD float width = 0.0f;
        BE_REFLECT_FIELD float height = 0.0f;
    };

    struct SceneTreeAnswer {
        BE_CLASS(SceneTreeAnswer)

        /// Depth first, a parent before its children
        BE_REFLECT_FIELD ArenaVector<SceneTreeNodeAnswer> nodes;
        /// Scene::GetOrigin(), for a scene whose origin was shifted
        BE_REFLECT_FIELD Optional<Vec3d> origin;
        BE_REFLECT_FIELD TextView scene;
        /// True when nodes are left out: the limit was reached, or a node is past the limits of a path
        BE_REFLECT_FIELD bool truncated = false;
        /// Of `scene_tree`, for a scene that has one
        BE_REFLECT_FIELD Optional<SceneViewSizeAnswer> view;
    };

}  // namespace BECore
