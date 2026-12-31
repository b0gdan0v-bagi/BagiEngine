#include "AppDocuments.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <EASTL/algorithm.h>
#include <Events/ApplicationEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>

namespace BECore {

    namespace {

        bool IsLowerLetter(char c) {
            return c >= 'a' && c <= 'z';
        }

        bool IsDocumentKind(StringView kind) {
            return !kind.empty() && IsLowerLetter(kind.front()) && eastl::all_of(kind.begin(), kind.end(), [](char c) { return IsLowerLetter(c) || (c >= '0' && c <= '9') || c == '_'; });
        }

        bool IsCommandName(StringView name) {
            return !name.empty() && IsLowerLetter(name.front()) &&
                   eastl::all_of(name.begin(), name.end(), [](char c) { return IsLowerLetter(c) || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; });
        }

        /// A document of such a kind would take the ids of the engine's commands for its own
        bool IsEngineCommandPrefix(StringView kind) {
            const Span<const EditorCommand> commands = GetEditorCommands();
            return eastl::any_of(commands.begin(), commands.end(), [kind](const EditorCommand& command) {
                const StringView id = command.id.ToStringView();
                return id.size() > kind.size() && id.starts_with(kind) && id[kind.size()] == '.';
            });
        }

        /// Empty for a file that is not there or cannot be read
        Optional<uint64_t> HashDocumentFile(StringView virtualPath) {
            const Path file = CoreManager::GetFileSystem().ResolvePath(virtualPath);
            if (file.Empty()) {
                return {};
            }
            const std::expected<String, String> text = ReadTextFile(file.View());
            return text ? Optional<uint64_t>(StringUtils::GetHash(StringView(*text))) : Optional<uint64_t>();
        }

    }  // namespace

    AppDocuments::AppDocuments() {
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &AppDocuments::OnApplicationCleanUp>(this);
    }

    bool AppDocuments::Add(IntrusivePtr<IAppDocument> document) {
        const StringView kind = document->GetKind().ToStringView();
        if (!IsDocumentKind(kind) || Find(kind) != nullptr || IsEngineCommandPrefix(kind)) {
            LOG_ERROR("AppDocuments: the kind '{}' is not [a-z][a-z0-9_]*, is taken or is the prefix of an engine command", kind);
            return false;
        }
        if (_documents.empty()) {
            _rows = CoreManager::GetEditorDocuments().Add([this](Vector<EditorDocumentState>& out) { AppendRow(out); },
                                                          [this](StringView) {
                                                              if (const AppDocumentResult saved = Save(); !saved) {
                                                                  LOG_WARNING("AppDocuments: not saved: {}", saved.error());
                                                              }
                                                          });
        }
        _documents.push_back(std::move(document));
        AddCommands(*_documents.back());
        return true;
    }

    void AppDocuments::AddCommands(IAppDocument& document) {
        const StringView kind = document.GetKind().ToStringView();
        const auto add = [this, &document, kind](StringView name, StringView title, StringView meaning, MoveOnlyFunction<AppDocumentResult(StringView)> run, IControlJobKind* job) {
            const String id = Format("{}.{}", kind, name);
            auto entry = MakeUnique<AppDocumentCommandEntry>();
            entry->id = PoolString::Intern(StringView(id));
            entry->document = &document;
            entry->title = Format("{}: {}", document.GetTitle(), title);
            entry->meaning = String(meaning);
            entry->argument.meaning = StringView(entry->meaning);
            entry->run = std::move(run);
            entry->job = job;
            _commands.push_back(std::move(entry));
        };
        add("new", "New...", {}, {}, nullptr);
        add("open", "Open...", {}, {}, nullptr);

        Vector<AppDocumentCommand> commands;
        document.DeclareCommands(commands);
        for (AppDocumentCommand& command : commands) {
            const String id = Format("{}.{}", kind, command.name);
            if (!IsCommandName(StringView(command.name)) || !command.run || FindCommand(StringView(id)) != nullptr) {
                LOG_ERROR("AppDocuments: the command '{}' is not [a-z][a-zA-Z0-9_]*, has nothing to run or is taken (`new` and `open` are the editor's)", id);
                continue;
            }
            add(StringView(command.name), StringView(command.title), StringView(command.argument), std::move(command.run), command.job);
        }
        ++_commandsVersion;
    }

