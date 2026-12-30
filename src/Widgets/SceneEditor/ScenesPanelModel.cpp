#include "ScenesPanelModel.h"

#include <Apps/AppManager.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <EASTL/algorithm.h>
#include <Generated/ScenesPanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/ISceneEditorHost.h>
#include <Widgets/SceneEditor/SceneAssetDrop.h>

namespace BECore {

    namespace {

        constexpr StringView kRemoteText = "The editor shows an attached program: its scenes are not switched, made or deleted here.";
        constexpr StringView kPlayText = "Stop the app first: the scenes hold what it did.";
        constexpr StringView kNoEditorText = "There is no Scene Editor here: scenes are switched, made and deleted there.";
        constexpr StringView kNoSceneText = "Open a scene first: a new scene takes the view size of the open one.";

        constexpr StringView kOpenMark = "Open";
        constexpr StringView kStartMark = "Start";
        constexpr StringView kOpenStartMark = "Open, Start";
        constexpr StringView kOpenUnsavedMark = "Open, unsaved";
        constexpr StringView kOpenStartUnsavedMark = "Open, Start, unsaved";

        constexpr StringView kNoSceneLabel = "No scene";
        constexpr StringView kUnsavedSuffix = " *";

        /// Model updates after a delete before the scene is let go: the first may run in the frame of the delete, behind the Scene Editor's
        constexpr uint32_t kRemovedHoldUpdates = 2;

        ISceneEditorHost* Host() {
            return SceneEditorHostRegistry::GetInstance().Get();
        }

    }  // namespace

    ScenesPanelModel::ScenesPanelModel()
        : _reloader([](SceneManager& scenes, PoolString name) { return ReloadSceneFromConfig(scenes, name); }),
          _remover([](StringView name) { return RemoveSceneFromConfig(CoreManager::GetConfigManager(), name); }) {}

    TypedRef ScenesPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ScenesPanelModel::OnOpenChanged(bool open) {
        if (open) {
            // The manifest may have changed since the panel was last shown
            _rowsForced = true;
        } else {
            CancelQuestion();
            CancelDelete();
        }
    }

    bool ScenesPanelModel::RowsAreStale() const {
        const SceneManager& scenes = CoreManager::GetSceneManager();
        const Span<const IntrusivePtr<Scene>> loaded = scenes.GetScenes();
        if (scenes.GetActiveScene() != _rowActive || loaded.size() != _rowScenes.size()) {
            return true;
        }
        for (size_t i = 0; i < loaded.size(); ++i) {
            if (loaded[i].Get() != _rowScenes[i]) {
                return true;
            }
        }
        return false;
    }

    void ScenesPanelModel::RebuildRows() {
        _rowsForced = false;
        const SceneManager& scenes = CoreManager::GetSceneManager();
        ReadStartScenes();
        const bool several = scenes.GetScenes().size() > 1;
        _rowActive = scenes.GetActiveScene();
        _rowScenes.clear();
        _view.rows.clear();
        for (const IntrusivePtr<Scene>& scene : scenes.GetScenes()) {
            _rowScenes.push_back(scene.Get());
            SceneRow& row = _view.rows.emplace_back();
            const StringView name = scene->GetName().ToStringView();
            row.name.assign(name.data(), name.size());
            row.active = scene.Get() == _rowActive;
            row.start = !_view.startScene.empty() && StringView(_view.startScene.data(), _view.startScene.size()) == name;
            row.canOpen = !row.active;
            row.canDelete = several && eastl::find(_startScenes.begin(), _startScenes.end(), scene->GetName()) == _startScenes.end();
        }
        RefreshMarks();
    }

    void ScenesPanelModel::RefreshMarks() {
        for (SceneRow& row : _view.rows) {
            StringView mark = row.start ? kStartMark : StringView();
            if (row.active) {
                mark = row.start ? (_unsaved ? kOpenStartUnsavedMark : kOpenStartMark) : (_unsaved ? kOpenUnsavedMark : kOpenMark);
            }
            row.mark.assign(mark.data(), mark.size());
        }
        const StringView name = _rowActive != nullptr ? _rowActive->GetName().ToStringView() : kNoSceneLabel;
        _view.label.clear();
        if (_iconOnly) {
            return;
        }
        _view.label.append(name.data(), name.size());
        if (_rowActive != nullptr && _unsaved) {
            _view.label.append(kUnsavedSuffix.data(), kUnsavedSuffix.size());
        }
    }

    bool ScenesPanelModel::IsOpenSceneUnsaved() {
        if (RemoteSessionRegistry::GetInstance().GetRemote() != nullptr) {
            return false;
        }
        const ISceneEditorHost* const host = Host();
        return host != nullptr && host->GetInspected().dirty;
    }

