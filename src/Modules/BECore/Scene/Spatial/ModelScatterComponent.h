#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Spatial/ScatterPlacement.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class SceneSpatialSystem;

    /// A model of more triangles than this and with no level of detail is costly in a field
    inline constexpr size_t kHeavyScatterTriangles = 5000;

    /// The sentence that says @p model is costly in a field and names the cure; none for a light model or one with levels
    [[nodiscard]] Optional<String> DescribeHeavyScatterModel(const ModelResource& model);

    /**
     * @brief Many copies of one or several models placed by data and not by nodes, around the node (`Scene/Spatial/CLAUDE.md`, "Scattered models")
     *
     * The models are loaded at the attach and by Rebuild(); the copies are placed by the next draw that shows the component and stay as placed
     * until Rebuild() or a move of the node. `density`, `thinByQuality`, `shadowDistance`, `drawDistance`, `flatSize` and `receiveDecals`
     * are read at every draw.
     */
    class ModelScatterComponent : public IComponent {
        BE_CLASS(ModelScatterComponent, ICON = grid - 3x3, CATEGORY = render)
    public:
        BE_POOLED_SINGLE_THREAD(ModelScatterComponent)

        ModelScatterComponent() = default;
        ~ModelScatterComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        bool IsSpatial() const override {
            return true;
        }
        void OnAttached() override;
        void OnDetached() override;
        void CollectAssets(Vector<PoolString>& assets) const override;
        /// Rebuild(), when the write changed what the copies are placed from
        void OnPropertyWritten(StringView field) override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        /// Takes the models `_models` names and has the next draw place the copies again: for code that writes the fields they are placed from
        BE_CPP_ONLY("engine: OnPropertyWritten()") void Rebuild();

        /// How often Rebuild() ran: what was placed for another number is stale
        BE_CPP_ONLY("engine: ScatterSets") [[nodiscard]] uint32_t GetRevision() const {
            return _revision;
        }

        /// The model of each entry of `_models`, null where it names none that loaded
        BE_CPP_ONLY("a call carries no Span") [[nodiscard]] Span<const IntrusivePtr<ModelResource>> GetResources() const {
            return {_resources.data(), _resources.size()};
        }

        /// What PlaceScatter() takes of the fields; @p weights is filled with those of the models and is what the answer spans
        BE_CPP_ONLY("a call carries no ScatterParams") [[nodiscard]] ScatterParams MakeParams(Vector<float>& weights) const;

        BE_REFLECT_FIELD Vector<ScatterModel> _models;
        /// The copies written by hand, in the node's space; not empty: they are all there is, and area, spacing and densityMap are not read
        BE_REFLECT_FIELD Vector<ScatterPlace> _places;
        BE_REFLECT_FIELD Vec2 _area{10.0f, 10.0f};  ///< sides along the node's X and Z (`y` here), centred on it
        BE_REFLECT_FIELD float _spacing = 1.0f;     ///< one candidate per cell of this side
        /// A picture whose red channel is the share of the candidates kept over the area; empty keeps all
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Texture)) PoolString _densityMap;
        BE_REFLECT_FIELD uint32_t _seed = 1;
        BE_REFLECT_FIELD float _minScale = 1.0f;
        BE_REFLECT_FIELD float _maxScale = 1.0f;
        BE_REFLECT_FIELD float _maxTurn = 0.0f;     ///< degrees about +Y to either side
        BE_REFLECT_FIELD float _groupSize = 10.0f;  ///< the side of the square cells of the node's XZ that are culled as a whole
        /// The share of the copies drawn, spread evenly: what a lower value draws stays where it is at a higher one
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _density = 1.0f;
        /// False: a quality level does not lower the share of the copies, for a field that something else is placed by, as colliders
        BE_REFLECT_FIELD bool _thinByQuality = true;
        BE_REFLECT_FIELD float _shadowDistance = 30.0f;  ///< from the camera, past which a group casts no shadow; 0: none casts
        BE_REFLECT_FIELD float _drawDistance = 0.0f;     ///< from the camera, at which a copy has faded to nothing; 0: no limit
        /// The Camera3D::ScreenSize() of a copy below which a flat picture of its model stands for it (BakeModelImpostor()); 0: never
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _flatSize = 0.05f;
        /// How far the top of a copy leans in a wind of strength 1, as a share of its height above the model's origin; 0: the copies stand still
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _bend = 0.0f;
        /// The least Material::translucency of the parts that are two-sided or cut out: the leaves
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _translucency = 0.0f;
        /// InstanceSet::receiveDecals of the copies, read at every draw. Off: a road mark does not paint the grass beside it
        BE_REFLECT_FIELD bool _receiveDecals = false;

    private:
        /// The fields the copies are placed from, as Rebuild() last saw them
        struct Inputs {
            Vector<ScatterModel> models;
            Vector<ScatterPlace> places;
            Vec2 area;
            float spacing = 0.0f;
            PoolString densityMap;
            uint32_t seed = 0;
            float minScale = 0.0f;
            float maxScale = 0.0f;
            float maxTurn = 0.0f;
            float groupSize = 0.0f;
            float bend = 0.0f;
            float translucency = 0.0f;
            bool isFlat = false;  // whether there is a flatSize at all; its value places nothing again

            [[nodiscard]] bool operator==(const Inputs&) const = default;
        };

        [[nodiscard]] Inputs MakeInputs() const;

        Vector<IntrusivePtr<ModelResource>> _resources;
        Inputs _inputs;
        SceneSpatialSystem* _system = nullptr;  // set while registered
        uint32_t _revision = 0;
    };

}  // namespace BECore
