#pragma once

#include <BECore/File/Path.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/Artifacts/ArtifactList.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/Projects/ProjectFetch.h>
#include <Widgets/Projects/ProjectSend.h>

namespace BECore {

    class FileSystem;

    /// What the dialog of a send binds to
    struct SendProjectPanelView {
        BE_CLASS(SendProjectPanelView)

        /// The `open` of the popup
        BE_REFLECT_FIELD bool open = false;
        /// There is a project to send; false in an editor with none
        BE_REFLECT_FIELD bool hasProject = false;
        BE_REFLECT_FIELD bool noProject = true;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String folder;
        /// The unsaved documents of the project, when it is the open one, and that only saved files go
        BE_REFLECT_FIELD String unsaved;
        BE_REFLECT_FIELD String note;
        /// The artifacts hold a version this folder may not come from
        BE_REFLECT_FIELD String warning;
        BE_REFLECT_FIELD bool busy = false;
        BE_REFLECT_FIELD bool canSend = false;
        BE_REFLECT_FIELD float progress = 0.0f;
        /// The stage of the send, how it failed, or why none started
        BE_REFLECT_FIELD String status;
        /// Names the build the last send ended with
        BE_REFLECT_FIELD String sent;
    };

    /**
     * @brief The model of the dialog that sends a project folder to the artifacts: File > Send project to artifacts...
     *
     * Its commands (`EditorCommandIds`) are `project.send` with a folder, or none for the open project, `project.send.start`,
     * `project.send.cancel` and `project.send.close`. A send outlives the dialog and ends by `.cancel` or with the editor; one runs at a
     * time, and `project.send` during it only brings its dialog back.
     */
    class SendProjectPanelModel : public IPanelModel {
        BE_CLASS(SendProjectPanelModel)
    public:
        /// The ids of the unsaved documents of the editor
        using UnsavedDocuments = MoveOnlyFunction<Vector<String>()>;

        SendProjectPanelModel();

        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        /// Runs `bagi-ci` through @p list and @p send instead of the real program; before the first use
        void SetRunners(UniquePtr<IBagiCiRunner> list, UniquePtr<IBagiCiRunner> send) {
            _list = ArtifactList(std::move(list));
            _sendRunner = std::move(send);
        }

        /// Keeps the list in @p userDirectory and takes @p projectsFolder for `Bagi` of the documents
        void SetLibrary(const Path& userDirectory, const Path& projectsFolder) {
            _library = ProjectLibrary(userDirectory, projectsFolder);
        }

        /// Where the files of a project are read; before the first send
        void SetFingerprintThread(FingerprintThread thread) {
            _fingerprintThread = thread;
        }

        /// Looks for the open project in @p fileSystem instead of CoreManager's; it must outlive the model
        void SetFileSystem(const FileSystem& fileSystem) {
            _fileSystem = &fileSystem;
        }

        /// Asks @p unsaved instead of CoreManager's editor documents
        void SetUnsavedDocuments(UnsavedDocuments unsaved) {
            _unsaved = std::move(unsaved);
        }

        [[nodiscard]] const SendProjectPanelView& GetView() const {
            return _view;
        }

    private:
        void Open(StringView folder);
        /// Shows @p folder as the one to send
        void Show(const Path& folder);
        void Start();
        void PollSend();
        void PollBuilds();
        /// Says what the kept list of artifacts holds against the shown folder
        void ShowWarning();
        [[nodiscard]] ProjectSend& Sender();
        [[nodiscard]] ProjectLibrary& Library();
        [[nodiscard]] const FileSystem& Files() const;

        SendProjectPanelView _view;
        /// Made at the first use: the user folder of the editor is asked for only then
        Optional<ProjectLibrary> _library;
        ArtifactList _list;
        /// Until the first send, which hands it to `_send`
        UniquePtr<IBagiCiRunner> _sendRunner;
        UniquePtr<ProjectSend> _send;
        UnsavedDocuments _unsaved;
        /// The last list the program gave, one build per project
        Vector<BagiCiBuild> _builds;
        /// The folder the dialog is about; empty without one
        Path _folder;
        const FileSystem* _fileSystem = nullptr;
        /// The percent `status` says
        int _shownPercent = -1;
        FingerprintThread _fingerprintThread = FingerprintThread::Background;
        bool _packing = true;
        /// The send ended while the dialog was closed, so the next opening still says how
        bool _unseen = false;
    };

}  // namespace BECore
