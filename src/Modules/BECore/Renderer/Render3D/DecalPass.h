#pragma once

#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>

namespace BECore {

    /**
     * @brief The pass of Renderer3D that lays the decals over the lit depth: it draws into the colour target of the lit pass with no depth
     * attachment and reads that pass's depth as a texture.
     */
    class DecalPass {
    public:
        /**
         * @brief The description of the pipeline of the decals of one blend mode, drawn into a target of @p format (the shader `Decal3D`, with
         * @p shadowed `Decal3DShadowed`)
         *
         * The back faces of the box of MakeDecalBoxLayout() with a DecalInstanceData each, so that a pixel is drawn once from inside the box and
         * from outside; no depth attachment. LitFrameConstants in `Frame`, DecalDrawConstants in `Draw`. At the texture slots: the lit depth,
         * the base colour, the normal map, the metallic-roughness map, with @p shadowed the shadow map, the environment, and the ambient
         * occlusion as the screen texture.
         */
        [[nodiscard]] static PipelineDesc MakePipelineDesc(bool shadowed, BlendMode blend, ColorFormat format);
    };

}  // namespace BECore
