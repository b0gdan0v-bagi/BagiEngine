#pragma once

#include <BECore/Edit/SceneEditCapture.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/ScenePick.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIElement.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/IWidget.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/RemoteEditor/RemoteSceneView.h>
#include <Widgets/SceneEditor/ComponentDefaults.h>
#include <Widgets/SceneEditor/FieldHelp.h>
#include <Widgets/SceneEditor/FieldTooltips.h>
#include <Widgets/SceneEditor/HierarchyPanel.h>
#include <Widgets/SceneEditor/ISceneEditorHost.h>
#include <Widgets/SceneEditor/SceneAssetDrop.h>
#include <Widgets/SceneEditor/SceneDialogEvents.h>
#include <Widgets/SceneEditor/SceneEditorEdits.h>
#include <Widgets/SceneEditor/SceneSelection.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/SceneEditor/SelectionHistory.h>
#include <Widgets/SceneEditor/UINodeFileSession.h>
#include <Widgets/SceneEditor/WorldPiecesSection.h>
#include <Widgets/Viewport/ViewportEvents.h>

namespace pugi {
    class xml_node;
}

namespace BECore {

    class ConfigManager;
    class ContentDocuments;
    class ControlService;
    class FileSystem;
    class NodeFileImages;
    class NodeFileSync;
    class PrefabOverridesInspector;
    class UICanvasComponent;
    struct FieldHelpSavedEvent;
    struct SceneEditAppliedEvent;
    struct SceneEditApplyingEvent;

    namespace ConfigEvents {
        struct ConfigChangedEvent;
        struct ConfigReloadFailedEvent;
    }  // namespace ConfigEvents

    namespace SceneEvents {
        struct SceneNodeEditedEvent;
        struct SceneSavedEvent;
        struct SceneStructureEditedEvent;
    }  // namespace SceneEvents

    /// The Scene Editor's entry of PanelCatalog, for @p panel
    [[nodiscard]] PanelCatalogEntry MakeSceneEditorCatalogEntry(IEditorPanel& panel);

    /**
     * @brief ImGui panel for live scene editing: the hierarchy tree on the left, the inspector of the selected node
     * and its components on the right. Edits apply at once, without staging. It is the `ISceneEditorHost` of the models of its panel assets.
     *
     * Undo, redo and the unsaved mark are `CoreManager::GetSceneEditHistory()`, which the widget keeps bound to the active scene.
     *
     * A Stop of the PlaySession makes every node of the scenes anew: the widget lets go of what it keeps of them before (ScenesWillRestoreEvent) and
     * after it selects again, by runtime id, what was selected at the Play. Objects made anew with no Stop come with the same events, and then it selects what
     * was selected before them. While the session blocks the Save, `scene.save` writes nothing and says why.
     *
     * In remote mode (`RemoteSessionRegistry::GetRemote`) it shows the attached program through `RemoteSceneView`, holds no node of the local scene
     * and ignores what would edit, undo or save it (`scene.save` saves the attached program's scene, by the program).
     */
    class SceneEditorWidget : public IWidget, public ISceneEditorHost, public IEditorPanel {
        BE_CLASS(SceneEditorWidget)
    public:
        SceneEditorWidget();
        /// Clears the editor flags (hidden, locked) of every scene, so Play mode is never left with a hidden node. A switch of the active scene clears nothing by itself
        ~SceneEditorWidget() override;

        bool Initialize(IDeserializer& deserializer) override;

        /// Save writes into @p manager instead of the program's, which a test must not make write a shipped file; it must outlive the widget
        void SetConfigManager(ConfigManager& manager) {
            _configManager = &manager;
        }

        /// The overrides of the instances are read against @p images in place of the program's, for a test whose scene was made from them; before Initialize, and they outlive the widget
        void SetNodeFileImages(NodeFileImages& images) {
            _nodeFileImages = &images;
        }

