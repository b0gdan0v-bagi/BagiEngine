#include "NewAppPanelModel.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/Application/RunMode.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/Utils/ToolProcess.h>
#include <Events/ApplicationEvents.h>
#include <Generated/NewAppPanelModel.gen.hpp>
#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    namespace {

        constexpr StringView kDefaultName = "My App";
        constexpr StringView kNeedsFullPath = "Give the full path of the folder";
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

        /// The name of an app as the name of a folder; empty when nothing of it can be one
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
            const UniquePtr<NewAppPanelModel::FolderSink> done(static_cast<NewAppPanelModel::FolderSink*>(userdata));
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

        void PickWithSystem(StringView start, NewAppPanelModel::FolderSink done) {
            const String location(start);
            // The dialog owns the sink until it answers, which it does exactly once
            NewAppPanelModel::FolderSink* sink = MakeUnique<NewAppPanelModel::FolderSink>(std::move(done)).release();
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

    NewAppPanelModel::NewAppPanelModel() : _folderPicker(&PickWithSystem), _launcher(&StartDetachedProgram), _mailbox(New<FolderMailbox>()), _openMailbox(New<FolderMailbox>()) {}

    TypedRef NewAppPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void NewAppPanelModel::Update() {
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

    bool NewAppPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kProjectNew)) {
            Open();
        } else if (is(EditorCommandIds::kProjectNewCreate)) {
            Create(argument);
        } else if (is(EditorCommandIds::kProjectNewChooseFolder)) {
            ChooseFolder(argument);
        } else if (is(EditorCommandIds::kProjectNewCancel)) {
            _view.open = false;
        } else if (is(EditorCommandIds::kProjectOpen)) {
            if (argument.empty()) {
                ChooseProject();
            } else {
                TakeProjectPath(argument);
            }
        } else if (is(EditorCommandIds::kProjectOpenClose)) {
            _view.openFailed = false;
        } else {
            return false;
        }
        return true;
    }

    void NewAppPanelModel::Open() {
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
            NewAppTemplateRow row;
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

    void NewAppPanelModel::Create(StringView argument) {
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
            ShowError(Format("{}, or choose one", kNeedsFullPath));
            return;
        }
        const StringView name = Trimmed(_view.name);
        if (const auto made = CreateProjectFromTemplate(_templates[static_cast<size_t>(_view.templateIndex)].folder, folder, name); !made) {
            ShowError(made.error());
            return;
        }
        const bool replaces = argument == ProjectCreateArgs::kHere;
        const bool opens = argument.empty() ? _view.openAfter : replaces;
        if (!opens) {
            EditorToastEvent::Emit(ToastLevel::Success, Format("Made '{}' in {}", name, folder.View()));
        } else if (const auto opened = replaces ? ReplaceEditor(folder) : OpenProject(folder.View()); !opened) {
            ShowError(Format("The project is made in '{}', but it could not be opened: {}", folder.View(), opened.error()));
            return;
        }
        _view.open = false;
    }

    std::expected<void, String> NewAppPanelModel::OpenProject(StringView folder) {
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
            CoreManager::GetLifecycle().RequestQuit();
        }
        return {};
    }

    std::expected<void, String> NewAppPanelModel::ReplaceEditor(const Path& folder) {
        if (auto opens = CheckProjectOpens(Files(), folder); !opens) {
            return opens;
        }
        ApplicationEvents::EndEditorRequestEvent::Emit(true, String(folder.View()));
        return {};
    }

    void NewAppPanelModel::ChooseFolder(StringView argument) {
        if (!_view.open) {
            return;
        }
        _view.error.clear();
        _view.hasError = false;
        if (argument.empty()) {
            PickFolder(_baseFolder, _mailbox);
        } else if (Path(argument).IsAbsolute()) {
            TakeFolder(argument);
        } else {
            ShowError(String(kNeedsFullPath));
        }
    }

    void NewAppPanelModel::ChooseProject() {
        _view.openFailed = false;
        const Path& open = Files().GetProjectFolder();
        PickFolder(open.Empty() ? ProjectsFolder() : open.Parent(), _openMailbox);
    }

    void NewAppPanelModel::TakeProject(const FolderAnswer& answer) {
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

    void NewAppPanelModel::TakeProjectPath(StringView folder) {
        _view.openFailed = false;
        const Path path(folder);
        if (!path.IsAbsolute()) {
            ShowOpenError(String(kNeedsFullPath));
        } else if (const auto replaced = ReplaceEditor(path); !replaced) {
            ShowOpenError(replaced.error());
        }
    }

    void NewAppPanelModel::PickFolder(const Path& start, const IntrusivePtr<FolderMailbox>& mailbox) {
        // The folder of the suggestions is not there before the first project is made
        const Path existing = GetFileInfo(start.View()) ? start : start.Parent();
        _folderPicker(existing.View(), [mailbox](FolderAnswer answer) { mailbox->Put(std::move(answer)); });
    }

    Path NewAppPanelModel::ProjectsFolder() const {
        return _projectsFolder.Empty() ? DocumentsProjectsFolder() : _projectsFolder;
    }

    void NewAppPanelModel::TakeFolder(StringView chosen) {
        if (IsEmptyFolder(chosen)) {
            _view.folder = String(chosen);
            _suggested.clear();
        } else {
            _baseFolder = Path(chosen);
            SuggestFolder();
        }
    }

    void NewAppPanelModel::Sync() {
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

    void NewAppPanelModel::SuggestFolder() {
        const String folderName = FolderNameOf(_view.name);
        _suggested = folderName.empty() || _baseFolder.Empty() ? String() : String((_baseFolder / folderName).View());
        _suggestedFor = _view.name;
        _view.folder = _suggested;
    }

    void NewAppPanelModel::ShowError(String error) {
        _view.error = std::move(error);
        _view.hasError = true;
    }

    void NewAppPanelModel::ShowOpenError(String error) {
        _view.openError = std::move(error);
        _view.openFailed = true;
    }

    const FileSystem& NewAppPanelModel::Files() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
    }

}  // namespace BECore
