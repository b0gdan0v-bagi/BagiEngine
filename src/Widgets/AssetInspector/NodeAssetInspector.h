#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/AssetInspector/NodeFileHierarchySource.h>
#include <Widgets/AssetInspector/NodeFileView.h>
#include <Widgets/AssetInspector/XmlDocumentAssetInspector.h>
#include <Widgets/SceneEditor/HierarchyPanel.h>
#include <cstdint>

namespace BECore {

    class NodeFileDocument;

    /**
     * @brief The window of a node file: a toolbar, the tree of the file's nodes and the components of the selected one, over the one `NodeFileDocument`
     * of the `ContentDocuments` that the `doc_*` methods edit
     *
     * What the widgets change stays in a tree made from the document until their gesture ends, and is then written as one step. The rules:
     * `Widgets/AssetInspector/CLAUDE.md`, "The node file window".
     */
    class NodeAssetInspector final : public XmlDocumentAssetInspector {
    public:
        static constexpr auto kId = "nodeInspector"_intern;

        explicit NodeAssetInspector(const AssetInspectorContext& context);

        void Draw() override;
        void OnHidden() override;

        /// The document the window edits; null while the file takes no edit here
        [[nodiscard]] NodeFileDocument* GetDocument() const;

        /// The trees and the selection the window shows
        [[nodiscard]] const NodeFileView& GetView() const {
            return _view;
        }

    private:
        /// The tree and the selected node, side by side
        void DrawBody();
        /// The name, the origin, the layer and the components of the selected node
        void DrawNode();
        /// Writes what the widgets changed once the item that changed it lets go, and then takes the click the tree waits with
        void FinishGesture();
        /// Writes what the widgets changed as one step; false when the document did not take it, which the view then no longer shows
        bool WriteEdit();
        /// Makes the labels of the headers of the selected node's components again when the view or the selection moved
        void UpdateLabels();

        NodeFileView _view;
        NodeFileHierarchySource _tree{_view};
        HierarchyState _hierarchy;
        Vector<String> _labels;  // of the headers of the components of `_labelsNode`
        const SceneNode* _labelsNode = nullptr;
        uint64_t _labelsGeneration = 0;
        bool _editing = false;            // a widget changed the view, and the document does not hold it yet
        uint32_t _editingItem = 0;        // the item that makes that change
        uint32_t _heldBeforeWidgets = 0;  // the active item as the frame's widgets found it
        bool _textHeld = false;           // a text field of the selected node, not a number's, has the keyboard
    };

}  // namespace BECore
