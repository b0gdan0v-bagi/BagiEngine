#include "ScenesPanelModel.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <Generated/ScenesPanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/ISceneEditorHost.h>
#include <Widgets/SceneEditor/SceneAssetDrop.h>

namespace BECore {

    namespace {

        constexpr StringView kRemoteText = "The editor shows an attached program: its scenes are not switched or made here.";
        constexpr StringView kPlayText = "Stop the game first: the scenes hold what it did.";
        constexpr StringView kNoEditorText = "There is no Scene Editor here: scenes are switched and made there.";
        constexpr StringView kNoSceneText = "Open a scene first: a new scene takes the view size of the open one.";

        constexpr StringView kOpenMark = "Open";
        constexpr StringView kStartMark = "Start";
        constexpr StringView kOpenStartMark = "Open, Start";

        ISceneEditorHost* Host() {
            return SceneEditorHostRegistry::GetInstance().Get();
        }

    }  // namespace

    ScenesPanelModel::ScenesPanelModel() : _reloader([](SceneManager& scenes, PoolString name) { return ReloadSceneFromConfig(scenes, name); }) {}

    TypedRef ScenesPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ScenesPanelModel::OnOpenChanged(bool open) {
        if (open) {
            // The manifest may have changed since the panel was last shown
            _rowsForced = true;
        } else {
            CancelQuestion();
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
        _view.startScene.clear();
        if (const Path& project = CoreManager::GetFileSystem().GetProjectFolder(); !project.Empty()) {
            if (const auto manifest = ReadProjectManifest(project)) {
                const StringView start = manifest->_startScene.ToStringView();
                _view.startScene.assign(start.data(), start.size());
            }
        }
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
            const StringView mark = row.active ? (row.start ? kOpenStartMark : kOpenMark) : (row.start ? kStartMark : StringView());
            row.mark.assign(mark.data(), mark.size());
        }
        _view.hasRows = !_view.rows.empty();
    }

    void ScenesPanelModel::Update() {
        if (_rowsForced || RowsAreStale()) {
            RebuildRows();
        }
        _view.canCreate = !_view.newName.empty();
    }

    bool ScenesPanelModel::RunCommand(StringView id, StringView argument) {
        using namespace EditorCommandIds;
        if (id == kSceneNew.View()) {
            RequestNew(argument);
        } else if (id == kSceneOpen.View()) {
            RequestOpen(argument);
        } else if (id == kSceneOpenSave.View()) {
            AnswerSave();
        } else if (id == kSceneOpenDiscard.View()) {
            AnswerDiscard();
        } else if (id == kSceneOpenCancel.View()) {
            CancelQuestion();
        } else {
            return false;
        }
        return true;
    }

    void ScenesPanelModel::Fail(StringView text) {
        _view.error.assign(text.data(), text.size());
        _view.hasError = true;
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

    void ScenesPanelModel::RequestNew(StringView argument) {
        CancelQuestion();
        _view.error.clear();
        _view.hasError = false;
        _view.templateError.clear();
        _view.hasTemplateError = false;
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

    std::expected<PoolString, String> ScenesPanelModel::CheckTemplate() {
        const NodeFileLoader loader = _fileSystem != nullptr ? MakeFileSystemNodeLoader(*_fileSystem) : CoreManager::GetNodeFileImages().MakeLoader();
        const std::expected<PoolString, String> ref = ValidateSceneTemplate(loader, StringView(_view.templateRef.data(), _view.templateRef.size()));
        if (!ref) {
            _view.templateError = ref.error();
            _view.hasTemplateError = true;
            EditorToastEvent::Emit(ToastLevel::Warning, ref.error());
        }
        return ref;
    }

    void ScenesPanelModel::RequestOpen(StringView argument) {
        CancelQuestion();
        _view.error.clear();
        _view.hasError = false;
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
            const NodeFileLoader loader = _fileSystem != nullptr ? MakeFileSystemNodeLoader(*_fileSystem) : CoreManager::GetNodeFileImages().MakeLoader();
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
            scenes.RemoveScene(*made);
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

}  // namespace BECore
