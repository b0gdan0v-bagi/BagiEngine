#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/SceneEditor/HierarchySource.h>
#include <cstdint>

namespace BECore {

    class NodeFileView;
    class SceneNode;

    /**
     * @brief The tree of the edited node of a `NodeFileView`, for the hierarchy panel: read-only, a click selects the node in the view
     *
     * The rows are made again by Update() when the view was, so a steady frame reads them and allocates nothing. A row is named to ImGui by the hash of its
     * node's path, so open rows stay open over the remake the view does after every edit. The root row is the node of the file.
     */
    class NodeFileHierarchySource final : public IHierarchySource {
    public:
        explicit NodeFileHierarchySource(NodeFileView& view) : _view(view) {}

        /// Makes the rows again when the view was made again since the last call; true when it did. Call it between the view's Sync() and the panel's Draw()
        bool Update();

        /// The node a click chose and the view has not been told of, or null; the click is forgotten. Not applied here, because the owner may have an edit to
        /// write first, which is made to the node that is selected now
        [[nodiscard]] SceneNode* TakeClicked() {
            SceneNode* const clicked = _clicked;
            _clicked = nullptr;
            return clicked;
        }

        [[nodiscard]] HierarchyRow GetRoot() const override;
        [[nodiscard]] size_t GetChildCount(HierarchyRow row) const override;
        [[nodiscard]] HierarchyRow GetChild(HierarchyRow row, size_t index) const override;
        [[nodiscard]] const char* GetName(HierarchyRow row) const override;
        [[nodiscard]] const char* GetIcon(HierarchyRow row) const override;
        [[nodiscard]] const void* GetId(HierarchyRow row) const override;

        [[nodiscard]] bool IsHidden(HierarchyRow /*row*/) const override {
            return false;
        }

        [[nodiscard]] bool HasComponent(HierarchyRow row, StringView type) const override;
        void CollectComponentTypes(Vector<String>& out) const override;
        [[nodiscard]] bool IsSelected(HierarchyRow row) const override;
        void Click(HierarchyRow row, uint32_t modifiers) override;

        [[nodiscard]] SceneNode* EditableNode(HierarchyRow /*row*/) const override {
            return nullptr;
        }

        /// The root is open in the walk after the first rows were made, so the nodes of a file show at once; the person closes it as any row
        [[nodiscard]] bool IsOnRevealPath(HierarchyRow row) const override {
            return _opening && row.handle == &_rows[0];
        }

    private:
        struct Row {
            SceneNode* node = nullptr;
            uintptr_t id = 0;
            Vector<uint32_t> children;  // indices into `_rows`
        };

        /// Appends the row of @p node, and below it the rows of its children; the index of the row
        uint32_t AddRow(SceneNode& node);
        [[nodiscard]] HierarchyRow HandleOf(uint32_t index) const {
            return {const_cast<Row*>(&_rows[index])};
        }
        [[nodiscard]] static const Row& RowOf(HierarchyRow row) {
            return *static_cast<const Row*>(row.handle);
        }

        NodeFileView& _view;
        uint64_t _generation = 0;
        bool _opened = false;   // the root has been asked to open once
        bool _opening = false;  // the walk of this frame asks it
        Vector<Row> _rows;      // the root first; kept as a member so a remake finds its capacity
        SceneNode* _clicked = nullptr;
        String _path;  // of the node a row is made for
    };

}  // namespace BECore
