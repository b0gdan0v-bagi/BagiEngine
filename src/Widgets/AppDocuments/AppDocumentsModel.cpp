#include "AppDocumentsModel.h"

#include <Generated/AppDocumentsModel.gen.hpp>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    TypedRef AppDocumentsModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void AppDocumentsModel::Initialize() {
        AppDocuments::GetInstance().Discover();
    }

    void AppDocumentsModel::Update() {
        SyncQuestion();
    }

    bool AppDocumentsModel::RunCommand(StringView id, StringView argument) {
        using namespace EditorCommandIds;
        const auto is = [id](const auto& command) { return id == command.View(); };
        AppDocuments& documents = AppDocuments::GetInstance();
        if (is(kEditUndo) || is(kEditRedo)) {
            const IAppDocument* const active = documents.GetActive();
            if (active == nullptr || !EditorUndoRegistry::GetInstance().IsTarget(*active)) {
                return false;
            }
            documents.Step(is(kEditRedo));
            return true;
        }
        if (is(kDocumentBrowse)) {
            Browse();
        } else if (is(kDocumentBrowseClose)) {
            _view.browseOpen = false;
        } else if (is(kDocumentNew)) {
            RequestNew(argument);
        } else if (is(kDocumentOpen)) {
            RequestOpen(argument);
        } else if (is(kDocumentSave)) {
            ReportSave(documents.Save());
        } else if (is(kDocumentClose)) {
            Report(documents.RequestClose());
        } else if (is(kDocumentUnsavedSave)) {
            ReportSave(documents.AnswerSave());
        } else if (is(kDocumentUnsavedDiscard)) {
            Report(documents.AnswerDiscard());
        } else if (is(kDocumentUnsavedCancel)) {
            documents.AnswerCancel();
        } else if (is(kDocumentReload)) {
            AnswerRefusedSave(false);
        } else if (is(kDocumentSaveOverDisk)) {
            AnswerRefusedSave(true);
        } else if (is(kDocumentSaveRefusedCancel)) {
            documents.DismissSaveRefusal();
        } else if (AppDocumentCommandEntry* const command = documents.FindCommand(id)) {
            if (command->run) {
                Report(documents.Run(*command, argument));
            } else {
                Browse(command->document);
            }
        } else {
            return false;
        }
        SyncQuestion();
        return true;
    }

    void AppDocumentsModel::Browse(const IAppDocument* only) {
        _view.kinds.clear();
        _view.rows.clear();
        for (const IntrusivePtr<IAppDocument>& document : AppDocuments::GetInstance().GetDocuments()) {
            if (only != nullptr && document.Get() != only) {
                continue;
            }
            const StringView kind = document->GetKind().ToStringView();
            AppDocumentKindRow& kindRow = _view.kinds.push_back();
            kindRow.kind = String(kind);
            kindRow.title = String(document->GetTitle());
            for (const String& name : document->ListNames()) {
                AppDocumentRow& row = _view.rows.push_back();
                row.id = Format("{}/{}", kind, name);
                row.title = kindRow.title;
                row.name = name;
            }
        }
        _view.hasKinds = !_view.kinds.empty();
        _view.hasRows = !_view.rows.empty();
        _view.newName.clear();
        _view.error.clear();
        _view.hasError = false;
        _view.browseOpen = true;
    }

    void AppDocumentsModel::RequestNew(StringView argument) {
        AppDocuments& documents = AppDocuments::GetInstance();
        IAppDocument* const document = documents.Find(argument);
        if (document == nullptr) {
            Report(std::unexpected(Format("There is no document kind '{}'.", argument)));
            return;
        }
        FinishRequest(documents.RequestNew(*document, _view.newName));
    }

    void AppDocumentsModel::RequestOpen(StringView argument) {
        const size_t slash = argument.find('/');
        AppDocuments& documents = AppDocuments::GetInstance();
        IAppDocument* const document = slash != StringView::npos ? documents.Find(argument.substr(0, slash)) : nullptr;
        if (document == nullptr) {
            Report(std::unexpected(Format("'{}' names no document: kind/name.", argument)));
            return;
        }
        FinishRequest(documents.RequestOpen(*document, argument.substr(slash + 1)));
    }

    void AppDocumentsModel::FinishRequest(const AppDocumentResult& result) {
        if (result) {
            _view.browseOpen = false;
        }
        Report(result);
    }

    void AppDocumentsModel::Report(const AppDocumentResult& result) {
        if (result) {
            _view.error.clear();
            _view.hasError = false;
            return;
        }
        const String& sentence = result.error();
        LOG_WARNING("Documents: {}", sentence);
        if (_view.saveRefusedOpen && AppDocuments::GetInstance().IsSaveRefusedByDisk()) {
            _view.saveRefusedMessage = sentence;
        } else if (_view.confirmOpen && AppDocuments::GetInstance().HasQuestion()) {
            _view.confirmError = sentence;
            _view.hasConfirmError = true;
        } else if (_view.browseOpen) {
            _view.error = sentence;
            _view.hasError = true;
        } else {
            EditorToastEvent::Emit(ToastLevel::Warning, sentence);
        }
    }

    void AppDocumentsModel::ReportSave(const AppDocumentResult& result) {
        AppDocuments& documents = AppDocuments::GetInstance();
        if (result || !documents.IsSaveRefusedByDisk()) {
            Report(result);
            return;
        }
        LOG_WARNING("Documents: {}", result.error());
        documents.AnswerCancel();
        _view.browseOpen = false;
        _view.saveRefusedMessage = result.error();
        _view.saveRefusedOpen = true;
    }

    void AppDocumentsModel::AnswerRefusedSave(bool overDisk) {
        AppDocuments& documents = AppDocuments::GetInstance();
        const IAppDocument* const active = documents.GetActive();
        if (active == nullptr) {
            return;
        }
        // Without a refused save these would drop edits, or another writer's work, that nobody was asked about
        if (!documents.IsSaveRefusedByDisk() && (overDisk || active->IsDirty())) {
            Report(std::unexpected(String("No save was refused for a change on disk: save the document first.")));
            return;
        }
        Report(overDisk ? documents.SaveOverDisk() : documents.Reload());
    }

    void AppDocumentsModel::SyncQuestion() {
        const AppDocuments& documents = AppDocuments::GetInstance();
        const bool asks = documents.HasQuestion();
        if (asks && !_view.confirmOpen) {
            const IAppDocument& active = *documents.GetActive();
            _view.confirmText = Format("{} '{}' has unsaved changes.", active.GetTitle(), active.GetDocumentName());
            _view.confirmError.clear();
            _view.hasConfirmError = false;
        }
        if (asks) {
            _view.browseOpen = false;
        }
        _view.confirmOpen = asks;
        _view.saveRefusedOpen = _view.saveRefusedOpen && !asks && documents.IsSaveRefusedByDisk();
    }

}  // namespace BECore
