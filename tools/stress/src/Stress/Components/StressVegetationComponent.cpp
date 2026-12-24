#include "StressVegetationComponent.h"

#include <BECore/Scene/Scene.h>
#include <Events/SceneEvents.h>
#include <Generated/StressVegetationComponent.gen.hpp>
#include <Stress/StressContext.h>
#include <Stress/StressViewFlags.h>
#include <Stress/VegetationField.h>

namespace BECore::Stress {

    namespace {

        struct VegetationNames {
            static constexpr auto plants = "Plants"_intern;
            static constexpr auto trees = "Trees"_intern;
        };

        // The height of a plant leans by this share of itself in a wind of strength 1: a trunk hardly gives
        constexpr float kPlantBend = 0.12f;
        constexpr float kTreeBend = 0.02f;
        constexpr float kPlantTranslucency = 0.5f;
        constexpr float kTreeTranslucency = 0.35f;
        // Short of the far edge as seen from over the near one, so that the fade is in the picture
        constexpr float kPlantDrawDistance = 36.0f;
        constexpr float kNoDrawLimit = 0.0f;
        constexpr float kPlantGroupSize = 6.0f;
        constexpr float kTreeGroupSize = 12.0f;

        ScatterModel ModelOf(PoolString path) {
            ScatterModel model;
            model.model = path;
            return model;
        }

    }  // namespace

    void StressVegetationComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressVegetationComponent::OnUpdate>(this);
    }

    void StressVegetationComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        const StressContext* const context = FindStressContext(GetScene());
        if (context == nullptr || context->GetState().Version() == _builtVersion) {
            return;
        }
        if (_builtVersion == 0) {
            ApplyStressViewFlags(GetScene(), context->GetSettings(), StressViewNames::gradeLut);
        }
        _builtVersion = context->GetState().Version();
        Rebuild(context->GetState().GetCount());
    }

    void StressVegetationComponent::Rebuild(uint32_t count) {
        Vector<ScatterPlace> plants;
        Vector<ScatterPlace> trees;
        plants.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            const VegetationPlacement plant = PlaceVegetation(i);
            const bool isTree = plant.kind == VegetationKind::Tree;
            ScatterPlace place;
            place.position = plant.position;
            place.turn = plant.turn;
            place.scale = plant.scale;
            // The index in the models of its field's Look
            place.model = plant.kind == VegetationKind::Flower ? 1 : 0;
            (isTree ? trees : plants).push_back(place);
        }

        const Look plantLook{.node = VegetationNames::plants,
                             .models = {ModelOf(_grassModel), ModelOf(_flowerModel)},
                             .bend = kPlantBend,
                             .translucency = kPlantTranslucency,
                             .drawDistance = kPlantDrawDistance,
                             .groupSize = kPlantGroupSize};
        const Look treeLook{
            .node = VegetationNames::trees, .models = {ModelOf(_treeModel)}, .bend = kTreeBend, .translucency = kTreeTranslucency, .drawDistance = kNoDrawLimit, .groupSize = kTreeGroupSize};
        Fill(_plantFields, plantLook, {plants.data(), plants.size()});
        Fill(_treeFields, treeLook, {trees.data(), trees.size()});
    }

    void StressVegetationComponent::Fill(Vector<Field>& fields, const Look& look, Span<const ScatterPlace> places) {
        // A field with no places would fill its area, so one that would be empty is not kept
        const size_t needed = (places.size() + kMaxScatterInstances - 1) / kMaxScatterInstances;
        while (fields.size() > needed) {
            GetNode().RemoveChild(fields.back().node.Get());
            fields.pop_back();
        }
        for (size_t i = 0; i < needed; ++i) {
            const bool isNew = i == fields.size();
            if (isNew) {
                fields.push_back({GetNode().AddChild(look.node), New<ModelScatterComponent>()});
            }
            ModelScatterComponent& scatter = *fields[i].scatter;
            const size_t first = i * kMaxScatterInstances;
            const Span<const ScatterPlace> part = places.subspan(first, std::min(kMaxScatterInstances, places.size() - first));
            scatter._places.assign(part.begin(), part.end());
            scatter._models = look.models;
            scatter._bend = look.bend;
            scatter._translucency = look.translucency;
            scatter._drawDistance = look.drawDistance;
            scatter._groupSize = look.groupSize;
            if (isNew) {
                // The attach loads the models, so the fields are filled before it
                fields[i].node->AddComponent(fields[i].scatter);
            } else {
                scatter.Rebuild();
            }
        }
    }

}  // namespace BECore::Stress
