#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Model/ModelData.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/Render3D/Material.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>
#include <expected>
#include <utility>

namespace BECore {

    /// The widest and the highest image of a model that is decoded
    inline constexpr uint32_t kMaxModelImageSide = 8192;
    /// The texels of the images of one model together
    inline constexpr uint64_t kMaxModelTexels = uint64_t{1} << 26;

    /**
     * @brief Makes @p instances, what a model appended, show @p material in place of its own surfaces; one that did not load changes nothing
     *
     * The tint, the alpha cutoff, the sides and the factors are the material's. A primitive keeps its own base colour and its own normal,
     * metallic-roughness, occlusion (with its strength) and emissive maps where the material names none; the maps go when the material's
     * base colour takes another part of a texture. Prepares the material, so main thread; allocates nothing once it is prepared.
     */
    void OverrideModelMaterials(MaterialResource& material, Span<MeshInstance> instances);

    /// The images of a model decoded, ready for ModelRenderData::Create() to upload
    struct ModelPixels {
        Vector<PixelBuffer> images;  ///< parallel to ModelData::images; one of no size is not shown
        Vector<String> warnings;     ///< why, for Create() to log
    };

    /**
     * @brief Decodes @p images, ModelData::images, within the limits above
     *
     * Reads nothing but its arguments and logs nothing, so any thread may call it with a @p decode of that thread
     * (IRenderer::GetPoolImageDecoder()). Its pixels are all held at once, up to kMaxModelTexels of them.
     */
    [[nodiscard]] ModelPixels DecodeModelImages(Span<const ModelImage> images, ImageDecodeFunction decode);

    /// A ModelPrimitive on the GPU: the forms of it that some node draws, and what it looks like
    struct ModelRenderPrimitive {
        IntrusivePtr<Mesh> rigid;    ///< moved as a whole by its node; null when no node draws it so
        IntrusivePtr<Mesh> skinned;  ///< moved by the joints of its node's skin; null when no node does
        Material material;
    };

    /// What draws one primitive of one level of a node (ModelRenderData::AppendLevels())
    struct ModelLevelPart {
        MeshInstance instance;
        uint32_t level = 0;           ///< 0 is the node's own mesh
        float nearScreenSize = 0.0f;  ///< drawn below it, a Camera3D::ScreenSize() of the model; 0: no bound
        float farScreenSize = 0.0f;   ///< and at or above it; 0: none
        uint32_t previousLevel = 0;   ///< the finer level given before it of its node; 0 at level 0
        bool isLastLevel = false;     ///< no coarser level of its node is given
    };

    /**
     * @brief The meshes and textures of a ModelData on one renderer, to be shared by everything that shows the model.
     *
     * Main thread. Release it before the renderer dies, and with textures only after IRenderer::WaitIdle().
     */
    class ModelRenderData : public RefCounted {
    public:
        using Primitives = Vector<ModelRenderPrimitive>;
        using Materials = Vector<IntrusivePtr<MaterialResource>>;

        /// @param materials what `Material::asset` of the primitives points into
        /// @param skinBounds what the skinned instances take as MeshInstance::bounds (ComputeAnimatedSkinBounds()); none: each its mesh's own
        explicit ModelRenderData(Vector<Primitives> meshes, Materials materials = {}, Optional<Aabb> skinBounds = {})
            : _meshes(std::move(meshes)), _materials(std::move(materials)), _skinBounds(skinBounds) {}

        /**
         * @brief Decodes the images of @p model and uploads them and its meshes.
         *
         * An image that cannot be decoded or does not fit the limits above is a warning in the log, and its materials go without it.
         * @return why there is nothing: a renderer without a GPU device, or a mesh that could not be uploaded
         */
        [[nodiscard]] static std::expected<IntrusivePtr<ModelRenderData>, String> Create(IRenderer& renderer, const ModelData& model);

