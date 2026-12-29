#include "StartDocument.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorUserFile.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    namespace {

        constexpr int kFileVersion = 1;
        constexpr StringView kVersionKey = "version";
        constexpr StringView kLastKey = "last";

    }  // namespace

    StartDocument::StartDocument(Path directory, String first) : _directory(std::move(directory)), _first(std::move(first)) {
        if (!_first.empty() && !_directory.Empty()) {
            Load();
        }
    }

    void StartDocument::Load() {
        String text;
        JsonTape tape;
        const UserFileState state = ReadEditorJsonFile(_directory / kStartDocumentFileName, text, tape);
        _unread = state == UserFileState::Unreadable;
        if (state != UserFileState::Text) {
            return;
        }
        const JsonView content(tape, 0);
        _extra.Assign(content, {kVersionKey, kLastKey});
        if (Optional<String> last = GetParamString(content, kLastKey)) {
            _last = std::move(*last);
        }
    }

    void StartDocument::Update() {
        if (_first.empty()) {
            return;
        }
        if (AppDocuments::GetInstance().TakeStart()) {
            Open();
        }
        Remember();
    }

    void StartDocument::Open() {
        AppDocuments& documents = AppDocuments::GetInstance();
        documents.Discover();
        if (documents.GetActive() != nullptr) {
            return;
        }
        if (!_last.empty() && _last != _first) {
            const AppDocumentResult opened = documents.RequestOpen(_last);
            if (opened) {
                return;
            }
            LOG_WARNING("Documents: the last one, '{}', does not open: {}", _last, opened.error());
        }
        if (const AppDocumentResult opened = documents.RequestOpen(_first); !opened) {
            LOG_WARNING("Documents: '{}' does not open at the start: {}", _first, opened.error());
            EditorToastEvent::Emit(ToastLevel::Warning, opened.error());
        }
    }

    void StartDocument::Remember() {
        const IAppDocument* const active = AppDocuments::GetInstance().GetActive();
        if (active == nullptr || _directory.Empty()) {
            return;
        }
        const StringView kind = active->GetKind().ToStringView();
        const StringView name = active->GetDocumentName();
        const StringView last = _last;
        const bool same = last.size() == kind.size() + 1 + name.size() && last.starts_with(kind) && last[kind.size()] == '/' && last.ends_with(name);
        // A new document has no file yet, so the next start could not open it
        if (same || active->IsDirty()) {
            return;
        }
        String opened = Format("{}/{}", kind, name);
        if (_unread) {
            Load();  // for the keys this build does not know, which the write puts back
        }
        // Taken before the write: a folder that cannot be written is one line in the log, not one a frame
        _last = std::move(opened);
        JsonMemberMap content = _extra;
        content.SetWith(kVersionKey, [](JsonWriter& writer) { writer.Value(kFileVersion); });
        content.SetWith(kLastKey, [this](JsonWriter& writer) { writer.Value(StringView(_last)); });
        if (const std::expected<void, String> written = WriteEditorJsonFile(_directory / kStartDocumentFileName, content); !written) {
            LOG_WARNING("Documents: the last one is not remembered: {}", written.error());
        }
    }

}  // namespace BECore
