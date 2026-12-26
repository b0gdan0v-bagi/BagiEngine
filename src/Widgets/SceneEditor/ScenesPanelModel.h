#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <expected>

namespace BECore {

    class FileSystem;
    class Scene;
    class SceneManager;

    /// A row of the table of scenes
    struct SceneRow {
        BE_CLASS(SceneRow)

        BE_REFLECT_FIELD String name;
        /// The scene the editor shows
        BE_REFLECT_FIELD bool active = false;
        /// The `startScene` of the project's manifest
        BE_REFLECT_FIELD bool start = false;
        /// Its Open button is enabled
        BE_REFLECT_FIELD bool canOpen = false;
        /// Its Delete button is enabled: the scene is neither the only one nor one a run of the game starts at
        BE_REFLECT_FIELD bool canDelete = false;
        /// What the table shows of the scene: "Open", "Start" and, on the open one with unsaved changes, "unsaved"; empty for none
        BE_REFLECT_FIELD String mark;
    };

    /**
     * @brief What `ScenesPanel.xml` binds to
     *
     * The name and template fields write `newName` and `templateRef`, the dropdown writes `openRequest` false; every other field is the model's.
     */
    struct ScenesView {
        BE_CLASS(ScenesView)

        BE_REFLECT_FIELD Vector<SceneRow> rows;
        /// At least one scene is loaded
        BE_REFLECT_FIELD bool hasRows = false;
        /// The text of the scene button: the open scene's name, with ` *` while it has unsaved changes; "No scene" without an open one. Empty in a paged layout,
        /// whose bar has room for the icon alone
        BE_REFLECT_FIELD String label;
        /// The list opens at the next draw of the bar
        BE_REFLECT_FIELD bool openRequest = false;
        /// The play session blocks the Save, so no scene is switched, made or deleted
        BE_REFLECT_FIELD bool playing = false;
        /// The name of the scene Create makes
        BE_REFLECT_FIELD String newName;
        BE_REFLECT_FIELD bool canCreate = false;
        /// The node file the new scene starts with (a `ref` such as `nodes/Hud`); empty for none. Cleared after a created scene
        BE_REFLECT_FIELD String templateRef;
        /// Why the template cannot be used
        BE_REFLECT_FIELD String templateError;
        BE_REFLECT_FIELD bool hasTemplateError = false;
        /// Why the last Create, Open or Delete did nothing
        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD bool hasError = false;
        /// The `open` of the question about the unsaved changes of the scene being left, and its text
        BE_REFLECT_FIELD bool confirmOpen = false;
        BE_REFLECT_FIELD String confirmText;
        /// The `open` of the question before a scene is deleted, and its text
        BE_REFLECT_FIELD bool deleteOpen = false;
        BE_REFLECT_FIELD String deleteText;
        /// The `startScene` of the open project's manifest; empty without a project
        BE_REFLECT_FIELD String startScene;
    };

    /**
     * @brief The model of the scene switcher (`ScenesPanel.xml`, a `Bar` drawn in the top bar): names the open scene, lists the loaded ones, makes, opens and deletes one, with no ImGui
     *
     * The switch goes through `SceneManager::SetActiveScene`, which the Scene Editor follows by itself (its selection and edit history belong to one scene). The scene the
     * switch is for is kept by name, never by pointer: the question may stay open over frames, and a Discard makes the nodes of the scene being left anew.
     *
     * - **New** checks the name (`ValidateSceneName`) and the template (`ValidateSceneTemplate`: an error is the line `templateError` and no scene), makes an empty scene, adds it, activates it,
     *   instances the template node file in it (top level, where the file puts it, no step of the history) and **saves it at once** through the Scene Editor
     *   (`ISceneEditorHost::SaveActiveScene`), so it is in `SceneConfig.xml` and in the list of the control API. When the placement or the save fails the scene is removed again and the previous one
     * is active again.
     * - **Open** of a scene with unsaved changes (`SceneInspectedNode::dirty`) opens a question first: Save writes the scene and switches only when that worked, Discard puts it back to what the file
     *   says (`ReloadSceneFromConfig`) and switches, Cancel only closes it. New asks the same before it makes the scene.
     * - **Delete** always asks, and there is no undo. The answer takes the `<scene>` out of `SceneConfig.xml` (`RemoveSceneFromConfig`) and only then the scene out of the loaded ones: a failed
     *   write changes nothing. For the open scene another one is shown first (the one the game starts at when it is loaded) and the edit history is cleared, so its unsaved mark does not follow.
     *   Refused for the only scene and for the one a run of the game starts at: the `startScene` of the project's manifest, without a project the scene of every registered game. Bindings and
     *   scripts that name the deleted scene are not rewritten.
     * - **Refused** with a toast and the error line, and no change: while the play session blocks the Save (the scenes hold what a game did), in remote mode (the local scenes are not edited) and
     *   without a Scene Editor.
     *
     * Commands (`EditorCommandIds`; a bar is always open, so none needs the list): `view.scenes` opens the list (not while a question waits, which it would close),
     * `scene.listOpened` (the list's `openCommand`: the rows are made again), `scene.new` (the argument is the name; without one the field `newName`), `scene.open` (the argument is the name),
     * `scene.openSave`, `scene.openDiscard` and `scene.openCancel` (also the popup's `closeCommand`), `scene.delete` (the argument is the name), `scene.deleteConfirm` and `scene.deleteCancel` (also
     * its popup's `closeCommand`). One question is open at a time; the widget going away cancels it.
     */
    class ScenesPanelModel : public IPanelModel {
        BE_CLASS(ScenesPanelModel)
    public:
        /// Puts the scene of the name back to what the file says; `ReloadSceneFromConfig` unless a test says otherwise
        using SceneReloader = MoveOnlyFunction<bool(SceneManager& scenes, PoolString name)>;
        /// Takes the scene of the name out of the file, or says why not; `RemoveSceneFromConfig` unless a test says otherwise
        using SceneRemover = MoveOnlyFunction<std::expected<void, StringView>(StringView name)>;

