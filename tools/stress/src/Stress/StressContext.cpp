#include "StressContext.h"

#include <BECore/Scene/Scene.h>
#include <Stress/StressGame.h>

namespace BECore::Stress {

    bool StressSceneSystem::Register(StressContext& context) {
        if (_context != nullptr) {
            return false;
        }
        _context = &context;
        return true;
    }

    void StressSceneSystem::Unregister(const StressContext& context) {
        if (_context == &context) {
            _context = nullptr;
        }
    }

    StressContext* FindStressContext(const Scene& scene) {
        if (StressGame* const game = StressGame::GetActive()) {
            return &game->GetContext();
        }
        const StressSceneSystem* const system = scene.FindSystem<StressSceneSystem>();
        return system != nullptr ? system->GetContext() : nullptr;
    }

}  // namespace BECore::Stress