    void ScenesPanelModel::ReadStartScenes() {
        _startScenes.clear();
        _view.startScene.clear();
        const FileSystem& files = _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
        if (const Path& project = files.GetProjectFolder(); !project.Empty()) {
            if (const auto manifest = ReadProjectManifest(project)) {
                const StringView start = manifest->_startScene.ToStringView();
                _view.startScene.assign(start.data(), start.size());
                _startScenes.push_back(manifest->_startScene);
                return;
            }
        }
        // No manifest says it: a registered game shows its own scene when it starts
        const AppManager& games = AppManager::GetInstance();
        if (const IApp* const selected = games.GetSelected()) {
            if (const PoolString scene = selected->GetSceneName(); !scene.Empty()) {
                _startScenes.push_back(scene);
            }
        }
        for (const IntrusivePtr<IApp>& game : games.GetAll()) {
            if (const PoolString scene = game->GetSceneName(); !scene.Empty()) {
                _startScenes.push_back(scene);
            }
        }
    }

    void ScenesPanelModel::Update() {
        if (!_removed.empty() && ++_updatesSinceDelete >= kRemovedHoldUpdates) {
            _removed.clear();
        }
        const bool unsaved = IsOpenSceneUnsaved();
        const bool iconOnly = IsPagedLayout(GetActiveEditorLayout());
        const bool marksMoved = unsaved != _unsaved || iconOnly != _iconOnly;
        _unsaved = unsaved;
        _iconOnly = iconOnly;
        if (_rowsForced || RowsAreStale()) {
            RebuildRows();
        } else if (marksMoved) {
            RefreshMarks();
        }
        _view.canCreate = !_view.newName.empty();
        _view.playing = CoreManager::GetPlaySession().IsSaveBlocked();
    }

    bool ScenesPanelModel::RunCommand(StringView id, StringView argument) {
        using namespace EditorCommandIds;
        if (id == kViewScenes.View()) {
            RequestList();
        } else if (id == kSceneListOpened.View()) {
            _rowsForced = true;
        } else if (id == kSceneNew.View()) {
            RequestNew(argument);
        } else if (id == kSceneOpen.View()) {
            RequestOpen(argument);
        } else if (id == kSceneOpenSave.View()) {
            AnswerSave();
        } else if (id == kSceneOpenDiscard.View()) {
            AnswerDiscard();
        } else if (id == kSceneOpenCancel.View()) {
            CancelQuestion();
        } else if (id == kSceneDelete.View()) {
            RequestDelete(argument);
        } else if (id == kSceneDeleteConfirm.View()) {
            AnswerDelete();
        } else if (id == kSceneDeleteCancel.View()) {
            CancelDelete();
        } else {
            return false;
        }
        return true;
    }

    void ScenesPanelModel::Fail(StringView text) {
        _view.error.assign(text.data(), text.size());
        EditorToastEvent::Emit(ToastLevel::Warning, text);
    }

    bool ScenesPanelModel::CanSwitch() {
        if (RemoteSessionRegistry::GetInstance().GetRemote() != nullptr) {
            Fail(kRemoteText);
        } else if (CoreManager::GetPlaySession().IsSaveBlocked()) {
            Fail(kPlayText);
        } else if (Host() == nullptr) {
            Fail(kNoEditorText);
        } else {
            return true;
        }
        return false;
    }

    void ScenesPanelModel::ClearError() {
        _view.error.clear();
    }

    void ScenesPanelModel::RequestList() {
        // The list is a popup, and opening it would take the modal of the question off the screen
        if (!_pending && !_pendingDelete) {
            _view.openRequest = true;
        }
    }

    void ScenesPanelModel::RequestNew(StringView argument) {
        CancelQuestion();
        CancelDelete();
        ClearError();
        _view.templateError.clear();
        if (!CanSwitch()) {
            return;
        }
        const StringView text = argument.empty() ? StringView(_view.newName.data(), _view.newName.size()) : argument;
        const auto name = ValidateSceneName(CoreManager::GetSceneManager(), text);
        if (!name) {
            Fail(name.error());
            return;
        }
        if (CoreManager::GetSceneManager().GetActiveScene() == nullptr) {
            Fail(kNoSceneText);
            return;
        }
        // Before the question about the unsaved scene: a Save the person answers must not be followed by a refusal
        if (!CheckTemplate()) {
            return;
        }
        Begin({true, *name});
    }

