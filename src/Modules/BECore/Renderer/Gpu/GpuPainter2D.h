#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec4.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/Gpu/SpritePipelines.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/SpriteVertexData.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IRenderer;
    struct RenderBatch;

    /// The vertex inputs of Draw2D.slang, which reads a GeometryVertex as it is
    constexpr uint32_t kDraw2DPositionLocation = 0;
    constexpr uint32_t kDraw2DColorLocation = 1;
    constexpr uint32_t kDraw2DUvLocation = 2;
    /// The inputs a sprite shader reads besides them: SpriteVertexData
    constexpr uint32_t kSprite2DBoundsLocation = 3;
    constexpr uint32_t kSprite2DValuesLocation = 4;

    /// The one constant block of the 2D path, in ConstantsSlot::Frame, as Draw2D.slang and Sprite2D.slangh read it
    struct Draw2DConstants {
        Mat4 projection;  ///< output pixels, Y down, to clip space
        /// x: 1 where the vertex colors are made linear (an sRGB target), else 0; y: game time in seconds, which a sprite shader animates by
        Vec4 options;
    };

    static_assert(sizeof(Draw2DConstants) % kConstantsAlignment == 0);

    /**
     * @brief The 2D path of a GPU backend, written once for any IGpuDevice: records a RenderBatch into the open pass of the device.
     *
     * The triangles arrive transformed, in output pixels, so a pass needs one block of constants (the projection of its target and whether that
     * is sRGB), set again only with a pipeline or a new pass, and a batch is one draw. A texture is set only when it changes, and so are the
     * pipeline and the scissor. Its pipelines have no depth test and no depth format, so a 2D frame needs no depth texture. Vertices and indices
     * are frame geometry of the device.
     *
     * A batch with a sprite material is drawn with the pipeline of its shader (MakeSpritePipelineDesc()), the material's values in the Draw block,
     * set with every such batch since a parameter may change between two, and its textures. Its vertices are SpriteGpuVertex. A material that no
     * longer draws a sprite, or whose pipeline the device refuses, leaves the batch plain.
     *
     * It opens no pass: the caller records into one it has open, and says with NewPass() when that is another one or something else was
     * recorded into it, since the painter remembers what it bound. It keeps what it made for the last device it drew on (a pipeline per blend
     * mode, made when first needed, and a white 1 x 1 texture for the batches without a texture) and makes it again for another device. A pipeline
     * whose shader was replaced in the ShaderLibrary is made anew at the next draw. Call Reset() before the device or the renderer is destroyed.
     * Main thread only; a steady frame allocates nothing.
     */
    class GpuPainter2D {
    public:
        /// The description of the pipeline of @p blend (the shader `Draw2D`, the GeometryVertex layout)
        [[nodiscard]] static PipelineDesc MakePipelineDesc(BlendMode blend);

        /// The description of the pipeline of the sprite shader @p shader (one that includes `Sprite2D.slangh`): SpriteGpuVertex, the Frame block
        /// of the 2D path and a Draw block of @p drawConstantsSize bytes, the material's
        [[nodiscard]] static PipelineDesc MakeSpritePipelineDesc(ShaderId shader, BlendMode blend, uint32_t drawConstantsSize);

        /// The constants of a target of @p width x @p height pixels; @p srgbTarget: it encodes on write, so the colors, which are sRGB values,
        /// are made linear first. Another target gets them as they are. @p gameTime is in seconds
        [[nodiscard]] static Draw2DConstants MakeConstants(uint32_t width, uint32_t height, bool srgbTarget, float gameTime = 0.0f);

        /// The draws that follow go into a pass nothing of the painter's is bound in, into a target as MakeConstants() takes it
        void NewPass(uint32_t width, uint32_t height, bool srgbTarget);

        /// Records @p batch into the open pass of @p device under @p clip, in output pixels (none: the whole target); nothing for an empty
        /// batch or a clip that leaves no pixel of the target. @p renderer makes the white texture; @p batch.texture is one of its own. A pipeline
        /// or a white texture that cannot be made is logged once, and its draws are dropped until Reset(), a pipeline's also until a shader is
        /// replaced; a sprite material's draws are then plain instead
        void Draw(IRenderer& renderer, IGpuDevice& device, const RenderBatch& batch, const Optional<Rect>& clip);

        /// Lets go of the device and what was made on it
        void Reset();

    private:
        static constexpr size_t kBlendModeCount = EnumUtils<BlendMode>::Count();

        /// What the painter bound in the pass of NewPass()
        struct Bound {
            const IGpuPipeline* pipeline = nullptr;
            /// By slot; compared only: the device holds what is bound, so no other texture gets the address meanwhile
            Array<const ITexture*, kMaxShaderTextureSlots> textures{};
            Optional<GpuPixelRect> scissor;
        };

        void FollowShaderReplacements(IGpuDevice& device);
        /// False, with nothing recorded, when the material of @p batch cannot draw it; @p image is the texture of slot 0
        [[nodiscard]] bool DrawWithMaterial(IRenderer& renderer, IGpuDevice& device, const RenderBatch& batch, ITexture& image, const GpuPixelRect& scissor);
        /// With the constants of the pass, which the pipeline before may have laid out differently
        void BindPipeline(IGpuDevice& device, IGpuPipeline& pipeline);
        void BindTexture(IGpuDevice& device, uint32_t slot, ITexture& texture);
        /// The draw of the indices of @p batch over @p vertices, under @p scissor
        void Submit(IGpuDevice& device, Span<const std::byte> vertices, const RenderBatch& batch, const GpuPixelRect& scissor);
        [[nodiscard]] IGpuPipeline* FindPipeline(IGpuDevice& device, BlendMode blend);
        [[nodiscard]] ITexture* FindWhiteTexture(IRenderer& renderer);

        IntrusivePtr<IGpuDevice> _device;
        Array<IntrusivePtr<IGpuPipeline>, kBlendModeCount> _pipelines;
        Array<bool, kBlendModeCount> _pipelineFailed{};
        SpritePipelines _sprites;
        Vector<SpriteGpuVertex> _spriteVertices;  ///< the vertices of the material batch being recorded, kept so a steady frame makes none
        IntrusivePtr<ITexture> _white;
        bool _whiteFailed = false;
        uint64_t _shaderRevision = 0;  ///< of the ShaderLibrary, as the pipelines were last held against it
        Draw2DConstants _constants;
        uint32_t _width = 0;
        uint32_t _height = 0;
        Bound _bound;
    };

}  // namespace BECore
