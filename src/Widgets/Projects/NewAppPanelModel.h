#pragma once

#include <BECore/File/Path.h>
#include <BECore/FileSystem/ProjectTemplates.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class CommandLine;
    class FileSystem;

    /// What a folder dialog answered: the folder, nothing when the person closed it, or why there is no dialog
    using FolderAnswer = std::expected<Optional<String>, String>;

    /// Where the answer of a folder dialog waits for the main thread; the dialog holds it too, so it may answer after the model is gone
    class FolderMailbox : public RefCountedAtomic {
    public:
        /// Any thread
        void Put(FolderAnswer answer);
        /// The answer that arrived since the last call
        [[nodiscard]] Optional<FolderAnswer> Take();

    private:
        Mutex _mutex{BE_LOCK_SITE("New app folder dialog")};
        Optional<FolderAnswer> _answer;
    };

    /// A template, as the combo of the dialog lists it
    struct NewAppTemplateRow {
        BE_CLASS(NewAppTemplateRow)

        BE_REFLECT_FIELD String name;
    };

    /**
     * @brief What the "New app" dialog binds to
     *
     * `templateIndex`, `name`, `folder` and `openAfter` are written by the controls; the rest is the model's.
     */
    struct NewAppPanelView {
        BE_CLASS(NewAppPanelView)

        /// The `open` of the popup
        BE_REFLECT_FIELD bool open = false;
        BE_REFLECT_FIELD Vector<NewAppTemplateRow> templates;
        BE_REFLECT_FIELD int32_t templateIndex = 0;
        /// Of the chosen template
        BE_REFLECT_FIELD String description;
        BE_REFLECT_FIELD String name;
        /// Where the project goes; follows the name until the person writes another
        BE_REFLECT_FIELD String folder;
        BE_REFLECT_FIELD bool openAfter = true;
        BE_REFLECT_FIELD bool canCreate = false;
        /// Why the last Create or Choose did nothing
        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD bool hasError = false;
        /// The `open` of the popup that says why File > Open project... did nothing, and its text
        BE_REFLECT_FIELD bool openFailed = false;
        BE_REFLECT_FIELD String openError;
    };

    /**
     * @brief The model of the "New app" dialog and of File > Open project...: makes a project from a template or takes an existing folder and
     * opens it, with no ImGui
     *
     * The templates are those of ProjectTemplateFolders(), listed at each opening; of two with one id the higher content root's one is taken.
     * The project folder is set before the application starts, so opening takes another process. With no argument, which is a person's click, a
     * second program starts with `--editor --project=<folder>` and this one quits only when it had no project open, and then as a person's quit
     * (`AppLifecycle::RequestQuit`, which the editor holds back to ask about unsaved changes), so no unsaved work is lost.
     * A command with an argument is an agent's, whose MCP client reaches this editor alone: it asks the application to replace the editor
     * (`ApplicationEvents::EndEditorRequestEvent`) instead, and `editor_command` refuses that over unsaved edits.
     *
     * Commands (`EditorCommandIds`): `project.new` opens the dialog, `project.new.create` (argument: `ProjectCreateArgs`),
     * `project.new.chooseFolder` (argument: the folder, else the system dialog) and `project.new.cancel` (also the popup's `closeCommand`) act
     * on an open one. `project.open` takes the folder of a project as argument or asks for one, and `project.open.close` closes the popup of
     * its refusal.
     */
    class NewAppPanelModel : public IPanelModel {
        BE_CLASS(NewAppPanelModel)
    public:
        /// Takes the answer of a folder dialog; called once, on any thread
        using FolderSink = MoveOnlyFunction<void(FolderAnswer answer)>;
        /// Asks the person for a folder, starting at @p start
        using FolderPicker = MoveOnlyFunction<void(StringView start, FolderSink done)>;
        /// Starts a program that outlives this one; the first argument is its file
        using ProgramLauncher = MoveOnlyFunction<std::expected<void, String>(Span<const String> arguments)>;

        NewAppPanelModel();

        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        void SetFolderPicker(FolderPicker picker) {
            _folderPicker = std::move(picker);
        }

        void SetLauncher(ProgramLauncher launcher) {
            _launcher = std::move(launcher);
        }

        /// Suggests folders below @p folder instead of `Bagi` in the person's documents
        void SetProjectsFolder(const Path& folder) {
            _projectsFolder = folder;
        }

        /// Takes the program to start from @p commandLine instead of CoreManager's; it must outlive the model
        void SetCommandLine(const CommandLine& commandLine) {
            _commandLine = &commandLine;
        }

        /// Looks for templates and an open project in @p fileSystem instead of CoreManager's; it must outlive the model
        void SetFileSystem(const FileSystem& fileSystem) {
            _fileSystem = &fileSystem;
        }

        [[nodiscard]] const NewAppPanelView& GetView() const {
            return _view;
        }
        [[nodiscard]] NewAppPanelView& GetView() {
            return _view;
        }

    private:
        void Open();
        void Create(StringView argument);
        /// Starts this program on the project in @p folder, and quits this one when it has no project
        [[nodiscard]] std::expected<void, String> OpenProject(StringView folder);
        /// Asks the application to restart this editor on @p folder, when CheckProjectOpens() takes it
        [[nodiscard]] std::expected<void, String> ReplaceEditor(const Path& folder);
        void ChooseFolder(StringView argument);
        void ChooseProject();
        /// `project.open` with a folder: replaces the editor, or says why not in the popup of a refusal
        void TakeProjectPath(StringView folder);
        /// Starts the program on the chosen folder when CheckProjectOpens() takes it
        void TakeProject(const FolderAnswer& answer);
        /// Shows the folder dialog at @p start, or at its parent while it is not there
        void PickFolder(const Path& start, const IntrusivePtr<FolderMailbox>& mailbox);
        void ShowOpenError(String error);
        [[nodiscard]] Path ProjectsFolder() const;
        /// An empty folder is the project's; in any other one the project gets a folder of its own, named after the app
        void TakeFolder(StringView chosen);
        /// Makes what follows from the controls: the folder, the description and `canCreate`
        void Sync();
        void SuggestFolder();
        void ShowError(String error);
        [[nodiscard]] const FileSystem& Files() const;

        NewAppPanelView _view;
        Vector<ProjectTemplate> _templates;
        FolderPicker _folderPicker;
        ProgramLauncher _launcher;
        IntrusivePtr<FolderMailbox> _mailbox;
        /// Of File > Open project..., so that neither dialog takes the other's answer
        IntrusivePtr<FolderMailbox> _openMailbox;
        /// Empty: `Bagi` in the documents
        Path _projectsFolder;
        /// The folder a suggestion goes into
        Path _baseFolder;
        /// The folder the model wrote last; `folder` follows the name while it still holds it
        String _suggested;
        /// The name `_suggested` was made from
        String _suggestedFor;
        int32_t _describedIndex = -1;
        const CommandLine* _commandLine = nullptr;
        const FileSystem* _fileSystem = nullptr;
    };

}  // namespace BECore
