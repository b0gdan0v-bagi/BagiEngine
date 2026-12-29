#pragma once

#include <BECore/File/Path.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/EditorLayout/UserFile.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/Projects/Builds/ProjectFetch.h>
#include <Widgets/Projects/ProjectFingerprintJob.h>
#include <Widgets/Projects/ProjectLibrary.h>
#include <Widgets/Projects/ProjectOpen.h>
#include <Widgets/Projects/ProjectSides.h>

namespace BECore {

    class CommandLine;
    class FileSystem;

    /// A project of this computer, as the dialog lists it
    struct LocalProjectRow {
        BE_CLASS(LocalProjectRow)

        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String folder;
        /// Says that this editor has the project open, and where the folder stands against the builds (ProjectSides.h)
        BE_REFLECT_FIELD String mark;
        BE_REFLECT_FIELD PanelTextStyle style = PanelTextStyle::Normal;
        BE_REFLECT_FIELD bool canOpen = true;
        /// The sent project the folder came from or was sent as; empty without a record
        BE_REFLECT_FIELD String project;
        /// The builds hold a newer version and nothing changed here
        BE_REFLECT_FIELD bool canGetNewer = false;
        BE_REFLECT_FIELD bool canSend = false;
    };

    /// The build of one sent project that was sent last
    struct BuildProjectRow {
        BE_CLASS(BuildProjectRow)

        BE_REFLECT_FIELD String project;
        /// UTC, to the minute
        BE_REFLECT_FIELD String madeAt;
        BE_REFLECT_FIELD String machine;
        BE_REFLECT_FIELD String note;
        BE_REFLECT_FIELD String engineVersion;
        /// Says what of the project is on this computer, or that this editor is too old for the version
        BE_REFLECT_FIELD String mark;
        BE_REFLECT_FIELD PanelTextStyle style = PanelTextStyle::Normal;
    };

    /// What the dialog of the projects binds to
    struct ProjectsPanelView {
        BE_CLASS(ProjectsPanelView)

        /// The `open` of the popup
        BE_REFLECT_FIELD bool open = false;
        BE_REFLECT_FIELD Vector<LocalProjectRow> local;
        BE_REFLECT_FIELD bool noLocal = true;
        /// Why the last click did nothing, or why the projects of this computer are not all listed
        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD bool hasError = false;

        BE_REFLECT_FIELD Vector<BuildProjectRow> builds;
        BE_REFLECT_FIELD bool hasBuilds = false;
        /// Why there is no row of the builds, or that they are being read
        BE_REFLECT_FIELD String buildsLine;
        BE_REFLECT_FIELD bool hasBuildsLine = false;

        /// A project is downloading, or waits for the list that names it
        BE_REFLECT_FIELD bool busy = false;
        BE_REFLECT_FIELD float progress = 0.0f;
        /// The progress of a download, how it ended, or why none started
        BE_REFLECT_FIELD String status;
        BE_REFLECT_FIELD bool hasStatus = false;
        /// The folder of the project the last download or fetch gave
        BE_REFLECT_FIELD String ready;
        BE_REFLECT_FIELD bool hasReady = false;
    };

    /**
     * @brief The model of the dialog of the projects: File > Open project... and what an editor with no project starts with
     *
     * The lists are read when the dialog opens and at a refresh, never per frame. The files of the folders with a record are read off the main thread when the
     * dialog opens and after a fetch, and only while it is open. `project.lists.openBuild` is a person's click and opens what it fetched; `project.fetch` opens
     * nothing and also works on a closed dialog. Either waits for a list that is being read, and reads one first where the kept list does not name the project.
     *
     * Commands: `EditorCommandIds::kProjectOpen`, `kProjectLists*` and `kProjectFetch` (CLAUDE.md here).
     */
    class ProjectsPanelModel : public IPanelModel {
        BE_CLASS(ProjectsPanelModel)
    public:
        ProjectsPanelModel();
        /// One last try of a row that `RetryRecord` still has to write
        ~ProjectsPanelModel() override;

        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        /// Records the open project again, once due, where the list of projects did not take it; `Update` calls it
        void RetryRecord(UserFileRetry::Clock::time_point now = UserFileRetry::Clock::now());

