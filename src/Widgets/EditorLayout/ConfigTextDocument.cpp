#include "ConfigTextDocument.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <EASTL/algorithm.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    std::expected<String, String> ConfigTextDocument::Read() const {
        const StringView path = _description.path;
        if (!_configs->HasConfig(_description.config)) {
            const Path file = _files->ResolvePath(path);
            if (file.Empty()) {
                return std::unexpected("There is no {}: {}"_format(path, _description.withoutFile));
            }
            // The config manager did not take it: the file's own fault is told when it has one
            String error;
            if (const std::expected<String, String> read = ReadTextFile(file.View()); read && !_description.parses(*read, error)) {
                return std::unexpected("{}: {}"_format(path, error));
            }
            return std::unexpected("{} is not a loaded config: restart the editor to read it"_format(path));
        }
        if (_configs->IsBinaryConfig(_description.config)) {
            return std::unexpected(String{_description.cooked});
        }
        std::expected<String, String> read = ReadTextFile(_configs->GetConfigFilePath(_description.config).View());
        if (!read) {
            return std::unexpected("{}: {}"_format(path, read.error()));
        }
        return read;
    }

    ConfigTextState ConfigTextDocument::Check(String& problem) const {
        const std::expected<String, String> text = Read();
        if (!text) {
            problem = text.error();
            return ConfigTextState::Broken;
        }
        if (_loaded && *text == *_loaded) {
            return ConfigTextState::Same;
        }
        String error;
        if (!_description.parses(*text, error)) {
            problem = "{}: {}"_format(_description.path, error);
            return ConfigTextState::Broken;
        }
        return ConfigTextState::Changed;
    }

    String ConfigTextDocument::DescribeKeptEdits(StringView problem) {
        return "The file cannot be read, the unsaved edits are kept. {}"_format(problem);
    }

    bool ConfigTextDocument::AllowsSave() const {
        String problem;
        switch (Check(problem)) {
            case ConfigTextState::Same:
                return true;
            case ConfigTextState::Changed:
                EditorToastEvent::Emit(ToastLevel::Error, "Not saved: {} changed on disk since it was read, Revert reads it again"_format(_description.path));
                break;
            case ConfigTextState::Broken:
                // Revert would drop the edits for a file that gives nothing back
                EditorToastEvent::Emit(ToastLevel::Error, "Not saved: {}"_format(problem));
                break;
        }
        return false;
    }

    Vector<EditorDocumentState> ConfigTextDocument::CollectOtherDocuments() {
        _saving = true;
        Vector<EditorDocumentState> documents = CoreManager::GetEditorDocuments().Collect();
        _saving = false;
        return documents;
    }

    bool ConfigTextDocument::IsUnsavedIn(const Vector<EditorDocumentState>& documents, StringView path) {
        return eastl::any_of(documents.begin(), documents.end(), [path](const EditorDocumentState& document) { return document.dirty && StringView{document.path} == path; });
    }

    bool ConfigTextDocument::Save(StringView text, const Vector<EditorDocumentState>& others) {
        // The write would make that editor drop its edits of the file
        if (IsUnsavedIn(others, _description.path)) {
            EditorToastEvent::Emit(ToastLevel::Error,
                                   "Not saved: {} has unsaved edits in Files or of a control client. Discard them there: saving them there drops the edits of this panel"_format(_description.path));
            return false;
        }
        // The other panels answer the event of the write, and this one's row is not to be among theirs
        _saving = true;
        const bool saved = _configs->SaveConfigText(_description.config, text);
        _saving = false;
        if (!saved) {
            EditorToastEvent::Emit(ToastLevel::Error, "Not saved: {} was not written, the log says why"_format(_description.path));
        }
        return saved;
    }

    void ConfigTextDocument::AppendUnsaved(Vector<EditorDocumentState>& out, bool unsaved) const {
        if (unsaved && !_saving) {
            out.push_back(MakeConfigDocument(*_configs, EditorDocumentKind::Config, _description.config.ToStringView(), true, _description.config));
        }
    }

}  // namespace BECore
