#include "StressContext.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Stress/Components/StressEntitiesComponent.h>
#include <Stress/RmlUi/StressRmlUiComponent.h>
#include <Stress/StressGame.h>

namespace BECore::Stress {

    bool StressSceneSystem::Register(StressStateComponent& owner, StressContext& context) {
        if (_context != nullptr) {
            return false;
        }
        _context = &context;
        _owner = &owner;
        return true;
    }

    void StressSceneSystem::Unregister(const StressContext& context) {
        if (_context == &context) {
            _context = nullptr;
            _owner = nullptr;
        }
    }

    StressContext* FindStressContext(const Scene& scene) {
        if (StressGame* const game = StressGame::GetActive()) {
            return &game->GetContext();
        }
        const StressSceneSystem* const system = scene.FindSystem<StressSceneSystem>();
        return system != nullptr ? system->GetContext() : nullptr;
    }

    void ReleaseStressScene(Scene& scene) {
        for (const auto& child : scene.GetRootNode().GetChildren()) {
            if (const auto entities = child->GetComponent<StressEntitiesComponent>()) {
                entities->Release();
            }
            if (const auto rmlui = child->GetComponent<StressRmlUiComponent>()) {
                rmlui->Release();
            }
        }
    }

}  // namespace BECore::Stress