    NodeFileLoader ScenesPanelModel::MakeNodeFileLoader() const {
        return _fileSystem != nullptr ? MakeFileSystemNodeLoader(*_fileSystem) : CoreManager::GetNodeFileImages().MakeLoader();
    }

    std::expected<PoolString, String> ScenesPanelModel::CheckTemplate() {
        const NodeFileLoader loader = MakeNodeFileLoader();
        const std::expected<PoolString, String> ref = ValidateSceneTemplate(loader, StringView(_view.templateRef.data(), _view.templateRef.size()));
        if (!ref) {
            _view.templateError = ref.error();
            EditorToastEvent::Emit(ToastLevel::Warning, ref.error());
        }
        return ref;
    }

    void ScenesPanelModel::RequestOpen(StringView argument) {
        CancelQuestion();
        CancelDelete();
        ClearError();
        if (!CanSwitch()) {
            return;
        }
        SceneManager& scenes = CoreManager::GetSceneManager();
        const Optional<PoolString> known = PoolString::Find(argument);
        Scene* const scene = known ? scenes.GetSceneByName(*known) : nullptr;
        if (scene == nullptr) {
            Fail(Format("There is no scene named '{}'.", argument));
            return;
        }
        if (scene == scenes.GetActiveScene()) {
            Fail(Format("'{}' is open already.", argument));
            return;
        }
        Begin({false, *known});
    }

    void ScenesPanelModel::Begin(const Pending& request) {
        const Scene* const active = CoreManager::GetSceneManager().GetActiveScene();
        if (active == nullptr || !Host()->GetInspected().dirty) {
            Carry(request);
            return;
        }
        _pending = request;
        const String text = Format("'{}' has unsaved changes. Save them before {} '{}'?", active->GetName().ToStringView(), request.isNew ? "making" : "opening", request.name.ToStringView());
        _view.confirmText.assign(text.data(), text.size());
        _view.confirmOpen = true;
    }

    void ScenesPanelModel::Carry(const Pending& request) {
        if (request.isNew) {
            CreateAndOpen(request.name);
            return;
        }
        SceneManager& scenes = CoreManager::GetSceneManager();
        if (scenes.GetSceneByName(request.name) == nullptr) {
            Fail(Format("There is no scene named '{}'.", request.name.ToStringView()));
            return;
        }
        scenes.SetActiveScene(request.name);
    }

    void ScenesPanelModel::CreateAndOpen(PoolString name) {
        SceneManager& scenes = CoreManager::GetSceneManager();
        // Asked again: the question may have stood open while a client made a scene of that name or changed the template
        const auto valid = ValidateSceneName(scenes, name.ToStringView());
        Scene* const previous = scenes.GetActiveScene();
        if (!valid || previous == nullptr) {
            Fail(valid ? kNoSceneText : StringView(valid.error()));
            return;
        }
        const std::expected<PoolString, String> templateRef = CheckTemplate();
        if (!templateRef) {
            return;
        }
        const IntrusivePtr<Scene> made = MakeNewScene(*valid, previous);
        if (!scenes.AddScene(made)) {
            Fail(Format("The scene '{}' could not be added.", name.ToStringView()));
            return;
        }
        scenes.SetActiveScene(name);
        // The scene is in the file and the list from now on; a failed placement or save leaves nothing of it
        String why;
        if (!templateRef->Empty()) {
            const PoolString path = PoolString::Intern(Format("{}/{}{}", MountPoints::config.ToPoolString().ToStringView(), templateRef->ToStringView(), kNodeFileExtension));
            const NodeFileLoader loader = MakeNodeFileLoader();
            const std::expected<SceneNode*, String> placed = AddSceneNodeOfAsset(*made, SceneAssetDrop{AssetKind::Node, path, Vec2{}, Vec2{}, true}, loader);
            if (!placed) {
                why = Format("The template '{}' could not be placed, so the scene '{}' was not made: {}", templateRef->ToStringView(), name.ToStringView(), placed.error());
            }
        }
        if (why.empty() && !Host()->SaveActiveScene()) {
            why = Format("The scene '{}' could not be saved, so it was not made.", name.ToStringView());
        }
        if (!why.empty()) {
            scenes.SetActiveScene(previous->GetName());
            CoreManager::GetSceneEditHistory().Forget(*made);
            [[maybe_unused]] const bool removed = scenes.RemoveScene(*made);
            ASSERT(removed);  // the previous scene is the active one again
            Fail(why);
            return;
        }
        _view.newName.clear();
        _view.templateRef.clear();
    }