        ScenesPanelModel();

        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        void SetReloader(SceneReloader reloader) {
            _reloader = std::move(reloader);
        }

        void SetRemover(SceneRemover remover) {
            _remover = std::move(remover);
        }

        /// The template and the project's folder are read through @p fileSystem in place of the program's, for a test whose files lie elsewhere; it outlives the model
        void SetFileSystem(const FileSystem& fileSystem) {
            _fileSystem = &fileSystem;
        }

        [[nodiscard]] const ScenesView& GetView() const {
            return _view;
        }
        [[nodiscard]] ScenesView& GetView() {
            return _view;
        }

    private:
        /// What waits for the answer to the question
        struct Pending {
            bool isNew = false;
            PoolString name;
        };

        void RequestList();
        void RequestNew(StringView argument);
        void RequestOpen(StringView argument);
        /// Asks the question when the active scene has unsaved changes, else does @p request at once
        void Begin(const Pending& request);
        void Carry(const Pending& request);
        void AnswerSave();
        void AnswerDiscard();
        void CancelQuestion();
        void RequestDelete(StringView argument);
        void AnswerDelete();
        void CancelDelete();
        /// The scene of the name when it may be deleted now; else null, and says why
        [[nodiscard]] Scene* CheckDelete(StringView name);
        /// Reads what a run of the game starts at into `_startScenes` and the view's `startScene`
        void ReadStartScenes();
        /// The scene to show in place of the open one, which is @p deleted
        [[nodiscard]] PoolString FindSceneToShow(PoolString deleted) const;
        /// Forgets what the last refusal said
        void ClearError();
        /// Whether the editor may switch scenes now; else says why (toast and error line)
        [[nodiscard]] bool CanSwitch();
        void CreateAndOpen(PoolString name);
        /// The template of the field: empty for none, or why it cannot be used (the line `templateError`, a toast)
        [[nodiscard]] std::expected<PoolString, String> CheckTemplate();
        /// Reads the node files of the file system the model was given, else the program's images of them
        [[nodiscard]] NodeFileLoader MakeNodeFileLoader() const;
        void Fail(StringView text);
        void RebuildRows();
        [[nodiscard]] bool RowsAreStale() const;
        /// Writes the marks of the rows and the button's text from the active scene, `_unsaved` and `_iconOnly`
        void RefreshMarks();
        /// Whether the open scene has unsaved changes; never in remote mode, where the Scene Editor answers for the attached program's
        [[nodiscard]] static bool IsOpenSceneUnsaved();

        ScenesView _view;
        Optional<Pending> _pending;
        /// The scene the delete question is about
        Optional<PoolString> _pendingDelete;
        SceneReloader _reloader;
        SceneRemover _remover;
        /// The start scenes of ReadStartScenes(), the selected game's first
        Vector<PoolString> _startScenes;
        /// Deleted scenes, let go on the second Update() of this model after the delete (`kRemovedHoldUpdates`): the Scene Editor keeps raw pointers
        /// into the open scene until its own next Update
        Vector<IntrusivePtr<Scene>> _removed;
        /// Updates of this model since the last delete
        uint32_t _updatesSinceDelete = 0;
        const FileSystem* _fileSystem = nullptr;
        /// The scenes and the active one the rows were made for, to make them again only when one moved
        Vector<const Scene*> _rowScenes;
        const Scene* _rowActive = nullptr;
        bool _rowsForced = true;
        /// What the marks and the button's text were written with
        bool _unsaved = false;
        bool _iconOnly = false;
    };

}  // namespace BECore
