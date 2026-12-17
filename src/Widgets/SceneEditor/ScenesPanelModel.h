#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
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
        /// What the table shows of `active` and `start`: "Open", "Start", both or empty
        BE_REFLECT_FIELD String mark;
    };

    /**
     * @brief What `ScenesPanel.xml` binds to
     *
     * The name field writes `newName`; every other field is the model's.
     */
    struct ScenesView {
        BE_CLASS(ScenesView)

        BE_REFLECT_FIELD Vector<SceneRow> rows;
        /// At least one scene is loaded
        BE_REFLECT_FIELD bool hasRows = false;
        /// The name of the scene Create makes
        BE_REFLECT_FIELD String newName;
        BE_REFLECT_FIELD bool canCreate = false;
        /// The node file the new scene starts with (a `ref` such as `nodes/Hud`); empty for none. Cleared after a created scene
        BE_REFLECT_FIELD String templateRef;
        /// Why the template cannot be used
        BE_REFLECT_FIELD String templateError;
        BE_REFLECT_FIELD bool hasTemplateError = false;
        /// Why the last Create or Open did nothing
        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD bool hasError = false;
        /// The `open` of the question about the unsaved changes of the scene being left, and its text
        BE_REFLECT_FIELD bool confirmOpen = false;
        BE_REFLECT_FIELD String confirmText;
        /// The `startScene` of the open project's manifest; empty without a project
        BE_REFLECT_FIELD String startScene;
    };

    /**
     * @brief The model of the Scenes panel: lists the loaded scenes, makes a new one and opens one, with no ImGui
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
     * - **Refused** with a toast and the error line, and no change: while the play session blocks the Save (the scenes hold what a game did), in remote mode (the local scenes are not edited) and
     *   without a Scene Editor.
     *
     * Commands (`EditorCommandIds`, only while the panel is open): `scene.new` (the argument is the name; without one the field `newName`), `scene.open` (the argument is the name),
     * `scene.openSave`, `scene.openDiscard` and `scene.openCancel` (also the popup's `closeCommand`). The panel closing cancels the question.
     */
    class ScenesPanelModel : public IPanelModel {
        BE_CLASS(ScenesPanelModel)
    public:
        /// Puts the scene of the name back to what the file says; `ReloadSceneFromConfig` unless a test says otherwise
        using SceneReloader = MoveOnlyFunction<bool(SceneManager& scenes, PoolString name)>;

        ScenesPanelModel();

        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        void SetReloader(SceneReloader reloader) {
            _reloader = std::move(reloader);
        }

        /// The template is read through @p fileSystem in place of the program's, for a test whose files lie elsewhere; it outlives the model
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

        void RequestNew(StringView argument);
        void RequestOpen(StringView argument);
        /// Asks the question when the active scene has unsaved changes, else does @p request at once
        void Begin(const Pending& request);
        void Carry(const Pending& request);
        void AnswerSave();
        void AnswerDiscard();
        void CancelQuestion();
        /// Whether the editor may switch scenes now; else says why (toast and error line)
        [[nodiscard]] bool CanSwitch();
        void CreateAndOpen(PoolString name);
        /// The template of the field: empty for none, or why it cannot be used (the line `templateError`, a toast)
        [[nodiscard]] std::expected<PoolString, String> CheckTemplate();
        void Fail(StringView text);
        void RebuildRows();
        [[nodiscard]] bool RowsAreStale() const;

        ScenesView _view;
        Optional<Pending> _pending;
        SceneReloader _reloader;
        const FileSystem* _fileSystem = nullptr;
        /// The scenes and the active one the rows were made for, to make them again only when one moved
        Vector<const Scene*> _rowScenes;
        const Scene* _rowActive = nullptr;
        bool _rowsForced = true;
    };

}  // namespace BECore
