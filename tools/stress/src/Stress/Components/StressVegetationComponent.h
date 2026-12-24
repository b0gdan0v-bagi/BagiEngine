#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
}

namespace BECore::Stress {

    /**
     * @brief The load of vegetation: `StressState::GetCount()` plants (`VegetationField`) drawn by ModelScatterComponents, so a run pays what an
     * app pays.
     *
     * The fields are generated child nodes, never saved: grass and flowers in the nodes `Plants`, which fade out inside the field, and trees in
     * the nodes `Trees`, which have no draw limit. A kind of more plants than one field takes (`kMaxScatterInstances`) is split over several
     * nodes, and a smaller count removes what is left over; a count of 0 leaves none. The places are written and the fields rebuilt only when
     * `StressState::Version()` moved or a field of this component was written. Camera, light, wind and ground are the scene file's, changed by
     * the flags ApplyStressViewFlags() reads. Does nothing without a stress context (`FindStressContext`).
     */
    class StressVegetationComponent : public IComponent {
        BE_CLASS(StressVegetationComponent, CATEGORY = render)
    public:
        static constexpr auto defaultGrassModel = "assets/models/vegetation_grass.glb"_intern;
        static constexpr auto defaultFlowerModel = "assets/models/vegetation_flower.glb"_intern;
        static constexpr auto defaultTreeModel = "assets/models/vegetation_tree.glb"_intern;

        StressVegetationComponent() = default;
        ~StressVegetationComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;
        /// The fields are made again at the next update
        void OnPropertyWritten(StringView /*field*/) override {
            _builtVersion = 0;
        }
        bool WantsInspectorWrites() const override {
            return true;
        }

        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Model)) PoolString _grassModel = defaultGrassModel;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Model)) PoolString _flowerModel = defaultFlowerModel;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Model)) PoolString _treeModel = defaultTreeModel;

    private:
        struct Field {
            IntrusivePtr<SceneNode> node;
            IntrusivePtr<ModelScatterComponent> scatter;
        };

        /// What the fields of one kind of plant have in common
        struct Look {
            PoolString node;
            Vector<ScatterModel> models;
            float bend = 0.0f;
            float translucency = 0.0f;
            float drawDistance = 0.0f;
            float groupSize = 0.0f;
        };

        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void Rebuild(uint32_t count);
        /// Gives @p places to the fields of @p look, making the nodes that are missing and removing those left over
        void Fill(Vector<Field>& fields, const Look& look, Span<const ScatterPlace> places);

        Vector<Field> _plantFields;
        Vector<Field> _treeFields;
        uint64_t _builtVersion = 0;  // the StressState version the fields were last brought to; 0 is never a version
    };

}  // namespace BECore::Stress
