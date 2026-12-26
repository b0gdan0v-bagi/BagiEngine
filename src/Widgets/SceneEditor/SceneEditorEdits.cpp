#include "SceneEditorEdits.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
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
        }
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
        History().CommitEdit(scene, _cards[card], label, mergeTarget);
        // A committed text is a whole edit; what the item held by now changes is not of it
        if (GetTextCommitCount() != _textCommits) {
            History().SealStep();
        }
    }

    void SceneEditorEdits::RenameNode(Scene& scene, SceneNode& node, PoolString name) {
        const String mergeTarget = "name:{}"_format(node.GetRuntimeId());
        History().RenameNode(scene, node, name, mergeTarget);
    }

    void SceneEditorEdits::SetNodeLayer(Scene& scene, SceneNode& node, int32_t layer) {
        const String mergeTarget = "layer:{}"_format(node.GetRuntimeId());
        History().SetNodeLayer(scene, node, layer, mergeTarget);
    }

    void SceneEditorEdits::Release() {
        _cards.clear();
        _node = 0;
    }

}  // namespace BECore