        /// An apply to a prefab writes the node files of @p documents and makes the instances follow through @p sync in place of the program's, for a test whose node files lie
        /// elsewhere; before Initialize, and they outlive the widget
        void SetNodeFileTargets(ContentDocuments& documents, NodeFileSync& sync) {
            _contentDocuments = &documents;
            _nodeFileSync = &sync;
        }

        /// The node files of New Node File, Add Node File and Save are read and written through @p fileSystem in place of the program's, for a test whose files lie elsewhere; before
        /// Initialize, and it outlives the widget
        void SetNodeFileSystem(const FileSystem& fileSystem) {
            _nodeFileSystem = &fileSystem;
        }

        /// `editor_selection` is registered on @p service in place of the program's, for a test that owns a `ControlService`; before Initialize, and it outlives the widget
        void SetControlService(ControlService& service) {
            _control = &service;
        }

        /// The scene and the node files with unsaved changes, for `editor_state` (`.claude/rules/control-editor-api.md`); nothing without an active scene
        void AppendDocuments(Vector<EditorDocumentState>& out);
        void Update() override;
        void Draw() override;

        [[nodiscard]] bool IsOpen() const override {
            return _open;
        }
        void SetOpen(bool open) override {
            _open = open;
        }

        [[nodiscard]] SceneInspectedNode GetInspected() const override;
        void RenameInspected(StringView name) override;
        void SetInspectedLayer(int32_t layer) override;
        [[nodiscard]] SceneSelectionRead ReadSelection() override;
        [[nodiscard]] bool IsNodeAlive(uint64_t id) const override;
        [[nodiscard]] bool SaveActiveScene() override;

    private:
        bool _open = true;  // the window's close button and its `view.*` command; a closed panel is skipped like a hidden dock tab
        /**
         * @brief The "UI elements" section of a node with a canvas: the element tree and the rect inspector of the selected element
         *
         * Edits the authored `style.rect` of the element, live, and sends UIRectEditEvent for each changed frame; undo takes it back with the rest of what the
         * canvas's card changed. Save writes the rect into the node file the node is an instance of when nothing else in the scene uses that file
         * (UINodeFileSession); otherwise, and for a node written in the scene file, the edit is saved in the scene file (an instance: as an `<elements>`
         * override). A `.ui.xml` is never edited. A drag of the element in the viewport (UIRectDragEvent) is noted for Save the same way, at its Commit (OnUIRectDrag).
         * @return true when an element changed
         */
        bool RenderUIElements(UICanvasComponent& canvas);

        /// One line under the "UI elements" title that says where the edit of the selected node goes on Save (its node file, or the scene file and why)
        void DrawUIFileStatus();

        /// Forgets the selected canvas element (the node changed or the scene was replaced)
        void ResetUISelection();
        /// Drops the selected element when the canvas of its node holds it no longer: a changed screen file (`UIDocumentHotReload`) makes the elements anew
        void DropRemovedUIElement();

        /**
         * @brief Runs `scene.save` (only with unsaved changes, so the Save button's command does nothing while it is disabled; in remote mode the program's),
         * `sceneEditor.reloadFromDisk` and `sceneEditor.saveOverDisk` (the local scene only), `edit.undo` and
         * `edit.redo` (StepEditHistory), `sceneEditor.addComponent` (asks for the Add Component dialog of the selected node, when it is alive and not locked) and the two steps through the selection
         * history
         */
        void OnCommand(const EditorCommandEvent& event);

        /// Takes back, or with @p redo repeats, one step of the edit history in the active scene; nothing in remote mode and while another document is the undo
        /// target (EditorUndoRegistry)
        void StepEditHistory(bool redo);

        /// Takes back what an open drag of the viewport has written, so that the steps meet what they were recorded over
        void OnSceneEditApplying(const SceneEditApplyingEvent& event);

        /**
         * @brief Answers an undo or a redo: the canvas rects that now differ from the saved scene wait for the node files again, and the node the step was on is selected and revealed
         *
         * The window is not brought to the front. After a change of the tree no kept pointer of a node or an element is used again.
         */
        void OnSceneEditApplied(const SceneEditAppliedEvent& event);

