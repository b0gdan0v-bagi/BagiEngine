#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <Widgets/AssetInspector/NodeFileHierarchySource.h>
#include <Widgets/AssetInspector/NodeFileView.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/SceneEditor/HierarchyPanel.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ContentDocuments;
    class NodeFileDocument;

    /**
     * @brief The window of a node file: a toolbar, the tree of the file's nodes and the components of the selected one, over the one `NodeFileDocument`
     * of the `ContentDocuments` that the `doc_*` methods edit
     *
     * It owns no edit: the document is the source's, so the window, `doc_set` and the control API's undo share one document with one history, closing the
     * window drops nothing, and `editor_state` lists what it left unsaved. What the widgets change stays in a tree made from the document until their
     * gesture ends, and is then written as one step. The rules: `Widgets/AssetInspector/CLAUDE.md`, "The node file window".
     */
    class NodeAssetInspector final : public IAssetInspector, public IUndoTarget {
    public:
        static constexpr auto kId = "nodeInspector"_intern;

        explicit NodeAssetInspector(const AssetInspectorContext& context);
        ~NodeAssetInspector() override;
        NodeAssetInspector(const NodeAssetInspector&) = delete;
        NodeAssetInspector& operator=(const NodeAssetInspector&) = delete;

        void Draw() override;
        /// Reads the file again (never per frame): the document moves its unsaved edits onto the new file or drops them. Makes the document when there is none yet
        void OnFileChanged() override;
        [[nodiscard]] bool HasUnsavedEdits() const override;
        void OnFocusGained() override;
        void OnHidden() override;
        /// `edit.undo`, `edit.redo` and `config.save`, while the window is the undo target
        bool RunCommand(StringView id) override;
        [[nodiscard]] bool TakeFileWritten() override;

        [[nodiscard]] const CommandHistory& GetHistory() const override;
        [[nodiscard]] bool TakesSteps() const override {
            return _document != nullptr && _problem.empty();
        }
        EditResult JumpTo(size_t position) override;
        [[nodiscard]] StringView GetDocumentName() const override {
            return _name;
        }

        /// The document the window edits; null while the file takes no edit here
        [[nodiscard]] NodeFileDocument* GetDocument() const {
            return _document;
        }

        /// Why the file, as it is on disk now, was not taken in; the last state read stays shown. Empty while it was
        [[nodiscard]] StringView GetProblem() const {
            return _problem;
        }

        /// The trees and the selection the window shows
        [[nodiscard]] const NodeFileView& GetView() const {
            return _view;
        }

        /// Why the last edit of a widget was not written (an element added to a list, a change the document cannot take); empty until the next edit
        [[nodiscard]] StringView GetEditLine() const {
            return _editLine;
        }

        /// Why the file takes no edit here, as the window says it; empty while it does
        [[nodiscard]] StringView GetRefusal() const {
            return _refusal;
        }

    private:
        /// Opens the document of the file, or sets `_refusal`
        void FindDocument();
        void Save();
        /// Undoes or redoes one step (@p undo); a document that cannot be read says why in `_line`
        void Step(bool undo);
        /// Makes `config.save` the window's while it is the undo target, so an open Config Editor leaves the chord alone
        void ClaimSave();
        void GiveBackUndoTarget();
        /// The Save button, the unsaved mark and the lines under them; true when Save was clicked
        [[nodiscard]] bool DrawToolbar();
        /// The tree and the selected node, side by side
        void DrawBody();
        /// The name, the origin, the layer and the components of the selected node
        void DrawNode();
        /// Writes what the widgets changed once no item is held, and then takes the click the tree waits with
        void FinishGesture();
        /// Makes the labels of the headers of the selected node's components again when the view or the selection moved
        void UpdateLabels();

        ContentDocuments& _documents;
        PoolString _path;
        NodeFileDocument* _document = nullptr;
        String _refusal;  // why there is no document
        String _problem;  // why the file, as it is on disk now, was not taken in: the last state read stays
        String _name;     // the document's id, for the lists of steps
        CommandHistory _noHistory;
        String _line;                // the failure of the last save or step
        Vector<String> _notes;       // what the last save could not keep as it was
        uint64_t _lineRevision = 0;  // of the document when `_line` and `_notes` were set: they go with its next change
        NodeFileView _view;
        NodeFileHierarchySource _tree{_view};
        HierarchyState _hierarchy;
        Vector<String> _labels;  // of the headers of the components of `_labelsNode`
        const SceneNode* _labelsNode = nullptr;
        uint64_t _labelsGeneration = 0;
        String _editLine;       // why the last edit was not written; goes with the next one
        bool _editing = false;  // a widget changed the view, and the document does not hold it yet
        bool _written = false;
    };

}  // namespace BECore
