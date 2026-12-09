#pragma once

#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <cstdint>

namespace BECore {

    class IComponent;
    class NodeFileDocument;

    /**
     * @brief What the window of a node file shows: two detached trees made from the document, and the node the person selected
     *
     * The edited tree is the one the widgets change; the reference tree is what the document holds, so the difference of the two is the edit
     * (`NodeFileEdits`). Both are made again by Sync() only when the document's revision moved, so a window that asks every frame reads nothing
     * and allocates nothing in a steady one. The selection is kept as a path, so it survives a remake and falls back to the root when the node is gone.
     */
    class NodeFileView {
    public:
        /// Makes both trees again when @p document is another than at the last call or its revision moved; true when it did. Never reads a file otherwise
        bool Sync(const NodeFileDocument& document);

        /// Drops the trees: the next Sync() makes them from the document, as after an edit the document did not take
        void Invalidate();

        /// Counts the remakes: a state that holds pointers into the trees (an open row, a selection) starts anew when it moves
        [[nodiscard]] uint64_t GetGeneration() const {
            return _generation;
        }

        /// Null before the document has been read
        [[nodiscard]] SceneNode* GetRoot() const {
            return _edited.Get();
        }
        [[nodiscard]] SceneNode* GetReferenceRoot() const {
            return _reference.Get();
        }

        /// The selected node of each tree; the root while none is selected
        [[nodiscard]] SceneNode* GetSelected() const {
            return _selected;
        }
        [[nodiscard]] SceneNode* GetSelectedReference() const {
            return _selectedReference;
        }

        /// Selects @p node of the edited tree; the root for null and for a node of no tree of this view
        void Select(const SceneNode* node);

        /// The node of the reference tree that stands where @p node of the edited tree does; null for a node that is in neither tree
        [[nodiscard]] SceneNode* FindReference(const SceneNode& node);

        /// True for @p node when it or a node above it, below the root, was expanded from a node file (`SceneNode::GetSourceRef`)
        [[nodiscard]] static bool IsInstance(const SceneNode& node);

        /// What `NodeFileDocument` takes for @p node, and for its @p component when given: the node's path below the root (none for the root), the type's name, the index among that type
        [[nodiscard]] static ContentAddress AddressOf(const SceneNode& node, const IComponent* component = nullptr);

    private:
        void Clear();
        /// Finds the selected path in both trees; the root of each when it is not there
        void FindSelection();

        const NodeFileDocument* _document = nullptr;
        uint64_t _revision = 0;
        uint64_t _generation = 0;
        IntrusivePtr<SceneNode> _edited;
        IntrusivePtr<SceneNode> _reference;
        SceneNode* _selected = nullptr;
        SceneNode* _selectedReference = nullptr;
        String _selectedPath;  // below the root; empty for the root
        String _path;          // kept so that a lookup in a steady frame allocates nothing
        String _segment;
    };

}  // namespace BECore