        /**
         * @brief Answers a client's change of what the adopted scene is made of: the nodes that are left stay selected, everything else kept of the tree is let go of, and the
         * selection and the UI element are announced anew before the call returns, so a subscriber drops its own pointers. The unsaved mark is the history's. Nothing in remote mode
         */
        void OnSceneStructureEdited(const SceneEvents::SceneStructureEditedEvent& event);

        /// Lets go of what the hierarchy panel, the UI element selection and the cards keep of the tree, and forgets what was announced, so the next announcement is made whatever it holds
        void ForgetTreePointers();

        /// Drops the selected nodes that are no longer in the adopted scene and makes the primary the selected one; false (nothing selected) when the adopted scene is not the active one or in remote
        /// mode
        bool PruneSelection();

        /// Replaces @p out with the runtime ids of the selected nodes of the adopted scene that are alive, the primary last; none in remote mode
        void CollectSelectedIds(Vector<uint64_t>& out);

        /// Notes for the node files the canvas rects of @p scene that differ from the saved scene by the edit history, and forgets them all when it has no unsaved changes
        void NoteUnsavedRects(Scene& scene);

        /// Notes the selection a Stop brings back
        void OnScenesCaptured();

        /// Lets go of every node, component and element of the scene and announces that nothing is selected, while they are all alive
        void OnScenesWillRestore();

        /// Selects and reveals what is left of the noted selection (a node the game made is gone after a Stop) and notes the unsaved canvas rects again
        void OnScenesRestored();

        /// Drops what was kept of another scene, once per replaced scene. Whatever selects from outside the draw calls it first: a window never drawn has adopted no
        /// scene, and its first draw would drop the selection
        void AdoptScene(Scene* scene);

        /// Selects and reveals the node of the previous, or with @p forward the next, entry of `_selectionHistory`; nothing without such a live node
        void StepSelectionHistory(bool forward);

        /// Selects @p node alone and reveals it in the hierarchy, when it is alive in @p scene; else does nothing
        void SelectRevealed(Scene& scene, const SceneNode* node);

        /// Answers SelectSceneNodeRequestEvent: selects and reveals the node when it is alive in the active scene, else does nothing
        void OnSelectRequest(const SelectSceneNodeRequestEvent& event);

        /// Answers SelectUIElementRequestEvent: like OnSelectRequest, and the element is shown in the "UI elements" section when it is still in the canvas of the node
        void OnSelectUIElementRequest(const SelectUIElementRequestEvent& event);

        /// Shows @p element (compared by pointer, so a stale one is safe) of the canvas of @p node in the "UI elements" section, when @p node is the primary selection and has a canvas
        void SelectUIElement(SceneNode& node, const UIElement* element);

        /// Answers a left click of the viewport in the Edit input mode: applies what FindClickTarget() gives with ApplyClick (Ctrl toggles, Shift adds, a plain click replaces the
        /// selection; a plain click on nothing clears it, with Ctrl or Shift a click on nothing changes nothing). The primary node is revealed like a request does, only if it stays
        /// selected. A hit on a canvas element also selects that element in the "UI elements" section
        void OnViewportClick(const ViewportEditClickEvent& event);

        /// The node or canvas element a click means: the topmost under it (ScenePick), a preview item standing for its zone. A repeated plain click, while the node the plain click
        /// before it gave is the only selected one, means the next node down the stack instead (NextInStack)
        [[nodiscard]] ScenePick::Hit FindClickTarget(Scene& scene, const ViewportEditClickEvent& event);

        /// Answers the Delete key of the viewport: DeleteSelection in the active scene, nothing in remote mode
        void OnViewportDelete(const ViewportDeleteRequestEvent& event);

        /**
         * @brief Deletes every selected node that may be deleted (not the root, not locked, not below another such node) as one step of the edit history, then drops the selection and the UI
         * element and announces both. With nothing to delete a toast says why
         */
        void DeleteSelection(Scene& scene);

        /// Answers the end of a rubber-band drag: the nodes the box touches (ScenePick::PickInRect) replace the selection, or are added to it with Ctrl or Shift
        void OnViewportBoxSelect(const ViewportBoxSelectEvent& event);

