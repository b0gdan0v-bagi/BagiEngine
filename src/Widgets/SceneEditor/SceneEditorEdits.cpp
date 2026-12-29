#include "SceneEditorEdits.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>
#include <Widgets/ImGuiTextInput.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

    }  // namespace

    void SceneEditorEdits::SealFinishedGesture() {
        if (_gesture.Ended(ImGui::GetActiveID())) {
            History().SealStep();
            _step = 0;
        }
    }

    void SceneEditorEdits::TakeBackGestureOfAnotherScene(const Scene& edited) {
        if (_step == 0 || _stepScene == &edited) {
            return;
        }
        const Span<const IntrusivePtr<Scene>> loaded = CoreManager::GetSceneManager().GetScenes();
        const bool isLoaded = eastl::any_of(loaded.begin(), loaded.end(), [this](const IntrusivePtr<Scene>& scene) { return scene.Get() == _stepScene; });
        const CommandHistory& steps = History().GetSteps();
        const size_t position = steps.GetPosition();
        // Anything recorded on top of it since, or a history that already holds another scene's steps, leaves it as it is, and so does a save: the file holds it
        if (isLoaded && position != 0 && position == steps.GetStepCount() && !steps.IsAtSavedPoint() && steps.GetStep(position - 1).serial == _step) {
            History().Undo(*_stepScene);
        }
        _step = 0;
    }

    void SceneEditorEdits::NoteStep(Scene& scene) {
        const CommandHistory& steps = History().GetSteps();
        _stepScene = &scene;
        _step = steps.GetPosition() != 0 ? steps.GetStep(steps.GetPosition() - 1).serial : 0;
    }

    void SceneEditorEdits::InspectCards(const SceneNode& node, size_t cards) {
        if (node.GetRuntimeId() != _node) {
            Release();
            _node = node.GetRuntimeId();
        }
        _cards.resize(cards);
    }

    void SceneEditorEdits::BeginCard(Scene& scene, size_t card, IComponent& component) {
        IComponent* const edited[] = {&component};
        History().BeginEdit(scene, _cards[card], edited);
        _textCommits = GetTextCommitCount();
    }

    Optional<PoolString> SceneEditorEdits::MakeReference(Scene& scene, size_t card, const SceneNode& from, SceneNode& target) {
        return History().MakeReference(scene, _cards[card], from, target);
    }

    void SceneEditorEdits::CommitCard(Scene& scene, size_t card, const IComponent& component) {
        const SceneNode* const node = component.TryGetNode();
        if (node == nullptr) {
            return;
        }
        const StringView type = component.GetTypeMeta().typeName;
        const String label = "Edit {} of {}"_format(type, node->GetName().CStr());
        const String mergeTarget = "component:{}:{}:{}"_format(_node, type, ComponentOrdinalOf(*node, component));
        if (History().CommitEdit(scene, _cards[card], label, mergeTarget)) {
            NoteStep(scene);
        }
        // A committed text is a whole edit; what the item held by now changes is not of it
        if (GetTextCommitCount() != _textCommits) {
            History().SealStep();
            _step = 0;
        }
    }

    void SceneEditorEdits::RenameNode(Scene& scene, SceneNode& node, PoolString name) {
        const String mergeTarget = "name:{}"_format(node.GetRuntimeId());
        if (History().RenameNode(scene, node, name, mergeTarget)) {
            NoteStep(scene);
        }
    }

    void SceneEditorEdits::SetNodeLayer(Scene& scene, SceneNode& node, int32_t layer) {
        const String mergeTarget = "layer:{}"_format(node.GetRuntimeId());
        if (History().SetNodeLayer(scene, node, layer, mergeTarget)) {
            NoteStep(scene);
        }
    }

    void SceneEditorEdits::Release() {
        _cards.clear();
        _node = 0;
    }

}  // namespace BECore
