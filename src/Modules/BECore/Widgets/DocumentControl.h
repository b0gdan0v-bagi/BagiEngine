#pragma once

#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore {

    class ContentDocuments;
    class ControlService;
    class EditorDocuments;

    /// True while the editor runs, asked on every request
    using EditorRunsProvider = MoveOnlyFunction<bool()>;

    /**
     * @brief Registers the control API methods over the documents of the editor: `doc_list`, `doc_open`, `doc_get`, `doc_set`, `doc_snapshot` and `doc_save`
     *
     * @p documents is what they open and edit; the rows of @p panels (`editor_state`) are listed with them and tell a document of a kind with no source
     * from an unknown one. Both must outlive the registration. While @p editorRuns answers false every method fails with `not_editor`. Shapes and codes:
     * `.claude/rules/control-document-api.md`. Registering twice replaces the handlers.
     */
    void RegisterDocumentControl(ControlService& service, ContentDocuments& documents, const EditorDocuments& panels, EditorRunsProvider editorRuns);

}  // namespace BECore
