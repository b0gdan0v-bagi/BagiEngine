#include "StressStateComponent.h"

#include <BECore/Scene/Scene.h>
#include <Generated/StressStateComponent.gen.hpp>
#include <Stress/StressNames.h>

namespace BECore::Stress {

    void StressStateComponent::OnAttached() {
        Scene* const scene = GetNode().TryGetScene();
        if (scene == nullptr) {
            return;
        }
        const Optional<StressScene> kind = SceneOfName(scene->GetName());
        if (!kind) {
#ifndef STRESS_WITH_RMLUI
            if (scene->GetName() == StressNames::rmlui) {
                return;
            }
#endif
            LOG_ERROR("StressStateComponent: the scene {} is not a stress scene; its stress components do nothing", scene->GetName().ToStringView());
            return;
        }
        StressSceneSystem& system = scene->GetOrMakeSystem<StressSceneSystem>();
        StressSettings settings;
        settings.scene = *kind;
        settings.count = std::min(_count, kMaxCount);
        settings.language = _language;
        _context.emplace(settings);
        if (!system.Register(*this, *_context)) {
            LOG_ERROR("StressStateComponent: the scene {} already has a stress state; this one is ignored", scene->GetName().ToStringView());
            _context.reset();
            return;
        }
        _system = &system;
    }

    void StressStateComponent::OnDetached() {
        if (_system != nullptr) {
            _system->Unregister(*_context);
            _system = nullptr;
        }
        _context.reset();
    }

    void StressStateComponent::SetCount(uint32_t count) {
        _count = std::clamp(count, 1u, kMaxCount);
        if (_context) {
            _context->GetState().SetCount(_count);
        }
    }

    void StressStateComponent::OnPropertyWritten(StringView /*field*/) {
        if (_context) {
            _context->GetState().SetCount(_count);
            _context->GetState().SetLanguage(_language);
        }
    }

}  // namespace BECore::Stress
