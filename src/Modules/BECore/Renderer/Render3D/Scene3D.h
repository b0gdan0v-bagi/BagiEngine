#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/Render3D/Lighting.h>
#include <BECore/Renderer/Render3D/Material.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// One mesh drawn with a material at a place
    struct MeshInstance {
        Mesh* mesh = nullptr;  ///< not owned; alive during Renderer3D::Render()
        Material material;
        Mat4 model;  ///< model to world
    };

    /**
     * @brief Everything one 3D pass draws: a camera, the lights and the instances.
     *
     * The list order is not the draw order: instances with an opaque tint or an alpha cutoff are drawn first, gathered by mesh and what their
     * material binds (InstanceBatches), then those with a tint alpha below 255 and no cutoff in list order. So an instance whose texels are
     * translucent and that must keep its place in the list needs a tint alpha below 255.
     */
    struct Scene3D {
        Camera3D camera;
        DirectionalLight light;
        Ambient ambient;
        Vector<MeshInstance> instances;
    };

}  // namespace BECore
