#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Model/ModelRenderData.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuBuffer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/InstanceSet.h>
#include <BECore/Renderer/Render3D/Material.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Scene/Spatial/ScatterPlacement.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

namespace BECore {

    class FrameCosts;
    class IGpuDevice;
    class IRenderer;
    class ModelScatterComponent;

    /// What an instance set of a field draws: a level of a model, a level of a model that has a flat picture below it, or that picture
    CORE_ENUM(ScatterSetKind, uint8_t, Level, LevelOverPicture, Picture)

    /**
     * @brief The instance sets of the ModelScatterComponents of one scene: placed and written into buffers once, then handed to every frame.
     *
     * A field is built again for another revision of its component or another world matrix of its node. In a scene that asks for origin shifts, which
     * move every field at once, the placement is kept, so that another matrix alone uploads the copies anew without placing them. A model gives a
     * set for each primitive of each of its levels, all of the same copies in the same order, so that a density thins them alike. The sets draw the
     * meshes of ModelRenderData the owner holds: Fill() asks for each at every call, so that the owner keeps it.
     *
     * A model with a `flatSize` also gives a set of its flat picture (BakeModelImpostor()), made once here and kept while a field draws the
     * model. Its textures are let go only after IRenderer::WaitIdle(), by Fill() and, before Release(), by the owner.
     */
    class ScatterSets {
    public:
        /// The device to draw on; null when nothing can be drawn
        using FindDevice = FunctionRef<IGpuDevice*()>;
        /// The render data the owner holds of a model, which it keeps for another frame; with @p make, made when it has none. Null without
        using TakeModel = FunctionRef<const ModelRenderData*(const IntrusivePtr<ModelResource>& resource, bool make)>;
        /// Why something is not drawn, for the log
        using Report = FunctionRef<void(const String& reason)>;

        void Add(const ModelScatterComponent& component);
        void Remove(const ModelScatterComponent& component);

        /// Appends the sets of the shown fields to @p sets, placing those that are new or stale. A field already placed allocates nothing.
        /// @p costs, when not null, is given the source of each set: a field and a model
        /// @p levelSkip as in ModelRenderData::AppendInstances(), applied to what is placed, so that another value places nothing again
        void Fill(IRenderer& renderer, FindDevice findDevice, TakeModel takeModel, Report report, Vector<InstanceSet>& sets, FrameCosts* costs = nullptr, uint32_t levelSkip = 0);

        /// Whether a shown field has a model to draw
        [[nodiscard]] bool ShowsDrawable() const;

        /// The fields that place the reloaded file take the new model
        void OnModelReloaded(PoolString path);

        /// Lets go of what was made on a renderer; the next Fill() places again. The GPU must be idle
        void Release();

    private:
        /// One primitive of one level of a model, or its flat picture, drawn as one InstanceSet
        struct Primitive {
            IntrusivePtr<IGpuBuffer> buffer;
            Mesh* mesh = nullptr;  // of the render data of a model of the field
            Material material;
            Vector<InstanceGroup> groups;
            PoolString model;     // the file it is of
            uint32_t levels = 1;  // of that model
            LodFade fade;         // of its level; the draw distance and the flat size are the component's, taken at every Fill()
            uint32_t level = 0;   // of its node, with the two below: as in ModelLevelPart
            uint32_t previousLevel = 0;
            bool isLastLevel = false;
            ScatterSetKind kind = ScatterSetKind::Level;
        };

        /// The flat picture of a model on the renderer
        struct FlatPicture {
            IntrusivePtr<ModelResource> resource;  // held, so that no other model gets its address while it is the key
            IntrusivePtr<Mesh> card;               // empty with the texture when there is no picture, which is kept so as not to try again
            IntrusivePtr<ITexture> texture;
        };

        struct Field {
            const ModelScatterComponent* component = nullptr;
            Vector<IntrusivePtr<ModelResource>> resources;  // those whose meshes the primitives may draw
            Vector<Primitive> primitives;
            Mat4 world;             // of the node, as placed
            uint32_t revision = 0;  // of the component, as placed; 0: not placed
            // Where the copies stand about the node, kept in a scene that asks for origin shifts; of the component's revision `placementRevision`
            Optional<ScatterField> placement;
            uint32_t placementRevision = 0;

            void Clear() {
                primitives.clear();
                resources.clear();
                revision = 0;
            }
        };

        void Build(Field& field, const Mat4& world, IRenderer& renderer, IGpuDevice& device, TakeModel takeModel, Report report);
        /// The sets of the primitives of the model @p model of @p placed, and that of @p picture when it has a card
        void BuildModel(Field& field, IGpuDevice& device, const ModelResource& resource, const ModelRenderData& data, const FlatPicture& picture, const ScatterField& placed, uint32_t model,
                        Report report);
        /// The picture of the model, baked at the first call for it; why there is none is one warning
        FlatPicture FindOrMakePicture(IRenderer& renderer, IGpuDevice& device, const IntrusivePtr<ModelResource>& resource);
        /// Waits for the GPU and lets go of the pictures of the models no field draws any more
        void DropUnusedPictures(IRenderer& renderer);

        Vector<Field> _fields;
        Vector<FlatPicture> _pictures;
        Vector<PoolString> _warnedSkinned;  // the models whose skinned primitives were reported as left out
        Vector<PoolString> _warnedHeavy;    // the models reported as heavy and with no level of detail
    };

}  // namespace BECore
