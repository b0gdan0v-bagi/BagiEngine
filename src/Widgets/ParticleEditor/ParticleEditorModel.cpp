#include "ParticleEditorModel.h"

#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/SceneEditEvents.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/SceneEvents.h>
#include <Generated/ParticleEditorModel.gen.hpp>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>

namespace BECore {

    namespace {

        constexpr StringView kEditLabel = "Edit particle effect";

        SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

    }  // namespace

    TypedRef ParticleEditorModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ParticleEditorModel::Initialize() {
        Subscribe<SceneSelectionChangedEvent, &ParticleEditorModel::OnSelectionChanged>(this);
        // Whoever keeps a pointer into a scene drops it when the objects of the scenes are made anew (`Widgets/SceneEditor/CLAUDE.md`, "Play and Stop")
        Subscribe<ScenesCapturedEvent, &ParticleEditorModel::OnSceneObjectsReplaced>(this);
        Subscribe<ScenesWillRestoreEvent, &ParticleEditorModel::OnSceneObjectsReplaced>(this);
        Subscribe<SceneEvents::SceneStructureEditedEvent, &ParticleEditorModel::OnSceneObjectsReplaced>(this);
        Subscribe<SceneEditAppliedEvent, &ParticleEditorModel::OnEditApplied>(this);
        _effectSource = PanelDataSources::GetInstance().Register(kEffectSource, [this] { return _emitter ? TypedRef::Of(_emitter->_effect) : TypedRef{}; });
    }

    void ParticleEditorModel::OnSelectionChanged(const SceneSelectionChangedEvent& event) {
        // The pointers of the event are good for the event only: the ids are what is kept
        Scene* const active = CoreManager::GetSceneManager().GetActiveScene();
        SceneNode* const primary = event.nodes.empty() ? nullptr : event.nodes.back();
        if (primary == nullptr || active == nullptr || event.scene != active) {
            _sceneRoot = 0;
            _nodeId = 0;
            _mergeTarget.clear();
            DropEmitter();
            ShowState(nullptr);
            return;
        }
        const uint64_t root = active->GetRootNode().GetRuntimeId();
        const uint64_t node = primary->GetRuntimeId();
        if (root != _sceneRoot || node != _nodeId) {
            DropEmitter();
            _sceneRoot = root;
            _nodeId = node;
            _mergeTarget = "particleEffect:{}"_format(node);
        }
        Resolve();
        ShowState(_emitter ? &_emitter->GetNode() : nullptr);
    }

    void ParticleEditorModel::OnSceneObjectsReplaced() {
        DropEmitter();
        ShowState(nullptr);
    }

    void ParticleEditorModel::OnEditApplied(const SceneEditAppliedEvent&) {
        // An undo or a redo wrote the scene: what the open edit would diff is not the panel's change
        DropEdit();
    }

    void ParticleEditorModel::OnOpenChanged(bool open) {
        if (!open) {
            DropEmitter();
        }
    }

    Scene* ParticleEditorModel::Resolve() {
        Scene* const scene = CoreManager::GetSceneManager().GetActiveScene();
        SceneNode* node = nullptr;
        if (scene != nullptr && _nodeId != 0 && scene->GetRootNode().GetRuntimeId() == _sceneRoot) {
            node = FindNodeByRuntimeId(scene->GetRootNode(), _nodeId);
        }
        IntrusivePtr<ParticleEmitterComponent> emitter = node != nullptr ? node->GetComponent<ParticleEmitterComponent>() : IntrusivePtr<ParticleEmitterComponent>();
        if (emitter != _emitter) {
            DropEdit();
            _emitter = eastl::move(emitter);
        }
        return _emitter ? scene : nullptr;
    }

    void ParticleEditorModel::DropEmitter() {
        DropEdit();
        _emitter.Reset();
    }

    void ParticleEditorModel::DropEdit() {
        _editOpen = false;
        _capture.Release();
    }

    void ParticleEditorModel::ShowState(const SceneNode* node) {
        const bool has = node != nullptr;
        _view.hasEmitter = has;
        _view.noEmitter = !has;
        const PoolString name = has ? node->GetName() : PoolString();
        if (name != _shownName) {
            _shownName = name;
            _view.nodeName.assign(name.ToStringView().data(), name.ToStringView().size());
        }
    }

    void ParticleEditorModel::Update() {
        Scene* const scene = Resolve();
        ShowState(_emitter ? &_emitter->GetNode() : nullptr);
        if (scene == nullptr) {
            return;
        }
        IComponent* const edited[] = {_emitter.Get()};
        History().BeginEdit(*scene, _capture, edited);
        _editOpen = true;
    }

    void ParticleEditorModel::EndUpdate() {
        if (!_editOpen) {
            return;
        }
        _editOpen = false;
        Scene* const scene = CoreManager::GetSceneManager().GetActiveScene();
        if (scene == nullptr || !_emitter) {
            _capture.Release();
            return;
        }
        History().CommitEdit(*scene, _capture, kEditLabel, _mergeTarget);
    }

    bool ParticleEditorModel::RunCommand(StringView /*id*/, StringView /*argument*/) {
        return false;
    }

}  // namespace BECore
