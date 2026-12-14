#include "NewGamePanelModel.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/Application/RunMode.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Utils/ToolProcess.h>
#include <Events/ApplicationEvents.h>
#include <Generated/NewGamePanelModel.gen.hpp>
#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    namespace {

        constexpr StringView kDefaultName = "My Game";
        /// Below the person's documents: where new projects are suggested
        constexpr StringView kProjectsFolderName = "Bagi";
        /// What a file system of some platform refuses in the name of a folder
        constexpr StringView kNotInFolderNames = "/\\:*?\"<>|";

        StringView Trimmed(StringView text) {
            const size_t first = text.find_first_not_of(' ');
            if (first == StringView::npos) {
                return {};
            }
            return text.substr(first, text.find_last_not_of(' ') - first + 1);
        }

        /// The name of a game as the name of a folder; empty when nothing of it can be one
        String FolderNameOf(StringView name) {
            String result(Trimmed(name));
            for (char& symbol : result) {
                if (static_cast<uint8_t>(symbol) < 0x20 || symbol == 0x7F || kNotInFolderNames.find(symbol) != StringView::npos) {
                    symbol = '-';
                }
            }
            // A leading dot hides a folder, and Windows drops a trailing one
            const size_t first = result.find_first_not_of('.');
            if (first == String::npos) {
                return {};
            }
            return result.substr(first, result.find_last_not_of('.') - first + 1);
        }

        bool IsEmptyFolder(StringView folder) {
            bool empty = true;
            const auto walked = WalkDirectory(folder, WalkMode::Folder, [&empty](StringView, FileKind) {
                empty = false;
                return false;
            });
            return walked.has_value() && empty;
        }

        Path DocumentsProjectsFolder() {
            const char* documents = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
            if (documents == nullptr) {
                documents = SDL_GetUserFolder(SDL_FOLDER_HOME);
            }
            return documents != nullptr ? Path(StringView(documents)) / kProjectsFolderName : Path();
        }

        void SDLCALL OnFolderChosen(void* userdata, const char* const* files, int /*filter*/) {
            const UniquePtr<NewGamePanelModel::FolderSink> done(static_cast<NewGamePanelModel::FolderSink*>(userdata));
            if (files == nullptr) {
                (*done)(std::unexpected(String(SDL_GetError())));
                return;
            }
            Optional<String> chosen;
            if (files[0] != nullptr) {
                chosen = String(files[0]);
            }
            (*done)(std::move(chosen));
        }

        void PickWithSystem(StringView start, NewGamePanelModel::FolderSink done) {
            const String location(start);
            // The dialog owns the sink until it answers, which it does exactly once
            NewGamePanelModel::FolderSink* sink = MakeUnique<NewGamePanelModel::FolderSink>(std::move(done)).release();
            SDL_ShowOpenFolderDialog(&OnFolderChosen, sink, nullptr, location.empty() ? nullptr : location.c_str(), false);
        }

    }  // namespace

    void FolderMailbox::Put(FolderAnswer answer) {
        const LockGuard lock(_mutex);
        _answer = std::move(answer);
    }

    Optional<FolderAnswer> FolderMailbox::Take() {
        const LockGuard lock(_mutex);
        Optional<FolderAnswer> answer = std::move(_answer);
        _answer.reset();
        return answer;
    }

    NewGamePanelModel::NewGamePanelModel() : _folderPicker(&PickWithSystem), _launcher(&StartDetachedProgram), _mailbox(New<FolderMailbox>()), _openMailbox(New<FolderMailbox>()) {}

    TypedRef NewGamePanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void NewGamePanelModel::Update() {
        if (const Optional<FolderAnswer> chosen = _openMailbox->Take()) {
            TakeProject(*chosen);
        }
        const Optional<FolderAnswer> answer = _mailbox->Take();
        if (!_view.open) {
            return;
        }
        if (answer) {
            if (!*answer) {
                ShowError(Format("No folder dialog: {}", answer->error()));
            } else if (**answer) {
                TakeFolder(***answer);
            }
        }
        Sync();
    }

    bool NewGamePanelModel::RunCommand(StringView id, StringView /*argument*/) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kProjectNew)) {
            Open();
        } else if (is(EditorCommandIds::kProjectNewCreate)) {
            Create();
        } else if (is(EditorCommandIds::kProjectNewChooseFolder)) {
            ChooseFolder();
        } else if (is(EditorCommandIds::kProjectNewCancel)) {
            _view.open = false;
        } else if (is(EditorCommandIds::kProjectOpen)) {
            ChooseProject();
        } else if (is(EditorCommandIds::kProjectOpenClose)) {
            _view.openFailed = false;
        } else {
            return false;
        }
        return true;
    }

    void NewGamePanelModel::Open() {
        if (_view.open) {
            return;
        }
        _templates.clear();
        for (const Path& folder : ProjectTemplateFolders(Files())) {
            for (ProjectTemplate& found : ListProjectTemplates(folder)) {
                const auto same = std::find_if(_templates.begin(), _templates.end(), [&found](const ProjectTemplate& kept) { return kept.id == found.id; });
                if (same != _templates.end()) {
                    *same = std::move(found);
                } else {
                    _templates.push_back(std::move(found));
                }
            }
        }
        std::sort(_templates.begin(), _templates.end(), [](const ProjectTemplate& a, const ProjectTemplate& b) { return a.id.ToStringView() < b.id.ToStringView(); });

        _view.templates.clear();
        for (const ProjectTemplate& entry : _templates) {
            NewGameTemplateRow row;
            row.name = entry.name;
            _view.templates.push_back(std::move(row));
        }
        _view.templateIndex = 0;
        _view.name = String(kDefaultName);
        _view.error.clear();
        _view.hasError = false;
        _view.open = true;
        _describedIndex = -1;
        _baseFolder = ProjectsFolder();
        // What a dialog of an earlier opening answered late is not about this one
        static_cast<void>(_mailbox->Take());
        SuggestFolder();
        Sync();
    }

    void NewGamePanelModel::Create() {
        if (!_view.open) {
            return;
        }
        Sync();
        _view.error.clear();
        _view.hasError = false;
        if (_view.templateIndex < 0 || static_cast<size_t>(_view.templateIndex) >= _templates.size()) {
            ShowError("This program has no template to copy");
            return;
        }
        const Path folder(Trimmed(_view.folder));
        // A relative path would start at the working folder, which the person does not see
        if (!folder.IsAbsolute()) {
            ShowError("Give the full path of the folder, or choose one");
            return;
        }
        const StringView name = Trimmed(_view.name);
        if (const auto made = CreateProjectFromTemplate(_templates[static_cast<size_t>(_view.templateIndex)].folder, folder, name); !made) {
            ShowError(made.error());
            return;
        }
        if (!_view.openAfter) {
            EditorToastEvent::Emit(ToastLevel::Success, Format("Made '{}' in {}", name, folder.View()));
        } else if (const auto opened = OpenProject(folder.View()); !opened) {
            ShowError(Format("The project is made in '{}', but it could not be opened: {}", folder.View(), opened.error()));
            return;
        }
        _view.open = false;
    }

    std::expected<void, String> NewGamePanelModel::OpenProject(StringView folder) {
        const CommandLine& commandLine = _commandLine != nullptr ? *_commandLine : CoreManager::GetCommandLine();
        const auto program = ResolveExportExecutable(commandLine.GetProgramPath());
        if (!program) {
            return std::unexpected(Format("the file of this program is not found, start it with {}={}", kProjectFlag, folder));
        }
        Vector<String> arguments;
        arguments.emplace_back(*program);
        arguments.emplace_back(RunModeArguments::kEditor);
        arguments.emplace_back(Format("{}={}", kProjectFlag, folder));
        if (auto launched = _launcher({arguments.data(), arguments.size()}); !launched) {
            return launched;
        }
        if (Files().GetProjectFolder().Empty()) {
            ApplicationEvents::QuitEvent::Emit();
        }
        return {};
    }

    void NewGamePanelModel::ChooseFolder() {
        if (!_view.open) {
            return;
        }
        _view.error.clear();
        _view.hasError = false;
        PickFolder(_baseFolder, _mailbox);
    }

    void NewGamePanelModel::ChooseProject() {
        _view.openFailed = false;
        const Path& open = Files().GetProjectFolder();
        PickFolder(open.Empty() ? ProjectsFolder() : open.Parent(), _openMailbox);
    }

    void NewGamePanelModel::TakeProject(const FolderAnswer& answer) {
        if (!answer) {
            ShowOpenError(Format("No folder dialog: {}", answer.error()));
            return;
        }
        if (!*answer) {
            return;
        }
        const Path folder(**answer);
        if (const auto opens = CheckProjectOpens(Files(), folder); !opens) {
            ShowOpenError(opens.error());
        } else if (const auto opened = OpenProject(folder.View()); !opened) {
            ShowOpenError(Format("'{}' could not be opened: {}", folder.View(), opened.error()));
        }
    }

    void NewGamePanelModel::PickFolder(const Path& start, const IntrusivePtr<FolderMailbox>& mailbox) {
        // The folder of the suggestions is not there before the first project is made
        const Path existing = GetFileInfo(start.View()) ? start : start.Parent();
        _folderPicker(existing.View(), [mailbox](FolderAnswer answer) { mailbox->Put(std::move(answer)); });
    }

    Path NewGamePanelModel::ProjectsFolder() const {
        return _projectsFolder.Empty() ? DocumentsProjectsFolder() : _projectsFolder;
    }

    void NewGamePanelModel::TakeFolder(StringView chosen) {
        if (IsEmptyFolder(chosen)) {
            _view.folder = String(chosen);
            _suggested.clear();
        } else {
            _baseFolder = Path(chosen);
            SuggestFolder();
        }
    }

    void NewGamePanelModel::Sync() {
        if (_view.name != _suggestedFor) {
            if (_view.folder == _suggested) {
                SuggestFolder();
            }
            _suggestedFor = _view.name;
        }
        if (_view.templateIndex != _describedIndex) {
            _describedIndex = _view.templateIndex;
            const bool known = _describedIndex >= 0 && static_cast<size_t>(_describedIndex) < _templates.size();
            _view.description = known ? _templates[static_cast<size_t>(_describedIndex)].description : String();
        }
        _view.canCreate = !_templates.empty() && !Trimmed(_view.name).empty() && !Trimmed(_view.folder).empty();
    }

    void NewGamePanelModel::SuggestFolder() {
        const String folderName = FolderNameOf(_view.name);
        _suggested = folderName.empty() || _baseFolder.Empty() ? String() : String((_baseFolder / folderName).View());
        _suggestedFor = _view.name;
        _view.folder = _suggested;
    }

    void NewGamePanelModel::ShowError(String error) {
        _view.error = std::move(error);
        _view.hasError = true;
    }

    void NewGamePanelModel::ShowOpenError(String error) {
        _view.openError = std::move(error);
        _view.openFailed = true;
    }

    const FileSystem& NewGamePanelModel::Files() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
    }

}  // namespace BECore
