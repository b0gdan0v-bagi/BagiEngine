#include "ModelScatterComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/NumberUtils.h>
#include <BECore/Model/ModelCheckCommand.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Generated/ModelScatterComponent.gen.hpp>

namespace BECore {

    Optional<String> DescribeHeavyScatterModel(const ModelResource& model) {
        const Vector<ModelLevel> levels = CountModelLevels(model.GetData());
        if (levels.size() > 1 || levels[0].triangles <= kHeavyScatterTriangles) {
            return std::nullopt;
        }
        return Format("the model '{}' has {} triangles and no level of detail, so each copy of it that is drawn as a mesh draws them all: model_make_lods makes the levels",
                      model.GetPath().ToStringView(), levels[0].triangles);
    }

    void ModelScatterComponent::OnAttached() {
        Rebuild();
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _system->AddScatter(*this, {});
        }
    }

    void ModelScatterComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveScatter(*this, {});
            _system = nullptr;
        }
    }

    void ModelScatterComponent::CollectAssets(Vector<PoolString>& assets) const {
        for (const ScatterModel& entry : _models) {
            assets.push_back(entry.model);
        }
    }

    void ModelScatterComponent::OnPropertyWritten(StringView /*field*/) {
        // By what the fields hold and not by the name: the inspector gives none, and a change of the density alone must place nothing again
        if (!(MakeInputs() == _inputs)) {
            Rebuild();
        }
    }

    void ModelScatterComponent::Rebuild() {
        _inputs = MakeInputs();
        ++_revision;
        _resources.clear();
        _resources.reserve(_models.size());
        for (const ScatterModel& entry : _models) {
            IntrusivePtr<ModelResource>& loaded = _resources.emplace_back();
            if (entry.model.Empty()) {
                continue;
            }
            // The loader or the resource manager logs why a model does not load
            const ResourceHandle<ModelResource> handle = CoreManager::GetResourceManager().Load<ModelResource>(entry.model.ToStringView());
            if (handle && handle->GetState() == ResourceState::Loaded) {
                loaded = handle.GetPtr();
            }
        }
    }

    ScatterParams ModelScatterComponent::MakeParams(Vector<float>& weights) const {
        weights.clear();
        weights.reserve(_models.size());
        for (const ScatterModel& entry : _models) {
            weights.push_back(entry.weight);
        }
        return {.weights = {weights.data(), weights.size()},
                .places = {_places.data(), _places.size()},
                .area = _area,
                .spacing = _spacing,
                .seed = _seed,
                .minScale = _minScale,
                .maxScale = _maxScale,
                .maxTurn = _maxTurn,
                .groupSize = _groupSize};
    }

    ModelScatterComponent::Inputs ModelScatterComponent::MakeInputs() const {
        return {_models, _places, _area, _spacing, _densityMap, _seed, _minScale, _maxScale, _maxTurn, _groupSize, _bend, _translucency, _flatSize > 0.0f};
    }

    void ModelScatterComponent::ReportProblems(const SceneNode& /*node*/, ComponentProblems& problems) const {
        if (std::all_of(_models.begin(), _models.end(), [](const ScatterModel& entry) { return entry.model.Empty(); })) {
            problems.Add(ContentSeverity::Error, "models", "no model is named: nothing is drawn");
            return;
        }
        for (size_t i = 0; i < _models.size(); ++i) {
            if (_models[i].model.Empty() && _models[i].weight > 0.0f) {
                problems.Add(ContentSeverity::Warning, "models", Format("models[{}] names no model and has a weight above 0: the copies it gets are not drawn", i));
            }
        }
        if (_minScale > _maxScale) {
            problems.Add(ContentSeverity::Warning, "minScale", "minScale is above maxScale");
        }
        if (!_places.empty() && !_densityMap.Empty()) {
            problems.Add(ContentSeverity::Warning, "densityMap", "there is a list of places, so the density map is not read");
        }
        if (!IsFiniteAndNotNegative(_drawDistance)) {
            problems.Add(ContentSeverity::Warning, "drawDistance", "the draw distance is negative or not a number, so there is no limit");
        }
        for (const IntrusivePtr<ModelResource>& resource : _resources) {
            if (const Optional<String> heavy = resource ? DescribeHeavyScatterModel(*resource) : std::nullopt) {
                problems.Add(ContentSeverity::Warning, "models", *heavy);
            }
        }
        // Placed without the map, which only takes candidates away
        Vector<float> weights;
        if (const std::expected<ScatterField, String> field = PlaceScatter(MakeParams(weights)); !field) {
            problems.Add(ContentSeverity::Error, _places.empty() ? "area" : "places", Format("nothing is drawn: {}", field.error()));
        }
    }

}  // namespace BECore