        /// Create() that decodes nothing: it uploads @p pixels, DecodeModelImages() of the images of @p model, and logs their warnings
        [[nodiscard]] static std::expected<IntrusivePtr<ModelRenderData>, String> Create(IRenderer& renderer, const ModelData& model, ModelPixels pixels);

        /// Parallel to ModelData::meshes, and each to the primitives of its mesh
        [[nodiscard]] const Vector<Primitives>& Meshes() const {
            return _meshes;
        }

        /**
         * @brief Appends what draws the model in a pose, the primitives of one node next to each other.
         *
         * @param model the one this was made from
         * @param world ComputeWorldMatrices() of the pose: one per node
         * @param palettes ComputeSkinPalette() of the pose: one per skin. The instances point into them (MeshInstance::joints)
         * @param modelMatrix model to world, for the whole model
         * @param view who looks, to choose among the levels of detail (ModelData::lods) by the size on screen, two of them with
         * complementary MeshInstance::fade near a threshold; null draws level 0
         * @param exactSkinBounds a skinned instance is culled by its mesh's box in the pose, one per joint at every use, and not by the box of
         * every pose of the model made with this (MeshInstance::bounds): for a model whose layers or fades reach past that box
         * @param motionOwner above 0 (MakeMotionId()): every instance gets a `motionId` of its own, which the primitive of a node keeps over
         * the poses, the views and its levels of detail; of two levels that fade, the finer one has it and the coarser one another. 0: none
         * @param levelSkip that many of the finest levels of each node are not drawn, down to its last one; the first level kept is drawn
         * at every size that asks for a skipped one, with no fade from it
         */
        void AppendInstances(const ModelData& model, Span<const Mat4> world, Span<const Vector<Mat4>> palettes, const Mat4& modelMatrix, Vector<MeshInstance>& instances,
                             const Camera3D* view = nullptr, bool exactSkinBounds = false, uint32_t motionOwner = 0, uint32_t levelSkip = 0) const;
        /**
         * @brief Appends what draws every level of every node in a pose, for whoever chooses among the levels later, as a LodFade does
         *
         * The parameters are those of AppendInstances(). A node without levels has one, with no bound; a level that no size on screen asks
         * for is left out. A skinned instance has no `bounds`.
         *
         * @param isLastOpen something else stands for the model below its levels (a flat picture): the last level of a node is given with no
         * far bound, its own value not read
         */
        void AppendLevels(const ModelData& model, Span<const Mat4> world, Span<const Vector<Mat4>> palettes, const Mat4& modelMatrix, Vector<ModelLevelPart>& parts, bool isLastOpen = false) const;
        /// The box of every pose of the model that its skinned instances take; none without a skinned primitive
        [[nodiscard]] const Optional<Aabb>& GetSkinBounds() const {
            return _skinBounds;
        }

    private:
        /// What both forms of Create() do, taking the pixels of each image from @p pixelsOf as it gets to it
        static std::expected<IntrusivePtr<ModelRenderData>, String> Upload(IRenderer& renderer, IGpuDevice& device, const ModelData& model, FunctionRef<PixelBuffer(size_t image)> pixelsOf);
        /// AppendNode() of level @p level of @p node, 0 being its own mesh; nothing past the last level or for one without a mesh
        void AppendLevel(const ModelData& model, const ModelNode& node, size_t level, const Mat4& nodeWorld, Span<const Vector<Mat4>> palettes, const Mat4& modelMatrix,
                         const Optional<Aabb>& skinBounds, Vector<MeshInstance>& instances) const;
        /// What draws the mesh and skin of @p shape at the place @p nodeWorld of the model
        void AppendNode(const ModelNode& shape, const Mat4& nodeWorld, Span<const Vector<Mat4>> palettes, const Mat4& modelMatrix, const Optional<Aabb>& skinBounds,
                        Vector<MeshInstance>& instances) const;

        Vector<Primitives> _meshes;
        Materials _materials;
        Optional<Aabb> _skinBounds;
    };

}  // namespace BECore
