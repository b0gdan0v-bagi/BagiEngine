#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <expected>

namespace BECore {

    class ContentDocument;
    class ContentDocuments;
    class ControlService;
    class EditorDocuments;
    class FileSystem;

    /// True while the editor runs, asked on every request
    using EditorRunsProvider = MoveOnlyFunction<bool()>;

    /// `not_editor` while @p editorRuns is empty or answers false: the documents are the editor's
    [[nodiscard]] std::expected<void, ControlError> RequireEditorRuns(EditorRunsProvider& editorRuns);

    /// The open document of the id @p id, which is client text; else `unsupported_kind` when @p panels has a row of it of a kind with no source, and
    /// `unknown_document` otherwise
    [[nodiscard]] std::expected<ContentDocument*, ControlError> RequireOpenDocument(ContentDocuments& documents, const EditorDocuments& panels, StringView id);

    /**
     * @brief Registers the control API methods over the documents of the editor: `doc_list`, `doc_open`, `doc_get`, `doc_set`, `doc_snapshot` and `doc_save`
     *
     * @p documents is what they open and edit; the rows of @p panels (`editor_state`) are listed with them and tell a document of a kind with no source
     * from an unknown one. Both must outlive the registration. `doc_get` and `doc_snapshot` open a listed file themselves. While @p editorRuns answers
     * false every method fails with `not_editor`. Shapes and codes: `.claude/rules/control-document-api.md`.
     * `doc_save`'s `notesStale` asks @p files, which must outlive the registration too; none: never set. Registering twice replaces the handlers.
     */
    void RegisterDocumentControl(ControlService& service, ContentDocuments& documents, const EditorDocuments& panels, EditorRunsProvider editorRuns, const FileSystem* files = nullptr);

}  // namespace BECore
