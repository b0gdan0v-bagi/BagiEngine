#include "DemoTutorialComponent.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/Cook/ContentCooker.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Tutorial/TutorialHub.h>
#include <BECore/Tutorial/TutorialLibrary.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UIVars.h>
#include <Demo/DemoNames.h>
#include <Events/InputEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/DemoTutorialComponent.gen.hpp>

namespace BECore::Demo {

    namespace {

        // Strict values, as the loader of a tutorial reads: a release reads the cooked file
        const CookableConfig<TutorialLibrary> kTutorialCooker{DemoNames::tutorialConfig, true};

    }  // namespace

    void DemoTutorialComponent::OnAttached() {
        _startPending = CoreManager::GetCommandLine().HasFlag(DemoNames::tutorialFlag);
        // The loader says in the log why it refuses
        if (auto library = LoadTutorialLibrary(DemoNames::tutorialConfig)) {
            Use(std::move(*library));
        }
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &DemoTutorialComponent::OnUpdate>(this);
        SubscribeInScene<InputEvents::ActionEvent, &DemoTutorialComponent::OnAction>(this);
    }

    void DemoTutorialComponent::Use(TutorialLibrary library) {
        _runner.reset();
        _context.reset();
        _library = MakeUnique<TutorialLibrary>(std::move(library));
        _context.emplace(_library->context);
        if (const auto level = _library->context.IndexOf(DemoNames::viewLevel)) {
            _context->Set(*level, _view);
        }
        _runner = MakeUnique<TutorialRunner>(*_library, *this, _progress, CoreManager::GetUIStrings());
        _runner->AttachTo(CoreManager::GetTutorials());
    }

    const Context* DemoTutorialComponent::GetTutorialContext() {
        _view.animate = CoreManager::GetUIVars().Get(DemoNames::animateVar) == DemoNames::on;
        SceneNode* fountain = FindFountain();
        const auto emitter = fountain != nullptr ? fountain->GetComponent<ParticleEmitterComponent>() : IntrusivePtr<ParticleEmitterComponent>();
        _view.emission = emitter ? emitter->_effect.rate : 0.0f;
        return _context.has_value() ? &*_context : nullptr;
    }

    bool DemoTutorialComponent::HasTutorialSituation(PoolString name) const {
        return name == DemoNames::tweensOnSituation;
    }

    bool DemoTutorialComponent::PrepareTutorialSituation(PoolString name, StringView /*argument*/) {
        if (!HasTutorialSituation(name)) {
            return false;
        }
        // Asked for as the toggle asks: the variable has an owner (config/DemoBindings.xml), and a write behind its back would leave its state wrong
        InputEvents::ActionEvent::Emit(DemoNames::animateAction, PoolString::Intern(DemoNames::on));
        return true;
    }

    Optional<Rect> DemoTutorialComponent::GetTutorialRect(PoolString name) {
        if (name != DemoNames::fountainRect) {
            return {};
        }
        SceneNode* fountain = FindFountain();
        const auto transform = fountain != nullptr ? fountain->GetComponent<TransformComponent>() : IntrusivePtr<TransformComponent>();
        if (!transform) {
            return {};
        }
        // The emitter stands at the centre of its node's rect and throws upwards
        const float x = transform->_x + transform->_width * 0.5f;
        const float y = transform->_y + transform->_height * 0.5f;
        return Rect{x - _sprayWidth * 0.5f, y - _sprayHeight, _sprayWidth, _sprayHeight};
    }

    void DemoTutorialComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        if (!_startPending || !_runner) {
            return;
        }
        _startPending = false;
        if (const auto started = _runner->Start(DemoNames::tour); !started.has_value()) {
            LOG_WARNING("DemoTutorialComponent: the tour does not start: {}", started.error().message);
        }
    }

    void DemoTutorialComponent::OnAction(const InputEvents::ActionEvent& event) {
        if (event.action == DemoNames::burstAction) {
            DemoBurstEvent::Emit();
        }
    }

    SceneNode* DemoTutorialComponent::FindFountain() {
        Scene* scene = TryGetScene();
        if (scene == nullptr) {
            return nullptr;
        }
        return FindSceneNodeByPath(scene->GetRootNode(), _fountainNode, _pathScratch).value_or(nullptr);
    }

}  // namespace BECore::Demo
