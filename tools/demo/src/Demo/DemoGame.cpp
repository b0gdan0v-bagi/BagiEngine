#include "DemoGame.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/Bindings/BindingData.h>
#include <BECore/Cook/ContentCooker.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/Utils/EngineVersion.h>
#include <Demo/DemoNames.h>
#include <Events/InputEvents.h>
#include <Generated/DemoGame.gen.hpp>
#include <Stress/Components/StressStateComponent.h>
#include <Stress/StressContext.h>

namespace BECore::Demo {

    namespace {

        // Strict values, as ReadBindings reads: a release reads the cooked file
        const CookableConfig<BindingsDocument> kBindingsCooker{DemoNames::bindingsConfig, true};
        const CookableConfig<BindingsDocument> kBoardBindingsCooker{DemoBoardNames::bindingsConfig, true};

        /// The flag is the developer's consent: without it the channel stays closed and nothing is written
        void OpenTelemetry() {
            const Optional<StringView> folder = CoreManager::GetCommandLine().FindValue(DemoNames::telemetryFlag);
            Telemetry& telemetry = CoreManager::GetTelemetry();
            if (!folder || folder->empty() || telemetry.IsOpen()) {
                return;
            }
            telemetry.Open({.directory = Path(*folder), .app = "BagiDemo", .appVersion = String(kEngineVersion.data(), kEngineVersion.size())});
            telemetry.SetConsent(TelemetryConsent::Granted);
        }

    }  // namespace

    PoolString DemoGame::GetName() const {
        return DemoNames::game;
    }

    PoolString DemoGame::GetSceneName() const {
        const auto& commandLine = CoreManager::GetCommandLine();
        if (commandLine.HasFlag(DemoBoardNames::flag)) {
            return DemoBoardNames::scene;
        }
        if (commandLine.HasFlag(DemoPhysics3DNames::flag)) {
            return DemoPhysics3DNames::scene;
        }
        if (commandLine.HasFlag(DemoPhysicsNames::flag)) {
            return DemoPhysicsNames::scene;
        }
        // The first launch is the scene made to look good; the catalog is one flag or one choice of the dropdown away. The tour is of the catalog's nodes
        if (commandLine.HasFlag(DemoNames::catalogFlag) || commandLine.HasFlag(DemoNames::tutorialFlag)) {
            return DemoNames::scene;
        }
        return DemoShowcaseNames::scene;
    }

    void DemoGame::Start() {
        OpenTelemetry();
        _control.NoteChange();
        Subscribe<InputEvents::ActionEvent, &DemoGame::OnAction>(this);
    }

    void DemoGame::Stop() {
        UnsubscribeAll();
    }

    void DemoGame::SwitchScene(PoolString name) {
        if (!DemoStressNames::IsOffered(name)) {
            return;
        }
        SceneManager& scenes = CoreManager::GetSceneManager();
        Scene* const shown = scenes.GetActiveScene();
        scenes.SetActiveScene(name);
        if (scenes.GetActiveScene() != shown) {
            if (shown) {
                Stress::ReleaseStressScene(*shown);
            }
            _control.NoteChange();
        }
    }

    Optional<uint32_t> DemoGame::GetStressCount() const {
        const Scene* const shown = CoreManager::GetSceneManager().GetActiveScene();
        const DemoStressScene* const row = shown ? DemoStressNames::Find(shown->GetName()) : nullptr;
        const Stress::StressContext* const context = row && row->counted ? Stress::FindStressContext(*shown) : nullptr;
        if (context == nullptr) {
            return {};
        }
        return context->GetState().GetCount();
    }

    bool DemoGame::SetStressCount(uint32_t count) {
        const Scene* const shown = CoreManager::GetSceneManager().GetActiveScene();
        const DemoStressScene* const row = shown ? DemoStressNames::Find(shown->GetName()) : nullptr;
        const Stress::StressSceneSystem* const system = shown ? shown->FindSystem<Stress::StressSceneSystem>() : nullptr;
        Stress::StressStateComponent* const owner = system ? system->GetOwner() : nullptr;
        if (row == nullptr || !row->counted || owner == nullptr) {
            return false;
        }
        const uint32_t before = system->GetContext()->GetState().GetCount();
        owner->SetCount(std::min(count, row->cap));
        if (system->GetContext()->GetState().GetCount() != before) {
            _control.NoteChange();
        }
        return true;
    }

    void DemoGame::OnAction(const InputEvents::ActionEvent& e) {
        if (e.action == DemoSwitcherNames::action) {
            SwitchScene(e.value);
        } else if (e.action == DemoStressNames::countAction) {
            // The slider's text is a number of its own step; a value that is no number changes nothing
            if (const Optional<float> count = UIText::ParseFiniteFloat(e.value.ToStringView())) {
                SetStressCount(static_cast<uint32_t>(std::clamp(*count, 0.0f, static_cast<float>(Stress::kMaxCount))));
            }
        }
    }

}  // namespace BECore::Demo
