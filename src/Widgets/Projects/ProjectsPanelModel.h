#pragma once

#include <BECore/File/Path.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/Projects/ProjectLibrary.h>
#include <Widgets/Projects/ProjectOpen.h>

namespace BECore {

    class CommandLine;
    class FileSystem;

    /// A project of this computer, as the dialog lists it
    struct LocalProjectRow {
        BE_CLASS(LocalProjectRow)

        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String folder;
        /// Says that this editor has the project open
        BE_REFLECT_FIELD String mark;
        BE_REFLECT_FIELD PanelTextStyle style = PanelTextStyle::Normal;
        BE_REFLECT_FIELD bool canOpen = true;
    };

    /// What the dialog of the projects binds to
    struct ProjectsPanelView {
        BE_CLASS(ProjectsPanelView)

        /// The `open` of the popup
        BE_REFLECT_FIELD bool open = false;
        BE_REFLECT_FIELD Vector<LocalProjectRow> local;
        BE_REFLECT_FIELD bool noLocal = true;
        /// Why the last click did nothing
        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD bool hasError = false;
    };

    /**
     * @brief The model of the dialog of the projects: File > Open project... and what an editor with no project starts with
     *
     * Its commands (`EditorCommandIds`) are `project.open` with no argument, `project.lists`, `project.lists.close`,
     * `project.lists.folder` (it only closes the dialog: the system one is NewAppPanelModel's) and `project.lists.openLocal`.
     * The list is read when the dialog opens, never per frame.
     */
    class ProjectsPanelModel : public IPanelModel {
        BE_CLASS(ProjectsPanelModel)
    public:
        ProjectsPanelModel();

        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        void SetLauncher(ProgramLauncher launcher) {
            _launcher = std::move(launcher);
        }

        /// Keeps the list in @p userDirectory and takes @p projectsFolder for `Bagi` of the documents
        void SetLibrary(const Path& userDirectory, const Path& projectsFolder) {
            _library = ProjectLibrary(userDirectory, projectsFolder);
        }

        /// Takes the program to start from @p commandLine instead of CoreManager's; it must outlive the model
        void SetCommandLine(const CommandLine& commandLine) {
            _commandLine = &commandLine;
        }

        /// Looks for the open project in @p fileSystem instead of CoreManager's; it must outlive the model
        void SetFileSystem(const FileSystem& fileSystem) {
            _fileSystem = &fileSystem;
        }

        /// Says whether a person sees the window, instead of CoreManager's one (none: nobody does)
        void SetUnattended(bool unattended) {
            _unattended = unattended;
        }

        /// For tests: the dialog may open by itself again, as at the start of a run
        static void ResetStartForTests();

        [[nodiscard]] const ProjectsPanelView& GetView() const {
            return _view;
        }

    private:
        /// Once per model: records the open project, or opens the dialog where none is
        void Start();
        void Open();
        void ListLocal();
        void OpenLocal(StringView folder);
        [[nodiscard]] ProjectLibrary& Library();
        [[nodiscard]] bool IsUnattended() const;
        [[nodiscard]] const FileSystem& Files() const;
        void ShowError(String error);

        ProjectsPanelView _view;
        ProgramLauncher _launcher;
        /// Made at the first use: the user folder of the editor is asked for only then
        Optional<ProjectLibrary> _library;
        Optional<bool> _unattended;
        const CommandLine* _commandLine = nullptr;
        const FileSystem* _fileSystem = nullptr;
        bool _started = false;
    };

}  // namespace BECore
