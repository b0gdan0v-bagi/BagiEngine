#pragma once

#include <Widgets/SceneEditor/HierarchyModel.h>
#include <Widgets/SceneEditor/SceneSelection.h>

namespace BECore {

    /**
     * @brief What the hierarchy panel shows and asks for, owned by SceneEditorWidget (which keeps the selection and the navigation)
     *
     * The panel changes the scene only through one pending Operation per frame, applied after the walk of the tree. The fields from
     * @c clickedNode on are the answers the widget reads after Draw() and clears.
     */
    struct HierarchyState {
        SceneNode* selected = nullptr;      ///< the primary node of the selection; the widget keeps it equal to SceneSelection::Primary() after each Draw()
        SceneNode* renameTarget = nullptr;  ///< the row that shows a text field instead of its name
        char renameBuffer[HierarchyModel::kMaxNodeNameLength + 1] = {};
        bool renameFocus = false;  ///< the text field takes the keyboard focus on its first frame
        HierarchyModel::Operation pending;
        SceneNode* revealNode = nullptr;  ///< opened on the next walk, so a moved, copied or added node is seen
        Vector<SceneNode*> openNodes;     ///< opened on the next walk (a reveal request: the ancestors of the node); kept as a member for its capacity
        SceneNode* scrollTo = nullptr;    ///< the row scrolls into view on the next walk

        // The filter: matches stay with their ancestors, the rest is hidden
        char searchBuffer[HierarchyModel::kMaxNodeNameLength + 1] = {};
        String componentType;           ///< empty = any
        Vector<String> componentTypes;  ///< what the type combo offers, made again each time it opens
        bool typeComboOpen = false;
        HierarchyModel::FilterMatches filterMatches;  ///< made again by each draw with a filter on
        bool focusSearch = false;                     ///< Ctrl+F: the search box takes the keyboard focus
        SceneNode* dragNode = nullptr;                ///< the node being dragged, once found in the tree by the runtime id the payload holds

        // Answers to the widget
        SceneNode* clickedNode = nullptr;      ///< a row was clicked: the widget applies the click to its SceneSelection (@c clickModifiers) and clears this
        uint32_t clickModifiers = 0;           ///< the kSelectionModifier* bits held with that click
        bool deleteRequested = false;          ///< Delete, Backspace or the menu's Delete on a selected row: the widget deletes its whole selection and clears this
        bool nodeRemoved = false;              ///< a subtree is gone: the widget drops what it kept of the nodes (the UI selection)
        bool addNodeRequested = false;         ///< the widget opens its "Add Node" popup
        SceneNode* addNodeParent = nullptr;    ///< ... under this node, the root when null
        SceneNode* newNodeFileNode = nullptr;  ///< the widget opens its "New Node File" dialog for this node

        /// Forgets every pointer into the tree (the scene was replaced)
        void Reset();

        /// Forgets the pointers into the tree and what waits on them, and keeps the filter: nodes of this scene were taken out or made again
        void ForgetNodes();
    };

    namespace HierarchyPanel {

        /// The width of the column the Scene Editor draws the panel in, local and remote, in the font size
        inline constexpr float kColumnWidthInEm = 21.4f;

        /**
         * @brief Draws the "Hierarchy" section of any source into the current ImGui window: the search, the component filter and the tree. Needs a frame in progress
         *
         * A row the source can edit (IHierarchySource::EditableNode) also takes a drag, the context menu, the rename field and the eye and lock toggles; any other row only
         * takes a click. What the rows ask for waits in @p state, and nothing is applied here
         */
        void Draw(IHierarchySource& source, HierarchyState& state);

        /// The section for a scene of this process: the same, with F2 / Delete / Ctrl+D while the window is focused, the Add Node button and the change the panel asked for applied and recorded as a
        /// step of @p history. Needs a frame in progress. Every row of @p selection is highlighted; a click on a row only sets state.selected, clickedNode and clickModifiers (Ctrl or Cmd toggles,
        /// Shift adds), the widget changes the selection. F2 and Ctrl+D act on state.selected, the primary node, alone; a drag and the context menu on their row. Delete deletes nothing here:
        /// it asks for the whole selection (deleteRequested), as the menu's Delete does on a row of @p selection
        void Draw(Scene& scene, HierarchyState& state, const SceneSelection& selection, SceneEditHistory& history);

        /**
         * @brief Selects @p node and prepares the next Draw() to show it: its ancestors open, its row scrolls into view, a filter that hides it is cleared
         *
         * @p node is looked up in the tree of @p active by pointer and is never dereferenced before it is found. A request for another scene (@p scene is not
         * @p active), for null or for a node that is not in the tree changes nothing and gives false. A locked node is revealed like any other. Needs no frame.
         */
        bool Reveal(Scene& active, HierarchyState& state, const Scene* scene, const SceneNode* node);

        /// Clears the filter of @p state when it hides @p row of @p source
        void ClearHidingFilter(const IHierarchySource& source, HierarchyState& state, HierarchyRow row);

        /// Starts renaming @p node: its row shows a text field with the current name. Not a locked node (EditorFlags::Locked), nor the root, whose name no file holds,
        /// nor a node whose name the field cannot hold whole (a warning says so)
        void BeginRename(HierarchyState& state, SceneNode& node);

    }  // namespace HierarchyPanel

}  // namespace BECore
