#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Model/ModelRenderData.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuBuffer.h>
#include <BECore/Renderer/Render3D/InstanceSet.h>
#include <BECore/Renderer/Render3D/Material.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

namespace BECore {

    class IGpuDevice;
    class IRenderer;
    class ModelScatterComponent;
    struct ScatterField;

    /**
     * @brief The instance sets of the ModelScatterComponents of one scene: placed and written into buffers once, then handed to every frame.
     *
     * A field is built again for another revision of its component or another world matrix of its node. A model gives a set for each primitive
     * of each of its levels, all of the same copies in the same order, so that a density thins them alike. The sets draw the meshes of
     * ModelRenderData the owner holds: Fill() asks for each at every call, so that the owner keeps it.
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

        /// Appends the sets of the shown fields to @p sets, placing those that are new or stale. A field already placed allocates nothing
        void Fill(IRenderer& renderer, FindDevice findDevice, TakeModel takeModel, Report report, Vector<InstanceSet>& sets);

        /// Whether a shown field has a model to draw
        [[nodiscard]] bool ShowsDrawable() const;

        /// The fields that place the reloaded file take the new model
        void OnModelReloaded(PoolString path);

        /// Lets go of what was made on a renderer; the next Fill() places again
        void Release();

    private:
        /// One primitive of one level of a model, drawn as one InstanceSet
        struct Primitive {
            IntrusivePtr<IGpuBuffer> buffer;
            Mesh* mesh = nullptr;  // of the render data of a model of the field
            Material material;
            Vector<InstanceGroup> groups;
            LodFade fade;  // of its level; the draw distance is the component's, taken at every Fill()
        };

        struct Field {
            const ModelScatterComponent* component = nullptr;
            Vector<IntrusivePtr<ModelResource>> resources;  // those whose meshes the primitives may draw
            Vector<Primitive> primitives;
            Mat4 world;             // of the node, as placed
            uint32_t revision = 0;  // of the component, as placed; 0: not placed

            void Clear() {
                primitives.clear();
                resources.clear();
                revision = 0;
            }
        };

        void Build(Field& field, const Mat4& world, IRenderer& renderer, IGpuDevice& device, TakeModel takeModel, Report report);
        /// The sets of the primitives of the model @p model of @p placed
        void BuildModel(Field& field, IGpuDevice& device, const ModelResource& resource, const ModelRenderData& data, const ScatterField& placed, uint32_t model, Report report);

        Vector<Field> _fields;
        Vector<PoolString> _warnedSkinned;  // the models whose skinned primitives were reported as left out
    };

}  // namespace BECore