        /**
         * @brief Answers a content file dropped onto the viewport: AddSceneNodeOfAsset puts its node into the active scene at the pointer, as a step of the edit
         * history, and the node is selected and revealed. A file that makes no node is one error line
         */
        void OnViewportAssetDrop(const ViewportAssetDropEvent& event);

        /// Adds the node of @p drop to @p scene as one step of the edit history and selects and reveals it: the part of the drop that the row `sceneEditor.addNodeFile` shares
        [[nodiscard]] std::expected<SceneNode*, String> AddNodeOfAsset(Scene& scene, const SceneAssetDrop& drop);

        /// The active scene when a node file may be made in it; else null, with the reason as one toast and the same sentence in the log (an agent reads it with `log_since`).
        /// Refused in remote mode, while the play session holds the scenes and without a scene
        [[nodiscard]] Scene* FindSceneForNodeFileRow(StringView row);

        /// `sceneEditor.addNodeFile`: the node file @p ref as an instance at the top of the active scene, where the file puts it, selected and revealed
        void AddNodeFile(StringView ref);

        /// `sceneEditor.selectNode`: the node at @p path of the active scene is selected and revealed, as a SelectSceneNodeRequestEvent does; a path with no node
        /// behind it is one toast and a warning
        void SelectNodeByPath(StringView path);

        /// `sceneEditor.newNodeFile`: the primary selected node becomes the node file @p ref and an instance of it, one step; without a @p ref the dialog opens for it
        void NewNodeFile(StringView ref);

        /// Answers the New Node File dialog's OK: selects and reveals the instance that took the node's place
        void OnNodeFileMade(const SceneNodeFileMadeEvent& event);

        [[nodiscard]] const FileSystem& NodeFileSystem() const;
        [[nodiscard]] NodeFileLoader MakeNodeFileLoader() const;

        /// Lets go of what was kept of the tree, which lost a node to a node file, and selects and reveals @p instance
        void SelectReplacement(Scene& scene, const SceneNode& instance);

        /// Answers a gizmo drag: the transforms are captured at Begin, ahead of the first write, a Commit records the drag as one step and a Cancel records nothing
        void OnTransformEdit(const NodeTransformEditEvent& event);
        /// The same for a drag of a collider handle
        void OnColliderEdit(const ColliderEditEvent& event);
        /// The same for a drag of the handle of a rope's pin
        void OnRopeEdit(const RopeEditEvent& event);
        void OnSceneEdited(const SceneEditedEvent& event);
        /// A field a control client wrote is unsaved like one the inspector edits, unless Save leaves its node out
        void OnNodeEdited(const SceneEvents::SceneNodeEditedEvent& event);
        /// A control client saved the active scene, so nothing of it is unsaved, unless canvas edits still wait to go into their node files, which only this Save writes
        void OnSceneSaved(const SceneEvents::SceneSavedEvent& event);

        /// A change of a field help file is read at once, so the next tooltip shows it. One of SceneConfig is only noted for FollowSceneConfig()
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);
        /// SceneConfig on disk cannot be read: the next Update shows the scene as changed
        void OnConfigReloadFailed(const ConfigEvents::ConfigReloadFailedEvent& event);

        /**
         * @brief Takes in a noted change of SceneConfig (ReloadUneditedScenes) and finds anew, only when something was noted or the active scene is
         * another one, whether the active scene is changed on disk. The reload waits for a Stop and for the end of a drag or an edit group
         */
        void FollowSceneConfig();

        /// Loads every scene again that SceneConfig holds otherwise than it was loaded or saved and that has no unsaved edit, with a toast each
        void ReloadUneditedScenes();

        /// `sceneEditor.reloadFromDisk`: reads SceneConfig and loads the active scene from it, dropping its edits; a file that cannot be read keeps them
        void ReloadActiveSceneFromDisk();
        void OnFieldHelpSaved(const FieldHelpSavedEvent& event);

