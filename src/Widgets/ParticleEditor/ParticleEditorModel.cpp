#include "ParticleEditorModel.h"

#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditEvents.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/Time.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Events/ConfigEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/ParticleEditorModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ParticleEditor/ParticlePresetsFile.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>

namespace BECore {

    namespace {

        constexpr StringView kEditLabel = "Edit particle effect";

        SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

    }  // namespace

    ParticleEditorModel::~ParticleEditorModel() {
        EndPreview();
    }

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
        Subscribe<ConfigEvents::ConfigChangedEvent, &ParticleEditorModel::OnConfigChanged>(this);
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
        if (_open) {
            Resolve();
        }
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

    void ParticleEditorModel::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        // A save of a preset file through the config documents, or a change of it on disk, while the panel is open or not: an edit in memory is no change of the file
        if (event.cause != ConfigEvents::ConfigChangeCause::Edited && IsParticlePresetsConfig(event.name)) {
            _presets.Reload();
        }
    }

    void ParticleEditorModel::OnOpenChanged(bool open) {
        _open = open;
        if (open) {
            _presets.Reload();
        } else {
            DropEmitter();
        }
    }

    void ParticleEditorModel::SetFileSystem(const FileSystem& fileSystem) {
        _presets = ParticlePresets(fileSystem);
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
            EndPreview();
            _emitter = eastl::move(emitter);
            _view.paused = false;
            // A Play drives what the editor found again: the game's emitter is not started here
            if (_emitter && CoreManager::GetPlaySession().IsEditing()) {
                _emitter->Play();
                _previewing = true;
            }
        }
        return _emitter ? scene : nullptr;
    }

    void ParticleEditorModel::DropEmitter() {
        DropEdit();
        EndPreview();
        _emitter.Reset();
    }

    void ParticleEditorModel::EndPreview() {
        // Only what the model started: the emitter of a Play is the game's, and a release path must leave it running
        if (_emitter && _previewing) {
            _emitter->ResetPreview();
        }
        _previewing = false;
    }

    void ParticleEditorModel::DropEdit() {
        _editOpen = false;
        _capture.Release();
    }

    void ParticleEditorModel::ShowState(const SceneNode* node) {
        const bool has = node != nullptr;
        _view.hasEmitter = has;
        _view.noEmitter = !has;
        const StringView refusal = has ? HierarchyModel::EditRefusal(*node) : StringView{};
        _view.locked = !refusal.empty();
        if (StringView(_view.lockedText) != refusal) {
            _view.lockedText.assign(refusal.data(), refusal.size());
        }
        _view.canEdit = has && !_view.locked;
        const PoolString name = has ? node->GetName() : PoolString();
        if (name != _shownName) {
            _shownName = name;
            _view.nodeName.assign(name.ToStringView().data(), name.ToStringView().size());
        }
    }

    void ParticleEditorModel::Update() {
        if (_presets.GetVersion() != _rowsVersion) {
            RebuildPresetRows();
        }
        _view.saveAsValid = ParticlePresets::IsValidName(_view.presetName);
        Scene* const scene = Resolve();
        ShowState(_emitter ? &_emitter->GetNode() : nullptr);
        if (scene == nullptr) {
            return;
        }
        if (CoreManager::GetPlaySession().IsEditing()) {
            Advance(CoreManager::GetTime().GetDeltaTime());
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

    void ParticleEditorModel::Advance(float dt) {
        if (_emitter && !_view.paused) {
            _emitter->AdvancePreview(dt);
        }
    }

    void ParticleEditorModel::RebuildPresetRows() {
        _rowsVersion = _presets.GetVersion();
        _view.presets.clear();
        for (const ParticlePresetListing& listing : _presets.List()) {
            ParticlePresetRow& row = _view.presets.emplace_back();
            row.name.assign(listing.name.data(), listing.name.size());
            const StringView origin = EnumUtils<ParticlePresetOrigin>::ToString(listing.origin);
            row.origin.assign(origin.data(), origin.size());
        }
    }

    void ParticleEditorModel::SetStatus(StringView text) {
        _view.presetStatus.assign(text.data(), text.size());
    }

    void ParticleEditorModel::Restart() {
        _emitter->Clear();
        _emitter->Play();
        _view.paused = false;
    }

    void ParticleEditorModel::ApplyPreset(StringView name) {
        if (!_emitter) {
            SetStatus("Select a node with a ParticleEmitterComponent first");
            return;
        }
        if (const StringView refusal = HierarchyModel::EditRefusal(_emitter->GetNode()); !refusal.empty()) {
            SetStatus(refusal);
            return;
        }
        const ParticleEffect* const preset = _presets.Find(name);
        Scene* const scene = CoreManager::GetSceneManager().GetActiveScene();
        if (preset == nullptr || scene == nullptr) {
            SetStatus(Format("No preset named '{}'", name));
            return;
        }
        // The command may come inside the frame's open edit: what the panel wrote before it is a step of its own, and what it writes after it is captured anew
        const bool wasOpen = _editOpen;
        if (wasOpen) {
            History().CommitEdit(*scene, _capture, kEditLabel, _mergeTarget);
        }
        IComponent* const edited[] = {_emitter.Get()};
        History().BeginEdit(*scene, _capture, edited);
        _emitter->_effect = *preset;
        History().CommitEdit(*scene, _capture, Format("Apply particle preset {}", name), {});
        if (wasOpen) {
            History().BeginEdit(*scene, _capture, edited);
        }
        Restart();
        SetStatus(Format("Applied preset '{}'", name));
    }

    void ParticleEditorModel::SavePreset() {
        if (!_emitter) {
            SetStatus("Select a node with a ParticleEmitterComponent first");
            return;
        }
        if (_emitter->GetNode().HasEditorFlag(EditorFlags::Locked)) {
            SetStatus("The node is locked in the editor: unlock it to save its effect as a preset");
            return;
        }
        // The write would make that editor drop its edits of the file
        if (const String path = ParticlePresets::AppFilePath(); CoreManager::GetEditorDocuments().HasUnsavedEditsOf(path)) {
            SetStatus(Format("Not saved: {} has unsaved edits in Files or of a control client: save or discard them there first", path));
            return;
        }
        const StringView name = _view.presetName;
        const Optional<ParticlePresetOrigin> before = _presets.OriginOf(name);
        if (const std::expected<void, String> saved = _presets.SaveAs(name, _emitter->_effect); !saved) {
            SetStatus(saved.error());
            return;
        }
        if (before == ParticlePresetOrigin::App) {
            SetStatus(Format("Replaced preset '{}'", name));
        } else if (before == ParticlePresetOrigin::Engine) {
            SetStatus(Format("Saved preset '{}' in the app's file, where it wins over the engine's", name));
        } else {
            SetStatus(Format("Saved preset '{}'", name));
        }
    }

    bool ParticleEditorModel::RunCommand(StringView id, StringView argument) {
        if (id == EditorCommandIds::kParticlesPause.View()) {
            if (_emitter) {
                _view.paused = !_view.paused;
            }
        } else if (id == EditorCommandIds::kParticlesRestart.View()) {
            if (_emitter) {
                Restart();
            }
        } else if (id == EditorCommandIds::kParticlesBurst.View()) {
            if (_emitter) {
                _emitter->BurstAtCenter();
            }
        } else if (id == EditorCommandIds::kParticlesApplyPreset.View()) {
            ApplyPreset(argument);
        } else if (id == EditorCommandIds::kParticlesSavePreset.View()) {
            SavePreset();
        } else {
            return false;
        }
        return true;
    }

}  // namespace BECore
