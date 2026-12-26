#include "ProjectsPanelModel.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Utils/ToolProcess.h>
#include <Generated/ProjectsPanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/Projects/ProjectFolders.h>

namespace BECore {

    namespace {

        constexpr StringView kOpenMark = "open now";

        /// Over the models of a run: a switch of the run mode makes a new one, which does not bring the dialog back
        bool& StartOffered() {
            static bool offered = false;
            return offered;
        }

        StringView WithoutTrailingSlash(StringView path) {
            while (path.size() > 1 && path.ends_with('/')) {
                path.remove_suffix(1);
            }
            return path;
        }

    }  // namespace

    ProjectsPanelModel::ProjectsPanelModel() : _launcher(&StartDetachedProgram) {}

    TypedRef ProjectsPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ProjectsPanelModel::ResetStartForTests() {
        StartOffered() = false;
    }

    void ProjectsPanelModel::Update() {
        if (!_started) {
            _started = true;
            Start();
        }
    }

    bool ProjectsPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kProjectLists) || (is(EditorCommandIds::kProjectOpen) && argument.empty())) {
            Open();
        } else if (is(EditorCommandIds::kProjectListsClose) || is(EditorCommandIds::kProjectListsFolder)) {
            _view.open = false;
        } else if (is(EditorCommandIds::kProjectListsOpenLocal)) {
            OpenLocal(argument);
        } else {
            return false;
        }
        return true;
    }

    void ProjectsPanelModel::Start() {
        const Path& project = Files().GetProjectFolder();
        if (!project.Empty()) {
            if (const auto recorded = Library().RecordOpened(project); !recorded) {
                LOG_WARNING("Projects: '{}' is not kept in the list: {}", project.View(), recorded.error());
            }
        }
        if (StartOffered()) {
            return;
        }
        StartOffered() = true;
        if (project.Empty() && !IsUnattended() && IsEditorCommandAvailable(PoolString(EditorCommandIds::kProjectLists).ToStringView())) {
            Open();
        }
    }

    void ProjectsPanelModel::Open() {
        _view.error.clear();
        _view.hasError = false;
        _view.open = true;
        ListLocal();
    }

    void ProjectsPanelModel::ListLocal() {
        const StringView open = WithoutTrailingSlash(Files().GetProjectFolder().View());
        _view.local.clear();
        for (const LibraryProject& project : Library().List()) {
            LocalProjectRow& row = _view.local.emplace_back();
            row.name = project.name;
            row.folder = String(project.folder.View());
            if (!open.empty() && WithoutTrailingSlash(project.folder.View()) == open) {
                row.mark = String(kOpenMark);
                row.style = PanelTextStyle::Success;
                row.canOpen = false;
            }
        }
        _view.noLocal = _view.local.empty();
    }

    void ProjectsPanelModel::OpenLocal(StringView folder) {
        if (!_view.open || folder.empty()) {
            return;
        }
        _view.error.clear();
        _view.hasError = false;
        if (const auto opens = CheckProjectOpens(Files(), Path(folder)); !opens) {
            ShowError(opens.error());
        } else if (const auto opened = OpenInNewProgram(folder, _commandLine != nullptr ? *_commandLine : CoreManager::GetCommandLine(), Files(), _launcher); !opened) {
            ShowError(Format("'{}' could not be opened: {}", folder, opened.error()));
        } else {
            _view.open = false;
        }
    }

    ProjectLibrary& ProjectsPanelModel::Library() {
        if (!_library) {
            // With no window there is no editor of a person, so their own folder is left alone
            const bool windowed = CoreManager::IsInstanceCreated() && CoreManager::GetMainWindow();
            _library = ProjectLibrary(windowed ? EditorUserDirectory() : Path(), DocumentsProjectsFolder());
        }
        return *_library;
    }

    bool ProjectsPanelModel::IsUnattended() const {
        if (_unattended) {
            return *_unattended;
        }
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        return !window || window->IsUnattended();
    }

    const FileSystem& ProjectsPanelModel::Files() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
    }

    void ProjectsPanelModel::ShowError(String error) {
        _view.error = std::move(error);
        _view.hasError = true;
    }

}  // namespace BECore