        /// Answers the Add Node dialog: the new node is revealed and becomes the selection, when the scene is the active one
        void OnNodeAdded(const SceneNodeAddedEvent& event);

        /// Answers a drag of a canvas element in the viewport: the canvas is captured at Begin, a Change is a UIRectEditEvent like the inspector's and tells whether the layout
        /// kept the spec exact, a Commit records the drag as one step and notes the element for the Save, a Cancel records nothing and forgets the inexact mark
        void OnUIRectDrag(const UIRectDragEvent& event);

        /// Brings the selection and HierarchyState::selected back in line after the hierarchy panel or a handler changed one of them: applies the clicked row, drops the nodes
        /// that are no longer in the tree, takes a node that only HierarchyState::selected names (a created, duplicated or revealed one) as the whole selection, and makes the
        /// primary node the selected one
        void SyncSelection(Scene& scene);

        /// Sends SceneNodeSelectedEvent when the primary node (or the scene it belongs to) differs from the last one announced, and SceneSelectionChangedEvent when the set does
        void AnnounceSelection(const Scene* scene);

        /// Sends UIElementSelectedEvent when the (node, element) pair of the "UI elements" selection, or its scene, differs from the last one announced
        void AnnounceUIElement(const Scene* scene);

        /// The breadcrumbs of the primary node at the top of the inspector, nothing without a selection; a click on an ancestor selects and reveals it
        void DrawSelectionPath(Scene& scene);

        /// Takes what the hierarchy panel asked for in the last Draw(): the forgotten UI selection of a removed subtree, the deletion of the selection, the
        /// "Add Node" dialog (asked of `SceneDialogsModel` by SceneAddNodeRequestEvent)
        void ApplyHierarchyAnswers(Scene& scene);

        /// Lets go of the nodes of the local scene and tells the other panels so: the editor has entered remote mode
        void ForgetLocalSelection();

        [[nodiscard]] ConfigManager& Configs() const;

        /// The slot `sceneComponents` of the inspector bar: for a node at or below an instance of a node file, while the scenes are edited, the section "Prefab
        /// overrides" (PrefabOverridesInspector); then a card per component of the selected node (ComponentCard) with the "UI elements" section and the
        /// inspectors in it, disabled for a locked node; in remote mode the list of `RemoteSceneView`. Drawn directly when no inspector bar is registered, so a game
        /// without its asset line keeps the component list. What a card changes and its "Remove" are steps of the edit history (SceneEditorEdits)
        void DrawComponents();
        /// Opens or closes the piece as its world's card asked
        void ApplyWorldPieceRequest(const WorldStreamingComponent& world, const WorldPieceRequest& request);

        /// Does what was clicked in the overrides section, on a reset arrow of a prefab field or in a card's menu of @p node, the inspected one (a revert, or an apply to
        /// the prefab with a toast of what it did), and lets go of what a change of the tree removed or made anew: the nodes that are left stay selected, and the
        /// selection and the UI element are announced anew
        void ApplyPrefabRequest(SceneNode& node);

        /**
         * @brief Writes the pending canvas rects into their node files (UINodeFileSession), then saves the active scene with SaveSceneToConfig; the unsaved mark stays when that fails. Not to be
         * called while the PlaySession blocks the Save: the node files would get what the game did. A refusal is one error toast with its reason
         *
         * @return whether the scene file was written; false for no active scene
         */
        bool SaveScene(SceneSaveMode mode = SceneSaveMode::Compare);

        /// The saver of the source of `editor_state`: the scene, or the node files that wait for a clean one
        void SaveDocument(StringView id);

        /// The primary node when the active scene is the one the selection belongs to and the node is alive in its tree, else null; null in remote mode. The models of the
        /// panel assets are updated before this widget, so its own Update has not yet dropped a node that died or a scene that was replaced
        [[nodiscard]] SceneNode* FindInspected() const;

