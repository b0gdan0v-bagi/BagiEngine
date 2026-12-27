#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ContentDocuments;
    class XmlFileDocument;

    /**
     * @brief What the windows over an `XmlFileDocument` of the `ContentDocuments` share: the document, the undo target, `config.save`, the Save toolbar
     * and the lines under it
     *
     * Such a window owns no edit: the document is the source's, so the window, `doc_set` and the control API's undo share one history, closing the window
     * drops nothing, and `editor_state` lists what it left unsaved. The rules: `Widgets/AssetInspector/CLAUDE.md`, "The node file window".
     */
    class XmlDocumentAssetInspector : public IAssetInspector, public IUndoTarget {
    public:
        ~XmlDocumentAssetInspector() override;

        /// Reads the file again (never per frame): the document moves its unsaved edits onto the new file or drops them. Makes the document when there is none yet
        void OnFileChanged() final;
        [[nodiscard]] bool HasUnsavedEdits() const final;
        void OnFocusGained() final;
        void OnHidden() override;
        /// `edit.undo`, `edit.redo` and `config.save`, while the window is the undo target
        bool RunCommand(StringView id) final;
        [[nodiscard]] bool TakeFileWritten() final;

        [[nodiscard]] const CommandHistory& GetHistory() const final;
        [[nodiscard]] bool TakesSteps() const final {
            return _file != nullptr && _problem.empty();
        }
        EditResult JumpTo(size_t position) final;
        [[nodiscard]] StringView GetDocumentName() const final {
            return _name;
        }

        /// Why the file, as it is on disk now, was not taken in; the last state read stays shown. Empty while it was
        [[nodiscard]] StringView GetProblem() const {
            return _problem;
        }

        /// Why the last edit of a widget was not written; empty until the next edit
        [[nodiscard]] StringView GetEditLine() const {
            return _editLine;
        }

        /// Why the file takes no edit here, as the window says it; empty while it does
        [[nodiscard]] StringView GetRefusal() const {
            return _refusal;
        }

    protected:
        /// Opens the document of the file, of @p kind; a file that has none leaves the refusal
        XmlDocumentAssetInspector(const AssetInspectorContext& context, EditorDocumentKind kind);

        /// The document, of the kind of the window; null while the file takes no edit here
        [[nodiscard]] XmlFileDocument* GetFile() const {
            return _file;
        }

        /// The virtual path of the file
        [[nodiscard]] PoolString GetPath() const {
            return _path;
        }

        /// The start of a Draw(): false, with the refusal drawn, when there is no document. Inside a window
        [[nodiscard]] bool BeginDocument();

        /// The Save button, the unsaved mark and the lines under them; true when Save was clicked. Only with a document
        [[nodiscard]] bool DrawToolbar(const char* saveTooltip);

        /// Writes the unsaved edits into the file, when there are any
        void Save();

        void SetEditLine(StringView line) {
            _editLine = line;
        }

        /**
         * @brief The ImGui item whose gesture made the change of this frame; 0 for a change that is over with it
         *
         * @p heldBefore is the active id from ahead of the widgets: a drag of a number's name marks no edit of its own
         */
        [[nodiscard]] static uint32_t FindChangeOwner(uint32_t heldBefore);

        /// Whether @p item is a drag the mouse still holds
        [[nodiscard]] static bool IsHeldByMouse(uint32_t item);

    private:
        /// Opens the document of the file, or sets `_refusal`
        void FindDocument();
        /// Undoes or redoes one step (@p undo); a document that cannot be read says why in `_line`
        void Step(bool undo);
        /// Makes `config.save` the window's while it is the undo target, so the config editor's model leaves the chord alone
        void ClaimSave();
        void GiveBackUndoTarget();

        ContentDocuments& _documents;
        PoolString _path;
        EditorDocumentKind _kind;
        XmlFileDocument* _file = nullptr;
        String _refusal;   // why there is no document
        String _problem;   // why the file, as it is on disk now, was not taken in: the last state read stays
        String _editLine;  // why the last edit was not written; goes with the next one
        String _name;      // the document's id, for the lists of steps
        CommandHistory _noHistory;
        String _line;                // the failure of the last save or step
        Vector<String> _notes;       // what the last save could not keep as it was
        uint64_t _lineRevision = 0;  // of the document when `_line` and `_notes` were set: they go with its next change
        bool _written = false;
        bool _drewRefusal = false;  // the last Draw() had no document
    };

}  // namespace BECore