    AppDocumentCommandEntry* AppDocuments::FindCommand(StringView id) const {
        for (const UniquePtr<AppDocumentCommandEntry>& entry : _commands) {
            if (entry->id.ToStringView() == id) {
                return entry.get();
            }
        }
        return nullptr;
    }

    AppDocumentCommandEntry* AppDocuments::FindExistingCommand(StringView id) {
        return IsInstanceCreated() ? GetInstance().FindCommand(id) : nullptr;
    }

    AppDocumentResult AppDocuments::Run(AppDocumentCommandEntry& command, StringView argument) {
        if (_active != command.document) {
            return std::unexpected(Format("Open a {} first.", command.document->GetTitle()));
        }
        return command.run(argument);
    }

    void AppDocuments::Discover() {
        if (_discovered) {
            return;
        }
        _discovered = true;
        const AbstractFactory<IAppDocument>& factory = AbstractFactory<IAppDocument>::GetInstance();
        for (const ClassMeta& meta : factory.GetRegisteredTypes()) {
            Add(factory.Create(meta));
        }
    }

    IAppDocument* AppDocuments::Find(StringView kind) const {
        for (const IntrusivePtr<IAppDocument>& document : _documents) {
            if (document->GetKind().ToStringView() == kind) {
                return document.Get();
            }
        }
        return nullptr;
    }

    AppDocumentResult AppDocuments::RequestNew(IAppDocument& document, StringView name) {
        return Request(AppDocumentRequest::New, &document, name);
    }

    AppDocumentResult AppDocuments::RequestOpen(IAppDocument& document, StringView name) {
        return Request(AppDocumentRequest::Open, &document, name);
    }

    AppDocumentResult AppDocuments::RequestOpen(StringView id) {
        const size_t slash = id.find('/');
        IAppDocument* const document = slash != StringView::npos ? Find(id.substr(0, slash)) : nullptr;
        if (document == nullptr) {
            return FailOpen(Format("'{}' names no document: kind/name.", id));
        }
        return RequestOpen(*document, id.substr(slash + 1));
    }

    bool AppDocuments::TakeStart() {
        return !std::exchange(_startTaken, true);
    }

    AppDocumentResult AppDocuments::RequestClose() {
        return Request(AppDocumentRequest::Close, nullptr, {});
    }

    AppDocumentResult AppDocuments::AnswerSave() {
        if (!HasQuestion()) {
            return {};
        }
        AppDocumentResult saved = Save();
        if (!saved) {
            return saved;
        }
        return PerformPending();
    }

    AppDocumentResult AppDocuments::AnswerDiscard() {
        if (!HasQuestion()) {
            return {};
        }
        return PerformPending();
    }

    void AppDocuments::AnswerCancel() {
        _pending = {};
    }

    AppDocumentResult AppDocuments::Save() {
        return Write(true);
    }

    AppDocumentResult AppDocuments::SaveOverDisk() {
        return Write(false);
    }

    AppDocumentResult AppDocuments::Reload() {
        if (_active == nullptr) {
            return {};
        }
        _pending = {};
        // A copy: Open replaces the name it is asked for
        return Perform(Pending{AppDocumentRequest::Open, _active, String(_active->GetDocumentName())});
    }

    AppDocumentResult AppDocuments::Write(bool checkDisk) {
        _saveRefusedByDisk = false;
        if (_active == nullptr) {
            return {};
        }
        if (RemoteSessionRegistry::GetInstance().GetRemote() != nullptr) {
            return std::unexpected(String("Nothing local is saved while a program is attached."));
        }
        if (checkDisk) {
            if (Optional<String> changed = FindChangedFile()) {
                _saveRefusedByDisk = true;
                return std::unexpected(std::move(*changed));
            }
        }
        AppDocumentResult saved = _active->Save();
        if (saved) {
            NoteFiles();
        }
        return saved;
    }

    Optional<String> AppDocuments::FindChangedFile() const {
        for (const NotedFile& noted : _noted) {
            const Optional<uint64_t> hash = HashDocumentFile(noted.path);
            if (hash != noted.hash) {
                return Format("'{}' {} on disk since the document was read or saved.", noted.path, hash ? "changed" : "was deleted");
            }
        }
        return {};
    }