        HierarchyState _hierarchy;  // the primary node, the rename and the pending tree edit of the hierarchy panel
        SceneSelection _selection;  // every selected node; its primary is `_hierarchy.selected`
        SelectionHistory _selectionHistory;
        SceneEditorEdits _edits;
        FocusArrival _focusArrival;
        SceneEditCapture _gizmoCapture;               // open between the Begin and the end of a gizmo drag
        SceneEditCapture _rectCapture;                // the same for a drag of a canvas element
        SceneEditCapture _colliderCapture;            // the same for a drag of a collider handle
        SceneEditCapture _ropeCapture;                // the same for a drag of the handle of a rope's pin
        Optional<Vector<uint64_t>> _selectionAtPlay;  // noted when the scenes were captured; none for a widget made during a Play
        Vector<uint64_t> _selectionToRestore;         // between the two restore events
        ComponentDefaults _componentDefaults;
        FieldHelp _fieldHelp;
        FieldTooltips _fieldTooltips{_fieldHelp, _componentDefaults};
        UniquePtr<PrefabOverridesInspector> _prefabOverrides;  // made by Initialize
        ContentDocuments* _contentDocuments = nullptr;         // null: the program's
        NodeFileSync* _nodeFileSync = nullptr;                 // null: the program's
        NodeFileImages* _nodeFileImages = nullptr;             // null: the program's
        Vector<SceneNode*> _boxHits;                           // the nodes of a rubber band, kept for its capacity
        Vector<ScenePick::Hit> _clickHits;                     // what lies under a click, kept for its capacity
        Vector<SceneNode*> _clickStack;                        // the nodes a repeated click goes through, the same
        uint64_t _clickedNodeId = 0;                           // the runtime id of the node the last plain click gave
        Vector<SceneNode*> _pathAncestors;                     // the same for the breadcrumbs
        Vector<SceneNode*> _announcedNodes;                    // what SceneSelectionChangedEvent last told
        const Scene* _announcedNodesScene = nullptr;
        HierarchyModel::SelectionTracker _announcedSelection;  // what SceneNodeSelectedEvent last told
        Scene* _lastScene = nullptr;                           // the scene the selection belongs to: a replaced scene drops it
        SceneNode* _uiSelectionNode = nullptr;                 // the node whose canvas `_selectedUIElement` belongs to
        IntrusivePtr<UIElement> _selectedUIElement;            // held, so that a tree edit cannot leave it dangling
        UINodeFileSession _uiFileSession;                      // the elements changed since the last save, whose rects go into their node files
        const FileSystem* _nodeFileSystem = nullptr;           // null: the program's
        RemoteSceneView _remoteView;
        bool _showsRemote = false;                  // the local selection was dropped for the remote mode that is on
        const Scene* _diskCheckedScene = nullptr;   // the scene `_changedOnDisk` was found for; compared, never dereferenced
        bool _sceneConfigChanged = false;           // SceneConfig was read anew and its scenes are not yet followed
        bool _recheckDisk = false;                  // `_changedOnDisk` may be stale
        bool _changedOnDisk = false;                // the file holds the active scene otherwise than it was loaded or saved
        ConfigManager* _configManager = nullptr;    // null: the program's
        ControlService* _control = nullptr;         // null: the program's; where `editor_selection` and the field help are registered
        IntrusivePtr<UIElement> _inexactUIElement;  // the element whose last edit the layout limits kept from being exact (the inspector warns)
        bool _focusRequested = false;               // a reveal was asked for: the window comes to the front on the next Update (never inside the event), so a background dock tab shows the hierarchy

        // What UIElementSelectedEvent last told: compared, never dereferenced
        const Scene* _announcedUIScene = nullptr;
        const SceneNode* _announcedUINode = nullptr;
        const UIElement* _announcedUIElement = nullptr;

        EditorDocumentsHandle _documents;   // the source of `editor_state`, ends with the widget
        SceneEditorHostHandle _hostHandle;  // ends with the widget, so a model never reaches a dead one
        bool _controlRegistered = false;
        PanelSlotHandle _componentsSlot;  // the same for the inspector bar's slot
        EditorPanelHandle _panelHandle;   // the workspaces open and close the panel through it
        PanelCatalogHandle _catalogHandle;
    };

}  // namespace BECore