    void ScenesPanelModel::AnswerSave() {
        if (!_pending) {
            return;
        }
        const Pending request = *_pending;
        CancelQuestion();
        if (!CanSwitch()) {
            return;
        }
        if (!Host()->SaveActiveScene()) {
            Fail("The scene could not be saved, so nothing changed.");
            return;
        }
        Carry(request);
    }

    void ScenesPanelModel::AnswerDiscard() {
        if (!_pending) {
            return;
        }
        const Pending request = *_pending;
        CancelQuestion();
        if (!CanSwitch()) {
            return;
        }
        SceneManager& scenes = CoreManager::GetSceneManager();
        const Scene* const active = scenes.GetActiveScene();
        // A discard that keeps the edits would lose them silently later: when the file cannot give the scene back, nothing changes
        if (active == nullptr || !_reloader(scenes, active->GetName())) {
            Fail("The scene could not be read back from its file, so nothing changed.");
            return;
        }
        Carry(request);
    }

    void ScenesPanelModel::CancelQuestion() {
        _pending.reset();
        _view.confirmOpen = false;
        _view.confirmText.clear();
    }

    Scene* ScenesPanelModel::CheckDelete(StringView name) {
        const SceneManager& scenes = CoreManager::GetSceneManager();
        const Optional<PoolString> known = PoolString::Find(name);
        Scene* const scene = known ? scenes.GetSceneByName(*known) : nullptr;
        if (scene == nullptr) {
            Fail(Format("There is no scene named '{}'.", name));
            return nullptr;
        }
        if (scenes.GetScenes().size() < 2) {
            Fail(Format("'{}' is the only scene: an app needs one.", name));
            return nullptr;
        }
        ReadStartScenes();
        if (eastl::find(_startScenes.begin(), _startScenes.end(), *known) != _startScenes.end()) {
            Fail(Format("The app starts at the scene '{}', so it cannot be deleted.", name));
            return nullptr;
        }
        return scene;
    }

    PoolString ScenesPanelModel::FindSceneToShow(PoolString deleted) const {
        const SceneManager& scenes = CoreManager::GetSceneManager();
        for (const PoolString start : _startScenes) {
            if (scenes.GetSceneByName(start) != nullptr) {
                return start;
            }
        }
        for (const IntrusivePtr<Scene>& scene : scenes.GetScenes()) {
            if (scene->GetName() != deleted) {
                return scene->GetName();
            }
        }
        return {};
    }

    void ScenesPanelModel::RequestDelete(StringView argument) {
        CancelQuestion();
        CancelDelete();
        ClearError();
        if (!CanSwitch()) {
            return;
        }
        Scene* const scene = CheckDelete(argument);
        if (scene == nullptr) {
            return;
        }
        _pendingDelete = scene->GetName();
        const bool losesEdits = scene == CoreManager::GetSceneManager().GetActiveScene() ? Host()->GetInspected().dirty : CoreManager::GetSceneEditHistory().IsDirty(*scene);
        const String text = Format("Delete scene '{}'? It is removed from SceneConfig.xml and cannot be undone.{}", argument, losesEdits ? " Its unsaved changes are lost." : "");
        _view.deleteText.assign(text.data(), text.size());
        _view.deleteOpen = true;
    }

    void ScenesPanelModel::AnswerDelete() {
        if (!_pendingDelete) {
            return;
        }
        const PoolString name = *_pendingDelete;
        CancelDelete();
        // Asked again: a Play, a switch or a changed manifest may have come while the question stood open
        if (!CanSwitch()) {
            return;
        }
        Scene* const scene = CheckDelete(name.ToStringView());
        if (scene == nullptr) {
            return;
        }
        // The file first: when it keeps the scene, nothing here changes
        if (const std::expected<void, StringView> removed = _remover(name.ToStringView()); !removed) {
            Fail(Format("The scene '{}' was not deleted: {}.", name.ToStringView(), removed.error()));
            return;
        }
        SceneManager& scenes = CoreManager::GetSceneManager();
        const IntrusivePtr<Scene> held(scene);
        // Its mark would stay for good: no save is of a scene that is gone
        CoreManager::GetSceneEditHistory().Forget(*scene);
        if (scene == scenes.GetActiveScene()) {
            scenes.SetActiveScene(FindSceneToShow(name));
        }
        [[maybe_unused]] const bool dropped = scenes.RemoveScene(*held);
        ASSERT(dropped);  // a delete needs a second scene, which is active by now
        _removed.push_back(held);
        _updatesSinceDelete = 0;
    }

    void ScenesPanelModel::CancelDelete() {
        _pendingDelete.reset();
        _view.deleteOpen = false;
        _view.deleteText.clear();
    }

}  // namespace BECore