    void AppDocuments::NoteFiles() {
        _noted.clear();
        for (String& path : _active->GetDocumentFiles()) {
            const Optional<uint64_t> hash = HashDocumentFile(path);
            _noted.push_back(NotedFile{std::move(path), hash});
        }
    }

    EditResult AppDocuments::Step(bool redo) {
        if (_active == nullptr || !EditorUndoRegistry::GetInstance().IsTarget(*_active) || !_active->TakesSteps()) {
            return EditResult::NothingToDo;
        }
        const CommandHistory& history = _active->GetHistory();
        if (redo ? !history.CanRedo() : !history.CanUndo()) {
            return EditResult::NothingToDo;
        }
        return _active->JumpTo(redo ? history.GetPosition() + 1 : history.GetPosition() - 1);
    }

    AppDocumentResult AppDocuments::Request(AppDocumentRequest request, IAppDocument* document, StringView name) {
        // Before the question: nobody should be asked to save or drop edits for a document that is not there
        if (request == AppDocumentRequest::Open && _active != nullptr && _active->IsDirty()) {
            const Vector<String> names = document->ListNames();
            if (eastl::none_of(names.begin(), names.end(), [name](const String& one) { return StringView(one) == name; })) {
                return FailOpen(Format("There is no {} '{}'.", document->GetTitle(), name));
            }
        }
        _pending = {};
        if (request == AppDocumentRequest::Close && _active == nullptr) {
            return {};
        }
        Pending pending{request, document, String(name)};
        if (_active != nullptr && _active->IsDirty()) {
            _pending = std::move(pending);
            return {};
        }
        return Perform(pending);
    }

    AppDocumentResult AppDocuments::PerformPending() {
        const Pending pending = std::move(_pending);
        _pending = {};
        return Perform(pending);
    }

    AppDocumentResult AppDocuments::Perform(const Pending& pending) {
        if (pending.request == AppDocumentRequest::Close) {
            CloseActive();
            return {};
        }
        IAppDocument& document = *pending.document;
        AppDocumentResult result = pending.request == AppDocumentRequest::New ? document.New(pending.name) : document.Open(pending.name);
        if (!result) {
            return pending.request == AppDocumentRequest::Open ? FailOpen(std::move(result.error())) : result;
        }
        // Only now, so that a failure leaves the other document open
        if (_active != &document) {
            CloseActive();
            _active = &document;
        }
        _saveRefusedByDisk = false;
        NoteFiles();
        EditorUndoRegistry::GetInstance().Focus(document);
        return result;
    }

    AppDocumentResult AppDocuments::FailOpen(String sentence) {
        ++_openFailures;
        _openFailure = std::move(sentence);
        return std::unexpected(_openFailure);
    }

    void AppDocuments::CloseActive() {
        if (_active == nullptr) {
            return;
        }
        _active->Close();
        EditorUndoRegistry::GetInstance().Release(*_active);
        _active = nullptr;
        _noted.clear();
        _saveRefusedByDisk = false;
    }

    void AppDocuments::AppendRow(Vector<EditorDocumentState>& out) const {
        if (_active == nullptr) {
            return;
        }
        EditorDocumentState state = MakeDocumentRow(EditorDocumentKind::AppDocument, Format("{}/{}", _active->GetKind().ToStringView(), _active->GetDocumentName()), _active->IsDirty());
        const StringView path = _active->GetDocumentPath();
        if (!path.empty()) {
            state.path = String(path);
            const FileSystem& fileSystem = CoreManager::GetFileSystem();
            Path file = fileSystem.ResolvePath(path);
            if (file.Empty()) {
                // Not written yet
                file = fileSystem.PathInTopLayer(path);
            }
            if (!file.Empty()) {
                state.file = String(fileSystem.WriteTarget(file).View());
            }
        }
        out.push_back(std::move(state));
    }

    void AppDocuments::OnApplicationCleanUp() {
        _pending = {};
        CloseActive();
        _rows.Reset();
        if (!_commands.empty()) {
            _commands.clear();
            ++_commandsVersion;
        }
        _documents.clear();
        _discovered = false;
    }

}  // namespace BECore
