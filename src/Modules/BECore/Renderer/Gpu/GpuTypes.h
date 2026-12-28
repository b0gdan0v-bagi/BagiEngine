#pragma once

#include <BECore/Math/Color.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IGpuDepthTexture;
    class IRenderTarget;

    /// The name of a shader of the build. The backend resolves it to the blobs it compiled in; no GPU handle or shader language appears above the
    /// device.
    using ShaderId = PoolString;

    /// The shaders of the build
    struct ShaderIds {
        // lit3D, shadowDepth3D and lit3DShadowed are the single-draw forms, for a caller's own draw: a Draw block (DrawConstants) in place of
        // InstanceData, and the lit ones are Lambert alone (no environment, fog, local lights or metallic-roughness). Renderer3D::Render() draws
        // only the instanced and skinned forms
        static constexpr auto lit3D = "Lit3D"_intern;                  ///< config/shaders/Lit3D.slang
        static constexpr auto shadowDepth3D = "ShadowDepth3D"_intern;  ///< config/shaders/ShadowDepth3D.slang: the vertex stage alone, for a pass without colour
        static constexpr auto lit3DShadowed = "Lit3DShadowed"_intern;  ///< Lit3D.slang compiled with SHADOWED: the shadow map is texture slot 1
        static constexpr auto draw2D = "Draw2D"_intern;                ///< config/shaders/Draw2D.slang: the 2D path (GpuPainter2D)
        // The sources above compiled with INSTANCED: InstanceData per instance instead of a Draw block
        static constexpr auto lit3DInstanced = "Lit3DInstanced"_intern;
        static constexpr auto lit3DShadowedInstanced = "Lit3DShadowedInstanced"_intern;
        static constexpr auto shadowDepth3DInstanced = "ShadowDepth3DInstanced"_intern;
        // ShadowDepth3D.slang compiled with CUTOUT, INSTANCED and WIND: depth-only, with a fragment stage that discards below the alpha cutoff; bends its casters too
        static constexpr auto shadowDepth3DCutoutInstanced = "ShadowDepth3DCutoutInstanced"_intern;
        // The same compiled with WIND and INSTANCED: the casters the wind bends
        static constexpr auto shadowDepth3DWindInstanced = "ShadowDepth3DWindInstanced"_intern;
        // Lit3D.slang compiled with SURFACE and INSTANCED: a normal map (the first of the surface's maps, the others behind it), an alpha cutoff, both sides lit
        static constexpr auto lit3DSurfaceInstanced = "Lit3DSurfaceInstanced"_intern;
        static constexpr auto lit3DSurfaceShadowedInstanced = "Lit3DSurfaceShadowedInstanced"_intern;
        // The two compiled with FADE, and ShadowDepth3D.slang with FADE, CUTOUT, INSTANCED and WIND: the passes of a fading instance set
        static constexpr auto lit3DSurfaceFadeInstanced = "Lit3DSurfaceFadeInstanced"_intern;
        static constexpr auto lit3DSurfaceShadowedFadeInstanced = "Lit3DSurfaceShadowedFadeInstanced"_intern;
        static constexpr auto shadowDepth3DFadeInstanced = "ShadowDepth3DFadeInstanced"_intern;
        // Lit3D.slang compiled with SKINNED, SURFACE and INSTANCED: the vertices follow the joint matrices of the frame storage block
        static constexpr auto lit3DSkinned = "Lit3DSkinned"_intern;
        static constexpr auto lit3DSkinnedShadowed = "Lit3DSkinnedShadowed"_intern;
        static constexpr auto lit3DSkinnedFade = "Lit3DSkinnedFade"_intern;
        static constexpr auto lit3DSkinnedShadowedFade = "Lit3DSkinnedShadowedFade"_intern;
        static constexpr auto shadowDepth3DSkinned = "ShadowDepth3DSkinned"_intern;  ///< ShadowDepth3D.slang compiled with SKINNED and INSTANCED
        // The sky of the lit pass (Renderer3D): config/shaders/Sky.slang, a full-screen triangle that reads the environment texture by direction
        static constexpr auto sky = "Sky"_intern;
        // The billboards of the lit pass (Renderer3D): config/shaders/Particle3D.slang, camera-facing quads, an instance each
        static constexpr auto particle3D = "Particle3D"_intern;
        // The tonemap pass of the post chain (PostChain): config/shaders/Tonemap.slang compiled with TONEMAP_ACES or TONEMAP_AGX
        static constexpr auto tonemapAces = "TonemapAces"_intern;
        static constexpr auto tonemapAgx = "TonemapAgx"_intern;
        // The bloom passes (BloomChain): config/shaders/Bloom.slang compiled with BLOOM_THRESHOLD, BLOOM_DOWNSAMPLE or BLOOM_UPSAMPLE
        static constexpr auto bloomThreshold = "BloomThreshold"_intern;
        static constexpr auto bloomDownsample = "BloomDownsample"_intern;
        static constexpr auto bloomUpsample = "BloomUpsample"_intern;
        // The source of the screen-space reflections (ScreenReflectionSource): config/shaders/ScreenReflectionSource.slang compiled with
        // SCREEN_REFLECTION_COPY or SCREEN_REFLECTION_DOWNSAMPLE
        static constexpr auto screenReflectionCopy = "ScreenReflectionCopy"_intern;
        static constexpr auto screenReflectionDownsample = "ScreenReflectionDownsample"_intern;
        // The screen-space reflections over the lit picture (ScreenReflectionPass): Lit3D.slang compiled with REFLECT, SURFACE and INSTANCED
        static constexpr auto lit3DReflectInstanced = "Lit3DReflectInstanced"_intern;
        // The LDR steps after the tonemap (LdrChain): config/shaders/Fxaa.slang, and ColorGrade.slang compiled with GRADE_LUT, GRADE_VIGNETTE or both
        static constexpr auto fxaa = "Fxaa"_intern;
        static constexpr auto colorGradeLut = "ColorGradeLut"_intern;
        static constexpr auto colorGradeVignette = "ColorGradeVignette"_intern;
        static constexpr auto colorGradeLutVignette = "ColorGradeLutVignette"_intern;
        // The views of the lit pass's depth (PostChain): config/shaders/SceneDepthView.slang compiled with SCENE_VIEW_DEPTH or SCENE_VIEW_NORMALS
        static constexpr auto sceneDepthView = "SceneDepthView"_intern;
        static constexpr auto sceneNormalView = "SceneNormalView"_intern;
        // The view of the motion vectors (PostChain): SceneDepthView.slang compiled with SCENE_VIEW_MOTION
        static constexpr auto sceneMotionView = "SceneMotionView"_intern;
        // The motion of each pixel by the camera (MotionPass): config/shaders/CameraMotion.slang, a full-screen triangle over the lit depth
        static constexpr auto cameraMotion = "CameraMotion"_intern;
        // The temporal anti-aliasing of the post chain (TemporalChain): config/shaders/TemporalResolve.slang and TemporalSharpen.slang, each a
        // full-screen triangle
        static constexpr auto temporalResolve = "TemporalResolve"_intern;
        static constexpr auto temporalSharpen = "TemporalSharpen"_intern;
        // The motion of what moved by itself (MotionPass): config/shaders/ObjectMotion.slang, and the same compiled with SKINNED
        static constexpr auto objectMotion = "ObjectMotion"_intern;
        static constexpr auto objectMotionSkinned = "ObjectMotionSkinned"_intern;
        // The motion of the instance sets the wind bends (MotionPass): ObjectMotion.slang compiled with WIND
        static constexpr auto objectMotionWind = "ObjectMotionWind"_intern;
        // The reactive share of the see-through instances and the billboards (MotionPass): config/shaders/MotionReactive.slang, its SKINNED and
        // BILLBOARD forms
        static constexpr auto motionReactive = "MotionReactive"_intern;
        static constexpr auto motionReactiveSkinned = "MotionReactiveSkinned"_intern;
        static constexpr auto motionReactiveBillboard = "MotionReactiveBillboard"_intern;
        // The last pass of a scaled 3D picture (UpscalePass): config/shaders/Upscale.slang
        static constexpr auto upscale = "Upscale"_intern;
        // The passes over the pre-pass depth (AmbientOcclusionPass): config/shaders/AmbientOcclusion.slang and AmbientOcclusionBlur.slang
        static constexpr auto ambientOcclusion = "AmbientOcclusion"_intern;
        static constexpr auto ambientOcclusionBlur = "AmbientOcclusionBlur"_intern;
        // The depth of field passes (DepthOfFieldChain): config/shaders/DepthOfField.slang compiled with DOF_PREFILTER, DOF_GATHER, DOF_FILL or DOF_COMPOSITE
        static constexpr auto depthOfFieldPrefilter = "DepthOfFieldPrefilter"_intern;
        static constexpr auto depthOfFieldGather = "DepthOfFieldGather"_intern;
        static constexpr auto depthOfFieldFill = "DepthOfFieldFill"_intern;
        static constexpr auto depthOfFieldComposite = "DepthOfFieldComposite"_intern;
        // The motion blur passes (MotionBlurChain): config/shaders/MotionBlur.slang compiled with MOTION_BLUR_TILE_X, _TILE_Y, _NEIGHBORS or _GATHER
        static constexpr auto motionBlurTileX = "MotionBlurTileX"_intern;
        static constexpr auto motionBlurTileY = "MotionBlurTileY"_intern;
        static constexpr auto motionBlurNeighbors = "MotionBlurNeighbors"_intern;
        static constexpr auto motionBlurGather = "MotionBlurGather"_intern;
        // The decals over the lit depth (DecalPass): config/shaders/Decal3D.slang, the back faces of a box per decal, and the same compiled with
        // SHADOWED
        static constexpr auto decal3D = "Decal3D"_intern;
        static constexpr auto decal3DShadowed = "Decal3DShadowed"_intern;
    };

    /// The type of one vertex attribute
    CORE_ENUM(VertexFormat, uint8_t, Float2, Float3, Float4,
              Unorm8x4,  ///< four bytes read as 0 to 1 (a Color)
              Uint8x4    ///< four bytes read as unsigned integers (joint indices)
    )

    CORE_ENUM(IndexType, uint8_t, Uint16, Uint32)

    CORE_ENUM(CullMode, uint8_t,
              None,   ///< both sides are drawn
              Back,   ///< triangles that are clockwise seen from the camera are dropped (the front face is counter-clockwise)
              Front)  ///< the other way round

    CORE_ENUM(DepthCompare, uint8_t, Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always)

    /// What a pass does with an attachment when it opens
    CORE_ENUM(PassLoadOp, uint8_t,
              Clear,     ///< fills it with the clear value
              Load,      ///< keeps what is there (a 2D pass drawn after the 3D one)
              DontCare)  ///< the old content is not used (undefined until drawn over)

    CORE_ENUM(DepthFormat, uint8_t,
              None,          ///< no depth attachment
              Depth32Float)  ///< 32-bit float depth

    /// The format of a colour attachment. A pipeline is bound only in a pass whose target has the same one.
    CORE_ENUM(ColorFormat, uint8_t,
              Output,       ///< the back buffer and the targets of IRenderer::CreateRenderTarget(): 8 bits per channel, the shader writes linear and the target encodes sRGB
              Rgba16Float)  ///< IRenderer::CreateColorTarget(): half floats, linear and not clamped, filterable; a device may lack it (IGpuDevice::SupportsColorFormat())

    CORE_ENUM(BufferUsage, uint8_t, Vertex, Index)

    /// The two blocks of constants a draw reads. Slot values are the numbers the shaders bind them to.
    CORE_ENUM(ConstantsSlot, uint8_t,
              Frame,  ///< slot 0: what the whole pass shares (view-projection, light)
              Draw)   ///< slot 1: what one draw owns (model matrix, tint)

    /// The size of a constant block in the pipeline description and in SetConstants() is at most the limit of its slot (MaxConstantsBytes()) and a
    /// multiple of kConstantsAlignment. The Draw limit is the Vulkan push-constant minimum, so a backend may push that block; the Frame block
    /// goes through a buffer and has room for more.
    constexpr uint32_t kMaxFrameConstantsBytes = 2048;
    constexpr uint32_t kMaxDrawConstantsBytes = 128;
    constexpr uint32_t kConstantsAlignment = 16;
    constexpr size_t kMaxVertexAttributes = 10;
    constexpr uint32_t kMaxTextureSlots = 8;
    constexpr size_t kConstantsSlotCount = 2;
    constexpr uint32_t kFloatBytes = sizeof(float);
    constexpr uint32_t kUnorm8x4Bytes = 4;
    constexpr uint32_t kUint8x4Bytes = 4;

    /// The largest block @p slot takes, in bytes
    [[nodiscard]] constexpr uint32_t MaxConstantsBytes(ConstantsSlot slot) {
        return slot == ConstantsSlot::Frame ? kMaxFrameConstantsBytes : kMaxDrawConstantsBytes;
    }

    /// The size in bytes of one attribute of @p format
    [[nodiscard]] constexpr uint32_t VertexFormatSize(VertexFormat format) {
        switch (format) {
            case VertexFormat::Float2:
                return 2 * kFloatBytes;
            case VertexFormat::Float3:
                return 3 * kFloatBytes;
            case VertexFormat::Float4:
                return 4 * kFloatBytes;
            case VertexFormat::Unorm8x4:
                return kUnorm8x4Bytes;
            case VertexFormat::Uint8x4:
                return kUint8x4Bytes;
        }
        return 0;
    }

    [[nodiscard]] constexpr uint32_t IndexTypeSize(IndexType type) {
        return type == IndexType::Uint16 ? sizeof(uint16_t) : sizeof(uint32_t);
    }

    struct VertexAttribute {
        uint32_t location = 0;  ///< the `location` of the vertex shader input
        VertexFormat format = VertexFormat::Float3;
        uint32_t offset = 0;  ///< bytes from the start of the vertex
    };

    /// One vertex buffer of elements (vertices or instances) @p stride bytes apart, read as @p attributeCount attributes
    struct VertexLayout {
        uint32_t stride = 0;
        Array<VertexAttribute, kMaxVertexAttributes> attributes{};
        uint32_t attributeCount = 0;

        /// Appends an attribute; false (and nothing added) when kMaxVertexAttributes are in use
        bool AddAttribute(uint32_t location, VertexFormat format, uint32_t offset) {
            if (attributeCount >= kMaxVertexAttributes) {
                return false;
            }
            attributes[attributeCount++] = VertexAttribute{location, format, offset};
            return true;
        }

        /// The attribute at @p location, null when the layout has none
        [[nodiscard]] const VertexAttribute* FindAttribute(uint32_t location) const {
            for (uint32_t i = 0; i < attributeCount; ++i) {
                if (attributes[i].location == location) {
                    return &attributes[i];
                }
            }
            return nullptr;
        }
    };

    /// All the state of a pipeline; the device makes it from this and a shader of the build. The defaults are the 2D ones. A pipeline is bound
    /// only in a pass that agrees with it on both attachments: the color one (its `colorFormat` is the format of the pass target) and the depth one.
    struct PipelineDesc {
        ShaderId shader;
        bool colorAttachment = true;                    ///< false: a depth-only pipeline; it needs a depth format, and `blend` and `colorFormat` are not read
        ColorFormat colorFormat = ColorFormat::Output;  ///< the format of the color attachment of the passes the pipeline is bound in
        VertexLayout vertexLayout;
        /// A second vertex buffer that advances once per instance instead of once per vertex; stride 0 and no attributes: the pipeline is not
        /// instanced. A location belongs to one of the two layouts.
        VertexLayout instanceLayout;
        CullMode cullMode = CullMode::None;
        bool depthTest = false;
        bool depthWrite = false;
        DepthCompare depthCompare = DepthCompare::Less;
        BlendMode blend = BlendMode::Alpha;
        DepthFormat depthFormat = DepthFormat::None;  ///< the depth attachment the pipeline is used with; a pass with another one cannot bind it
        uint32_t frameConstantsSize = 0;              ///< bytes of ConstantsSlot::Frame, 0 for none
        uint32_t drawConstantsSize = 0;               ///< bytes of ConstantsSlot::Draw, 0 for none
        /// Bytes of one element of the storage block the vertex shader reads (IGpuDevice::SetFrameStorage()), 0 for none. A pipeline with one
        /// declares a Frame block
        uint32_t storageStride = 0;
        PoolString debugName;

        [[nodiscard]] bool IsInstanced() const {
            return instanceLayout.stride != 0;
        }

        [[nodiscard]] uint32_t ConstantsSize(ConstantsSlot slot) const {
            return slot == ConstantsSlot::Frame ? frameConstantsSize : drawConstantsSize;
        }
    };

    /// The depth attachment of a pass
    struct PassDepth {
        IGpuDepthTexture* texture = nullptr;  ///< from IGpuDevice::CreateDepthTexture(), alive until the pass ends; the size of the target, if the pass has one
        PassLoadOp loadOp = PassLoadOp::Clear;
        float clearValue = 1.0f;  ///< 0 (near) to 1 (far)
    };

    /// One pass: where it draws, what it does with the color on opening, and the depth attachment (optional with a color one)
    struct PassDesc {
        /// Null is the output being drawn into: the bound render target between IRenderer::SetRenderTarget() and UnsetRenderTarget(), else the
        /// back buffer. Another target is drawn without being bound.
        IRenderTarget* target = nullptr;
        /// False is a depth-only pass: it needs a depth attachment and a null target, has the size of its depth texture and draws nowhere else;
        /// `colorLoadOp` and `clearColor` are not read
        bool colorAttachment = true;
        PassLoadOp colorLoadOp = PassLoadOp::Clear;
        Color clearColor{0, 0, 0, 255};
        Optional<PassDepth> depth;  ///< none: no depth attachment
        PoolString debugName;
    };

    /// Per-instance data that IGpuDevice::AddFrameInstances() copied: valid in the frame it was added in. Empty by default.
    struct GpuFrameInstances {
        uint32_t count = 0;  ///< instances in the block
        uint32_t stride = 0;
        uint32_t index = 0;  ///< the device's: which block of its frame
        uint64_t frame = 0;  ///< the device's: the frame the block was added in

        [[nodiscard]] bool Empty() const {
            return count == 0;
        }
        bool operator==(const GpuFrameInstances&) const = default;
    };

    /// Elements for the vertex stage that IGpuDevice::AddFrameStorage() copied: valid in the frame they were added in. Empty by default.
    struct GpuFrameStorage {
        uint32_t count = 0;  ///< elements in the block
        uint32_t stride = 0;
        uint32_t index = 0;  ///< the device's: which block of its frame
        uint64_t frame = 0;  ///< the device's: the frame the block was added in

        [[nodiscard]] bool Empty() const {
            return count == 0;
        }
        bool operator==(const GpuFrameStorage&) const = default;
    };

    struct BufferDesc {
        BufferUsage usage = BufferUsage::Vertex;
        uint32_t size = 0;  ///< bytes
        PoolString debugName;
    };

}  // namespace BECore
