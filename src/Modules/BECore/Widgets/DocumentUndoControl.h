#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/DocumentControl.h>
#include <expected>

namespace BECore {

    class ContentDocuments;
    class ControlCall;
    class EditorDocuments;

    /// What `undo`, `redo` and `history` read to reach a document by the param `document`. Both pointers outlive the registration; without them no
    /// document is known
    struct DocumentUndoSources {
        ContentDocuments* documents = nullptr;
        const EditorDocuments* panels = nullptr;
        /// While it is empty or answers false the param `document` of another kind than the scene's is `not_editor`
        EditorRunsProvider editorRuns;
    };

    /// The param `document`: nothing while it is left out, its text, or the `invalid_params` of one that is no string
    [[nodiscard]] std::expected<Optional<String>, ControlError> ReadDocumentParam(JsonView params);

    /**
     * @brief `undo` (@p undo) or `redo` of the open document @p id: one `ContentDocument::JumpTo` over @p steps steps, answered as `DocumentUndoAnswer`
     *
     * Fails `not_editor`, `unknown_document`, `unsupported_kind` as the `doc_*` methods do, and `not_editable` for a document that keeps no history or whose
     * file is gone. Nothing to apply is `applied: 0`.
     */
    void StepDocumentHistory(ControlCall& call, DocumentUndoSources& sources, StringView id, size_t steps, bool undo);

    /// `history` of the open document @p id: the newest @p limit steps, oldest first, an empty author written as `editor`; the failures of StepDocumentHistory()
    void ListDocumentHistory(ControlCall& call, DocumentUndoSources& sources, StringView id, size_t limit);

}  // namespace BECore