        void SetLauncher(ProgramLauncher launcher) {
            _launcher = std::move(launcher);
        }

        /// Keeps the list in @p userDirectory and takes @p projectsFolder for `Bagi` of the documents
        void SetLibrary(const Path& userDirectory, const Path& projectsFolder) {
            _library = ProjectLibrary(userDirectory, projectsFolder);
        }

        /// Runs `bagi-ci` through @p list and @p fetch instead of the real program; before the first use
        void SetRunners(UniquePtr<IBagiCiRunner> list, UniquePtr<IBagiCiRunner> fetch) {
            _listRunner = std::move(list);
            _fetchRunner = std::move(fetch);
        }

        /// Where the files of the projects are read; before the first use
        void SetFingerprintThread(FingerprintThread thread) {
            _fingerprintThread = thread;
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
        /// One project of the last reading of the library, and what is known of its files
        struct LocalProject {
            LibraryProject project;
            ProjectEdits edits = ProjectEdits::Unknown;
            bool checking = false;
        };

        /// Once per model: records the open project, or opens the dialog where none is
        void Start();
        void Record(UserFileRetry::Clock::time_point now);
        void Open();
        void CloseDialog();
        /// Reads the library, keeping what is known of the files of a folder whose record stayed
        void ReadLocal();
        /// Starts reading the files of the folders that have a record
        void CheckLocal();
        void PollCheck();
        void DropCheck();
        /// Both lists, from what is known now
        void ShowSides();
        void ShowLocal();
        void OpenLocal(StringView folder);
        /// Opens the project of @p folder in a second program, or says why not
        void OpenInProgram(StringView folder);
        /// Asks the program for the sent projects, unless it is asked already
        void ReadBuilds();
        void PollBuilds();
        /// Ends a list nobody waits for
        void DropBuilds();
        void ShowBuilds();
        /// Marks the rows of the builds by the projects of this computer
        void MarkBuilds();
        [[nodiscard]] const BagiCiBuild* FindLatest(StringView project) const;
        /// The one path of both fetches: @p opens is a person's click
        void Fetch(StringView project, bool opens);
        void StartFetch(StringView project);
        void PollFetch();
        void FinishFetch(const std::expected<Path, String>& fetched);
        void Cancel();
        [[nodiscard]] ProjectFetch& Fetcher();
        void SetBuildsLine(String line);
        void SetStatus(String status);
        [[nodiscard]] ProjectLibrary& Library();
        [[nodiscard]] bool IsUnattended() const;
        [[nodiscard]] const FileSystem& Files() const;
        void ShowError(String error);

        ProjectsPanelView _view;
        ProgramLauncher _launcher;
        /// Made at the first use: the user folder of the editor is asked for only then
        Optional<ProjectLibrary> _library;
        /// The open project, to record it again while `_retry` is pending
        Path _openProject;
        UserFileRetry _retry;
        UniquePtr<IBagiCiRunner> _listRunner;
        /// Until the first fetch, which hands it to `_fetch`
        UniquePtr<IBagiCiRunner> _fetchRunner;
        UniquePtr<ProjectFetch> _fetch;
        Vector<LocalProject> _local;
        /// Made at the first use, when the thread it reads on is known
        UniquePtr<ProjectFingerprintJob> _check;
        /// The last list the program gave, one build per project
        Vector<BagiCiBuild> _builds;
        /// The project of `project.fetch` that waits for the list
        Optional<String> _waiting;
        /// The project the running download brings
        String _fetching;
        /// The percent `status` says
        int _shownPercent = -1;
        FingerprintThread _fingerprintThread = FingerprintThread::Background;
        bool _waitingOpens = false;
        /// The running list was cancelled, so its end says nothing about the builds
        bool _listDropped = false;
        bool _opens = false;
        Optional<bool> _unattended;
        const CommandLine* _commandLine = nullptr;
        const FileSystem* _fileSystem = nullptr;
        bool _started = false;
    };

}  // namespace BECore
