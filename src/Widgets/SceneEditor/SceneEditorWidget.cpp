#include "SceneEditorWidget.h"

#include <BECore/Board/BoardPreview.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditEvents.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileEdit/NodeFileFromNode.h>
#include <BECore/Scene/NodeFileEdit/NodeFileReplace.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/ScenePick.h>
#include <BECore/Scene/Streaming/WorldStreamingComponent.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <Events/ConfigEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneEditorWidget.gen.hpp>
#include <Physics/Components/ColliderComponent.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Feedback/TouchFlashDraw.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/FieldDrawers/FieldDrawers.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/Breadcrumbs.h>
#include <Widgets/SceneEditor/ComponentCard.h>
#include <Widgets/SceneEditor/ComponentInspectors.h>
#include <Widgets/SceneEditor/EditorSelectionControl.h>
#include <Widgets/SceneEditor/FieldHelpControl.h>
#include <Widgets/SceneEditor/FieldHelpEvents.h>
#include <Widgets/SceneEditor/HierarchyPanel.h>
#include <Widgets/SceneEditor/ImGuiPropertyVisitor.h>
#include <Widgets/SceneEditor/PrefabOverridesInspector.h>
#include <Widgets/SceneEditor/SceneAssetDrop.h>
#include <Widgets/SceneEditor/SceneDialogEvents.h>
#include <Widgets/SceneEditor/SceneEditorDocuments.h>
#include <Widgets/SceneEditor/SceneEditorSplit.h>
#include <Widgets/SceneEditor/UIEditEvents.h>
#include <Widgets/SceneEditor/UIRectInspector.h>
#include <Widgets/SceneEditor/WorldPieceEdit.h>
#include <Widgets/Viewport/ViewportDragScene.h>
#include <Widgets/Viewport/ViewportGizmos.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {
        constexpr float kUITreeHeight = 160.0f;
        constexpr float kDefaultWindowWidth = 1000.0f;  ///< until a layout holds the window's size
        constexpr float kDefaultWindowHeight = 600.0f;
        constexpr StringView kSaveFailedText = "Scene save failed";
        constexpr StringView kNodeFilesNotWrittenText = "Scene saved; some node files were not written (see log)";
        constexpr StringView kSaveBlockedText = "Stop the app first: a scene is not saved while it plays";
        constexpr StringView kReloadBlockedText = "Stop the app first: a scene is not loaded again while it plays";
        constexpr StringView kUnreadableConfigText = "SceneConfig cannot be read, the scene stays as it is";
        constexpr StringView kToolbarAsset = "SceneEditorToolbarPanel";
        constexpr StringView kInspectorAsset = "SceneInspectorPanel";
        constexpr StringView kComponentsSlot = "sceneComponents";

        /// The session while the editor shows an attached program instead of the local scene, else null
        RemoteSession* FindRemote() {
            return RemoteSessionRegistry::GetInstance().GetRemote();
        }

        /// What holds the unsaved mark of the local scene and the steps back to its saved state
        SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

        /// The drag may be of a scene that was left by a switch, which still gets back what a step wrote under it
        void CancelDragEdit(const Scene* dragged, SceneEditCapture& capture) {
            if (Scene* const scene = FindDragScene(FindActiveScene(), dragged)) {
                History().CancelEdit(*scene, capture);
            }
            capture.Release();
        }

        /// The serialized field of a canvas that an edit of an element's rect writes
        constexpr StringView kCanvasElementsField = "elements";

        /// What the history calls the step of a gizmo drag over @p edits, which is not empty
        String TransformStepLabel(Span<const NodeTransformEdit> edits) {
            if (edits.size() == 1) {
                return "Transform {}"_format(edits.front().node->GetName().CStr());
            }
            return "Transform {} nodes"_format(edits.size());
        }

        /// A drag of a collider handle is the user's edit of the sizes it changed, so their marks go
        void DismissResizedFieldMarks(const ColliderEditEvent& event) {
            const ColliderDimensions& before = event.before;
            const ColliderDimensions& after = event.after;
            const struct {
                StringView name;
                bool changed;
            } fields[] = {{"size", before.size != after.size}, {"radius", before.radius != after.radius}, {"height", before.height != after.height}};
            for (const auto& field : fields) {
                if (field.changed) {
                    TouchHighlights::GetInstance().Dismiss(event.node->GetRuntimeId(), event.component->GetTypeMeta().typeName, field.name);
                }
            }
        }

        /// A drag of the gizmo is the user's edit of the fields it moved, so their marks go
        void DismissMovedFieldMarks(const NodeTransformEdit& edit) {
            const IComponent* const transform = edit.node->FindTransform();
            if (transform == nullptr) {
                return;
            }
            const IComponent* const rect = edit.node->FindRect();
            const NodeGeometry& before = edit.storedBefore;
            const NodeGeometry& after = edit.storedAfter;
            struct MovedField {
                const IComponent* holder;
                StringView name;
                bool moved;
            };
            const MovedField fields[] = {{transform, "x", before.position.x != after.position.x},
                                         {transform, "y", before.position.y != after.position.y},
                                         {rect, "width", before.size.x != after.size.x},
                                         {rect, "height", before.size.y != after.size.y},
                                         {transform, "rotation", before.rotation != after.rotation}};
            for (const MovedField& field : fields) {
                if (field.holder != nullptr && field.moved) {
                    TouchHighlights::GetInstance().Dismiss(edit.node->GetRuntimeId(), field.holder->GetTypeMeta().typeName, field.name);
                }
            }
        }
    }  // namespace

    PanelCatalogEntry MakeSceneEditorCatalogEntry(IEditorPanel& panel) {
        PanelCatalogEntry entry;
        entry.id = EditorPanelIds::kSceneEditor;
        entry.window = kSceneEditorWindowName;
        entry.label = "Scene";
        entry.icon = "list-tree";
        entry.command = EditorCommandIds::kViewSceneEditor.View();
        entry.place = PanelPlace::Left;
        entry.pin = 1;
        entry.panel = &panel;
        entry.description = "The hierarchy of the scene and the inspector of the selected node";
        entry.category = EditorCommandCategoryTitle(EditorCommandCategory::Scene);
        entry.width = kDefaultWindowWidth;
        entry.height = kDefaultWindowHeight;
        return entry;
    }

    SceneEditorWidget::SceneEditorWidget() = default;

    SceneEditorWidget::~SceneEditorWidget() {
        if (_controlRegistered) {
            UnregisterEditorSelectionControl(*_control);
            UnregisterFieldHelpControl(*_control);
        }
        if (SceneManager* const sceneManager = CoreManager::FindSceneManager()) {
            sceneManager->ClearEditorFlags();
        }
    }

    bool SceneEditorWidget::Initialize(IDeserializer& /*deserializer*/) {
        Subscribe<EditorCommandEvent, &SceneEditorWidget::OnCommand>(this);
        Subscribe<SelectSceneNodeRequestEvent, &SceneEditorWidget::OnSelectRequest>(this);
        Subscribe<SelectUIElementRequestEvent, &SceneEditorWidget::OnSelectUIElementRequest>(this);
        Subscribe<ViewportEditClickEvent, &SceneEditorWidget::OnViewportClick>(this);
        Subscribe<ViewportBoxSelectEvent, &SceneEditorWidget::OnViewportBoxSelect>(this);
        Subscribe<ViewportAssetDropEvent, &SceneEditorWidget::OnViewportAssetDrop>(this);
        Subscribe<ViewportDeleteRequestEvent, &SceneEditorWidget::OnViewportDelete>(this);
        Subscribe<NodeTransformEditEvent, &SceneEditorWidget::OnTransformEdit>(this);
        Subscribe<ColliderEditEvent, &SceneEditorWidget::OnColliderEdit>(this);
        Subscribe<RopeEditEvent, &SceneEditorWidget::OnRopeEdit>(this);
        Subscribe<SceneEditedEvent, &SceneEditorWidget::OnSceneEdited>(this);
        Subscribe<SceneEvents::SceneNodeEditedEvent, &SceneEditorWidget::OnNodeEdited>(this);
        Subscribe<SceneEvents::SceneSavedEvent, &SceneEditorWidget::OnSceneSaved>(this);
        Subscribe<SceneEvents::SceneStructureEditedEvent, &SceneEditorWidget::OnSceneStructureEdited>(this);
        Subscribe<SceneNodeAddedEvent, &SceneEditorWidget::OnNodeAdded>(this);
        Subscribe<SceneNodeFileMadeEvent, &SceneEditorWidget::OnNodeFileMade>(this);
        Subscribe<UIRectDragEvent, &SceneEditorWidget::OnUIRectDrag>(this);
        Subscribe<SceneEditApplyingEvent, &SceneEditorWidget::OnSceneEditApplying>(this);
        Subscribe<SceneEditAppliedEvent, &SceneEditorWidget::OnSceneEditApplied>(this);
        Subscribe<ScenesCapturedEvent, &SceneEditorWidget::OnScenesCaptured>(this);
        Subscribe<ScenesWillRestoreEvent, &SceneEditorWidget::OnScenesWillRestore>(this);
        Subscribe<ScenesRestoredEvent, &SceneEditorWidget::OnScenesRestored>(this);
        Subscribe<ConfigEvents::ConfigChangedEvent, &SceneEditorWidget::OnConfigChanged>(this);
        Subscribe<ConfigEvents::ConfigReloadFailedEvent, &SceneEditorWidget::OnConfigReloadFailed>(this);
        Subscribe<FieldHelpSavedEvent, &SceneEditorWidget::OnFieldHelpSaved>(this);
        _fieldHelp.Reload();
        _prefabOverrides = MakeUnique<PrefabOverridesInspector>(_nodeFileImages != nullptr ? *_nodeFileImages : CoreManager::GetNodeFileImages(),
                                                                _contentDocuments != nullptr ? *_contentDocuments : CoreManager::GetContentDocuments(),
                                                                _nodeFileSync != nullptr ? *_nodeFileSync : CoreManager::GetNodeFileSync());
        _documents = CoreManager::GetEditorDocuments().Add([this](Vector<EditorDocumentState>& out) { AppendDocuments(out); }, [this](StringView id) { SaveDocument(id); });
        _hostHandle = SceneEditorHostRegistry::GetInstance().Register(*this);
        if (_control == nullptr) {
            _control = &CoreManager::GetControlService();
        }
        RegisterEditorSelectionControl(*_control);
        RegisterFieldHelpControl(*_control, _fieldHelp);
        _controlRegistered = true;
        _componentsSlot = PanelSlots::GetInstance().Register(kComponentsSlot, [this] {
            // Not under the node's id the bar is drawn with: which cards are open stays from node to node
            ImGui::PushOverrideID(ImGui::GetCurrentWindow()->GetID("##sceneComponents"));
            DrawComponents();
            ImGui::PopID();
        });
        _panelHandle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kSceneEditor, *this);
        _catalogHandle = PanelCatalog::GetInstance().Register(MakeSceneEditorCatalogEntry(*this));
        return true;
    }

    void SceneEditorWidget::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        if (FieldHelp::IsHelpConfig(event.name)) {
            _fieldHelp.Reload();
        }
        if (event.name == ConfigNames::scene) {
            // Never a reload from here: the event may come from inside a save or a panel that holds the scene, whose nodes a reload makes anew
            _sceneConfigChanged = _sceneConfigChanged || event.cause != ConfigEvents::ConfigChangeCause::Saved;
            _recheckDisk = true;
        }
    }

    void SceneEditorWidget::OnConfigReloadFailed(const ConfigEvents::ConfigReloadFailedEvent& event) {
        if (event.name == ConfigNames::scene) {
            _recheckDisk = true;
        }
    }

    void SceneEditorWidget::FollowSceneConfig() {
        const bool editUnderWay = _gizmoCapture.IsOpen() || _rectCapture.IsOpen() || _colliderCapture.IsOpen() || _ropeCapture.IsOpen() || History().GetOpenGroup() != nullptr;
        if (_sceneConfigChanged && CoreManager::GetPlaySession().IsEditing() && !editUnderWay) {
            _sceneConfigChanged = false;
            ReloadUneditedScenes();
        }
        const Scene* const active = FindActiveScene();
        if (_recheckDisk || active != _diskCheckedScene) {
            _recheckDisk = false;
            _diskCheckedScene = active;
            _changedOnDisk = active != nullptr && (SceneSourceChanged(Configs(), *active) || Configs().GetConfigDiskState(ConfigNames::scene) != ConfigDiskState::Same);
        }
    }

    void SceneEditorWidget::ReloadUneditedScenes() {
        SceneManager* const manager = CoreManager::FindSceneManager();
        if (manager == nullptr) {
            return;
        }
        const XmlNode root = Configs().GetConfig(ConfigNames::scene);
        for (const IntrusivePtr<Scene>& scene : manager->GetScenes()) {
            // The rects that wait for a node file are the active scene's alone
            const bool edited = History().IsDirty(*scene) || (scene.Get() == manager->GetActiveScene() && _uiFileSession.PendingCount() > 0);
            const PoolString name = scene->GetName();
            // A scene the file holds no longer stays as it is: there is nothing to load
            if (!edited && SceneSourceChanged(Configs(), *scene) && FindSceneElement(root.GetPugiNode(), name.ToStringView()) && ReloadSceneFromConfig(*manager, name)) {
                EditorToastEvent::Emit(ToastLevel::Info, "Scene '{}' was loaded again: SceneConfig changed on disk"_format(name.ToStringView()));
            }
        }
    }

    void SceneEditorWidget::ReloadActiveSceneFromDisk() {
        SceneManager* const manager = CoreManager::FindSceneManager();
        const Scene* const scene = FindActiveScene();
        if (manager == nullptr || scene == nullptr) {
            return;
        }
        if (!CoreManager::GetPlaySession().IsEditing()) {
            EditorToastEvent::Emit(ToastLevel::Warning, kReloadBlockedText);
            return;
        }
        const PoolString name = scene->GetName();
        if (!Configs().ReloadConfig(ConfigNames::scene)) {
            EditorToastEvent::Emit(ToastLevel::Error, kUnreadableConfigText);
        } else if (!ReloadSceneFromConfig(*manager, name)) {
            EditorToastEvent::Emit(ToastLevel::Error, "Scene '{}' cannot be loaded from SceneConfig, the log says why"_format(name.ToStringView()));
        }
        _recheckDisk = true;
    }

    void SceneEditorWidget::OnFieldHelpSaved(const FieldHelpSavedEvent& /*event*/) {
        _fieldHelp.Reload();
    }

    SceneNode* SceneEditorWidget::FindInspected() const {
        if (FindRemote() != nullptr) {
            return nullptr;
        }
        Scene* const scene = FindActiveScene();
        if (scene == nullptr || scene != _lastScene || _hierarchy.selected == nullptr) {
            return nullptr;
        }
        return HierarchyModel::FindNode(scene->GetRootNode(), _hierarchy.selected);
    }

    SceneInspectedNode SceneEditorWidget::GetInspected() const {
        if (RemoteSession* const remote = FindRemote()) {
            return RemoteSceneView::Inspect(*remote);
        }
        SceneInspectedNode inspected;
        Scene* const scene = FindActiveScene();
        inspected.hasScene = scene != nullptr;
        inspected.dirty = scene != nullptr && History().IsDirty(*scene);
        inspected.changedOnDisk = _changedOnDisk;
        inspected.saveBlocked = CoreManager::GetPlaySession().IsSaveBlocked();
        if (const SceneNode* const node = FindInspected()) {
            inspected.hasSelection = true;
            inspected.selectionCount = _selection.Count();
            inspected.locked = node->HasEditorFlag(EditorFlags::Locked);
            inspected.generated = HierarchyModel::IsRefusedAsGenerated(*node);
            inspected.structureRefusal = HierarchyModel::ComponentRefusal(*node);
            inspected.structureReadOnly = !inspected.structureRefusal.empty();
            // A scene file holds the root's children alone, and the history takes neither of these two edits of it
            inspected.nameReadOnly = node == &_lastScene->GetRootNode() || inspected.generated;
            inspected.layerReadOnly = inspected.nameReadOnly;
            inspected.name = node->GetName().ToStringView();
            inspected.layer = node->GetLayer();
            inspected.sourceRef = node->GetSourceRef();
        }
        return inspected;
    }

    void SceneEditorWidget::RenameInspected(StringView name) {
        SceneNode* const node = FindInspected();
        if (node == nullptr || !HierarchyModel::EditRefusal(*node).empty()) {
            return;
        }
        _edits.RenameNode(*_lastScene, *node, PoolString::Intern(name));
    }

    void SceneEditorWidget::SetInspectedLayer(int32_t layer) {
        if (RemoteSession* const remote = FindRemote()) {
            RemoteSceneView::SetLayer(*remote, layer);
            return;
        }
        SceneNode* const node = FindInspected();
        if (node == nullptr || !HierarchyModel::EditRefusal(*node).empty()) {
            return;
        }
        _edits.SetNodeLayer(*_lastScene, *node, layer);
    }

    void SceneEditorWidget::AppendDocuments(Vector<EditorDocumentState>& out) {
        if (Scene* const scene = FindActiveScene()) {
            const size_t first = out.size();
            AppendSceneDocuments(out, Configs(), *scene, History().IsDirty(*scene), _uiFileSession);
            // What SaveActiveScene() refuses
            const bool blocked = FindRemote() != nullptr || CoreManager::GetPlaySession().IsSaveBlocked();
            for (size_t i = first; i < out.size(); ++i) {
                out[i].blocked = blocked;
            }
            if (const SceneManager* const manager = CoreManager::FindSceneManager()) {
                AppendLeftSceneDocuments(out, Configs(), manager->GetScenes(), *scene, History());
            }
        }
    }

    void SceneEditorWidget::SaveDocument(StringView id) {
        // A dirty scene is written for its own row alone, which EditorDocuments may hold back; that save takes the pending elements with it
        Scene* const scene = FindActiveScene();
        if (DocumentIdName(EditorDocumentKind::Scene, id) || (scene != nullptr && !History().IsDirty(*scene) && _uiFileSession.PendingCount() > 0)) {
            // False leaves the rows dirty, which is all the caller of SaveAll needs to know
            static_cast<void>(SaveActiveScene());
        }
    }

    void SceneEditorWidget::OnCommand(const EditorCommandEvent& event) {
        if (event.commandId == EditorCommandIds::kViewSceneEditor && (_open || !RefusePanelInLayout(EditorPanelIds::kSceneEditor, "Scene Editor"))) {
            IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
            if (!_open || host == nullptr || !host->BringCoveredPanelToFront(EditorPanelIds::kSceneEditor)) {
                _open = !_open;
            }
        }
        // The same rule as the Save button: nothing to save while there are no unsaved changes, and nothing while the game plays on the scene
        if (event.commandId == EditorCommandIds::kSceneSave) {
            if (RemoteSession* const remote = FindRemote()) {
                RemoteSceneView::Save(*remote);
            } else if (CoreManager::GetPlaySession().IsSaveBlocked()) {
                // Told also with nothing unsaved: the chord would otherwise seem to have saved
                EditorToastEvent::Emit(ToastLevel::Warning, kSaveBlockedText);
            } else if (Scene* const scene = FindActiveScene(); scene != nullptr && History().IsDirty(*scene)) {
                SaveScene();
            }
        }
        if (event.commandId == EditorCommandIds::kSceneEditorReloadFromDisk && FindRemote() == nullptr) {
            ReloadActiveSceneFromDisk();
        }
        if (event.commandId == EditorCommandIds::kSceneEditorSaveOverDisk && FindRemote() == nullptr) {
            if (CoreManager::GetPlaySession().IsSaveBlocked()) {
                EditorToastEvent::Emit(ToastLevel::Warning, kSaveBlockedText);
            } else {
                // So the other scenes of the file are kept as they are now; a file that cannot be read is written over whole
                static_cast<void>(Configs().ReloadConfig(ConfigNames::scene));
                SaveScene(SceneSaveMode::Overwrite);
            }
        }
        if (event.commandId == EditorCommandIds::kEditUndo) {
            StepEditHistory(false);
        }
        if (event.commandId == EditorCommandIds::kEditRedo) {
            StepEditHistory(true);
        }
        if (event.commandId == EditorCommandIds::kSceneEditorAddComponent) {
            SceneNode* const node = FindInspected();
            if (node != nullptr) {
                if (const StringView why = HierarchyModel::ComponentRefusal(*node); why.empty()) {
                    SceneAddComponentRequestEvent::Emit(_lastScene, node);
                } else {
                    // A toast for a person and the same sentence in the log for an agent, which reads it with `log_since`
                    LOG_WARNING("SceneEditor: {} refused: {}", EditorCommandIds::kSceneEditorAddComponent.View(), why);
                    EditorToastEvent::Emit(ToastLevel::Warning, String(why.data(), why.size()));
                }
            }
        }
        if (event.commandId == EditorCommandIds::kSceneEditorNewNodeFile) {
            NewNodeFile(event.argument);
        }
        if (event.commandId == EditorCommandIds::kSceneEditorAddNodeFile) {
            AddNodeFile(event.argument);
        }
        if (event.commandId == EditorCommandIds::kSceneEditorSelectNode) {
            SelectNodeByPath(event.argument);
        }
        if (event.commandId == EditorCommandIds::kSceneEditorSelectionBack) {
            StepSelectionHistory(false);
        }
        if (event.commandId == EditorCommandIds::kSceneEditorSelectionForward) {
            StepSelectionHistory(true);
        }
    }

    void SceneEditorWidget::StepEditHistory(bool redo) {
        Scene* const scene = FindActiveScene();
        if (scene == nullptr || FindRemote() != nullptr || !EditorUndoRegistry::GetInstance().IsSceneTarget()) {
            return;
        }
        // A step that no longer fits the scene is dropped by the history, which says so in the log
        if (redo) {
            History().Redo(*scene);
        } else {
            History().Undo(*scene);
        }
    }

    void SceneEditorWidget::OnSceneEditApplying(const SceneEditApplyingEvent& event) {
        Scene* const scene = FindActiveScene();
        if (scene == nullptr || event.scene != scene || FindRemote() != nullptr) {
            return;
        }
        // A client's undo may come under a drag of the viewport, which has written values that no step holds
        for (SceneEditCapture* const capture : {&_gizmoCapture, &_rectCapture, &_colliderCapture, &_ropeCapture}) {
            History().SuspendEdit(*scene, *capture);
        }
    }

    void SceneEditorWidget::OnSceneEditApplied(const SceneEditAppliedEvent& event) {
        Scene* const scene = FindActiveScene();
        if (scene == nullptr || event.scene != scene) {
            return;
        }
        // Ahead of the selection: an Update that meets the scene for the first time would drop what is selected and noted here
        AdoptScene(scene);

        NoteUnsavedRects(*scene);
        if (FindRemote() != nullptr) {
            return;
        }

        // The step of a drag under which this came must not bring back the values the undo took
        for (SceneEditCapture* const capture : {&_gizmoCapture, &_rectCapture, &_colliderCapture, &_ropeCapture}) {
            History().RebaseEdit(*scene, *capture);
        }

        if (event.treeChanged) {
            // A node that is made again is a new object, which may have the address of one that is gone: a kept pointer could pass for alive
            ForgetTreePointers();
            _selection.Clear();
        }
        _inexactUIElement = nullptr;
        const SceneNode* const node = FindNodeByRuntimeId(scene->GetRootNode(), event.node);
        if (node != nullptr && HierarchyPanel::Reveal(*scene, _hierarchy, scene, node)) {
            // A selection of several nodes that holds this one stays as it is
            if (!_selection.Contains(node)) {
                _selection.Set(_hierarchy.selected);
            }
            _hierarchy.selected = _selection.Primary();
        }
    }

    void SceneEditorWidget::OnSceneStructureEdited(const SceneEvents::SceneStructureEditedEvent& event) {
        // Of a scene that was not adopted nothing is kept that AdoptScene() would not drop
        if (event.scene == nullptr || event.scene != _lastScene || FindRemote() != nullptr) {
            return;
        }
        // Now and not at the next frame: the pool gives a dead node's address to the next node made, and a kept pointer would then pass for that one
        _selection.Prune(*_lastScene);
        ForgetTreePointers();
        _hierarchy.selected = _selection.Primary();
        AnnounceSelection(_lastScene);
        AnnounceUIElement(_lastScene);
    }

    void SceneEditorWidget::ForgetTreePointers() {
        _hierarchy.ForgetNodes();
        ResetUISelection();
        _edits.Release();
        _announcedSelection = {};
        _announcedNodesScene = nullptr;
        _announcedUIScene = nullptr;
    }

    bool SceneEditorWidget::PruneSelection() {
        // Of another scene than the adopted one nothing is selected, and what is kept of it may be gone
        if (_lastScene == nullptr || _lastScene != FindActiveScene() || FindRemote() != nullptr) {
            return false;
        }
        _selection.Prune(*_lastScene);
        _hierarchy.selected = _selection.Primary();
        return true;
    }

    void SceneEditorWidget::CollectSelectedIds(Vector<uint64_t>& out) {
        out.clear();
        if (!PruneSelection()) {
            return;
        }
        for (const SceneNode* const node : _selection.Nodes()) {
            out.push_back(node->GetRuntimeId());
        }
    }

    SceneSelectionRead SceneEditorWidget::ReadSelection() {
        SceneSelectionRead read;
        if (FindRemote() != nullptr) {
            return read;
        }
        const Scene* const active = FindActiveScene();
        if (active == nullptr) {
            return read;
        }
        read.scene = String(active->GetName().ToStringView());
        if (!PruneSelection()) {
            return read;
        }
        const Span<SceneNode* const> nodes = _selection.Nodes();
        read.count = nodes.size();
        const size_t first = nodes.size() > kMaxReadSelectedNodes ? nodes.size() - kMaxReadSelectedNodes : 0;
        read.nodes.reserve(nodes.size() - first);
        for (size_t at = first; at < nodes.size(); ++at) {
            read.nodes.push_back(DescribeSelectedNode(*nodes[at]));
        }
        const SceneNode* const primary = _selection.Primary();
        DropRemovedUIElement();
        if (primary != nullptr && primary == _uiSelectionNode && _selectedUIElement) {
            read.hasUIElement = true;
            read.uiNode = read.nodes.back().path;
            read.uiName = String(_selectedUIElement->name.ToStringView());
        }
        return read;
    }

    bool SceneEditorWidget::IsNodeAlive(uint64_t id) const {
        Scene* const active = FindRemote() == nullptr ? FindActiveScene() : nullptr;
        return active != nullptr && FindNodeByRuntimeId(active->GetRootNode(), id) != nullptr;
    }

    void SceneEditorWidget::NoteUnsavedRects(Scene& scene) {
        if (!History().IsDirty(scene)) {
            _uiFileSession.Clear();
            return;
        }
        Vector<IntrusivePtr<UIElement>> unsaved;
        History().CollectUnsavedRects(scene, unsaved);
        for (IntrusivePtr<UIElement>& element : unsaved) {
            _uiFileSession.Note(eastl::move(element));
        }
    }

    void SceneEditorWidget::OnScenesCaptured() {
        CollectSelectedIds(_selectionAtPlay.emplace());
    }

    void SceneEditorWidget::OnScenesWillRestore() {
        // Objects may be made anew with no Stop, also during a Play, whose selection at Play then stays for its Stop
        const PlaySession& session = CoreManager::GetPlaySession();
        const bool stops = session.IsStopping();
        if (stops && _selectionAtPlay) {
            _selectionToRestore = eastl::move(*_selectionAtPlay);
            _selectionAtPlay.reset();
        } else {
            CollectSelectedIds(_selectionToRestore);
        }
        // Announced before the trackers are reset below, so every panel that holds a node of the selection hears that there is none
        _selection.Clear();
        _hierarchy.selected = nullptr;
        ResetUISelection();
        AnnounceSelection(nullptr);
        AnnounceUIElement(nullptr);
        ForgetTreePointers();
        _gizmoCapture.Release();
        _rectCapture.Release();
        _colliderCapture.Release();
        _ropeCapture.Release();
        // A Stop and a restart of the run throw away what was edited during the Play. Objects made anew otherwise keep the rects that wait for their file
        Scene* const scene = FindActiveScene();
        if (!stops && !session.IsRestarting() && scene != nullptr && scene == _lastScene) {
            _uiFileSession.Detach(*scene);
        } else {
            _uiFileSession.Clear();
        }
        _announcedNodes.clear();
        _boxHits.clear();
        _pathAncestors.clear();
    }

    void SceneEditorWidget::OnScenesRestored() {
        _recheckDisk = true;
        Scene* const scene = FindActiveScene();
        if (scene == nullptr) {
            return;
        }
        AdoptScene(scene);
        _uiFileSession.Reattach(*scene);
        NoteUnsavedRects(*scene);
        if (FindRemote() != nullptr) {
            return;
        }
        for (const uint64_t id : _selectionToRestore) {
            if (SceneNode* const node = FindNodeByRuntimeId(scene->GetRootNode(), id)) {
                _selection.Add(node);
            }
        }
        _selectionToRestore.clear();
        _hierarchy.selected = _selection.Primary();
        if (_hierarchy.selected != nullptr) {
            HierarchyPanel::Reveal(*scene, _hierarchy, scene, _hierarchy.selected);
        }
        AnnounceSelection(scene);
        AnnounceUIElement(scene);
    }

    void SceneEditorWidget::AdoptScene(Scene* scene) {
        if (scene == _lastScene) {
            return;
        }
        // A replaced scene frees its nodes: the selection would dangle
        _hierarchy.Reset();
        _selection.Clear();
        _selectionHistory.Clear();
        ResetUISelection();
        _edits.Release();
        _uiFileSession.Clear();
        _lastScene = scene;
    }

    void SceneEditorWidget::StepSelectionHistory(bool forward) {
        Scene* const scene = FindActiveScene();
        // The history of a replaced scene is cleared only by the next Update
        if (scene == nullptr || scene != _lastScene || FindRemote() != nullptr) {
            return;
        }
        SceneNode& root = scene->GetRootNode();
        const SceneNode* const current = FindInspected();
        const uint64_t selected = current != nullptr ? current->GetRuntimeId() : 0;
        const auto isAlive = [&root](uint64_t id) { return FindNodeByRuntimeId(root, id) != nullptr; };
        const uint64_t target = forward ? _selectionHistory.Forward(selected, isAlive) : _selectionHistory.Back(selected, isAlive);
        if (const SceneNode* const node = FindNodeByRuntimeId(root, target)) {
            _focusRequested = true;
            SelectRevealed(*scene, node);
        }
    }

    void SceneEditorWidget::SelectRevealed(Scene& scene, const SceneNode* node) {
        if (HierarchyPanel::Reveal(scene, _hierarchy, &scene, node)) {
            _selection.Set(_hierarchy.selected);
        }
    }

    void SceneEditorWidget::OnSelectRequest(const SelectSceneNodeRequestEvent& event) {
        if (FindRemote() != nullptr) {
            return;
        }
        if (Scene* scene = CoreManager::GetSceneManager().GetActiveScene()) {
            // Before the reveal: a window that was never drawn has adopted no scene, and adopting drops the selection
            AdoptScene(scene);
            if (!HierarchyPanel::Reveal(*scene, _hierarchy, event.scene, event.node)) {
                return;
            }
            SyncSelection(*scene);
            if (event.showEditor) {
                _focusRequested = true;
            } else {
                // A closed or covered window announces nothing from its Update
                AnnounceSelection(scene);
                AnnounceUIElement(scene);
            }
        }
    }

    void SceneEditorWidget::OnViewportClick(const ViewportEditClickEvent& event) {
        constexpr uint8_t kLeftButton = 0;
        Scene* scene = CoreManager::GetSceneManager().GetActiveScene();
        if (event.button != kLeftButton || !scene || FindRemote() != nullptr) {
            return;
        }
        AdoptScene(scene);
        const ScenePick::Hit hit = FindClickTarget(*scene, event);
        ApplyClick(_selection, hit.node, event.modifiers);
        if (event.modifiers == 0) {
            _clickedNodeId = hit.node ? hit.node->GetRuntimeId() : 0;
        }
        _hierarchy.selected = _selection.Primary();
        if (!hit.node || !_selection.Contains(hit.node)) {
            return;  // a click on nothing, or a Ctrl+click that took the node out of the selection
        }
        if (!HierarchyPanel::Reveal(*scene, _hierarchy, scene, hit.node)) {
            return;
        }
        _hierarchy.selected = _selection.Primary();
        _focusRequested = true;
        SelectUIElement(*hit.node, hit.element);
    }

    ScenePick::Hit SceneEditorWidget::FindClickTarget(Scene& scene, const ViewportEditClickEvent& event) {
        ScenePick::PickStack(scene, event.x, event.y, _clickHits);
        _clickStack.clear();
        for (ScenePick::Hit& hit : _clickHits) {
            if (SceneNode* const zone = FindPreviewZoneNode(*hit.node)) {
                hit = {.node = zone};
            }
            // The items of one zone count once
            if (eastl::find(_clickStack.begin(), _clickStack.end(), hit.node) == _clickStack.end()) {
                _clickStack.push_back(hit.node);
            }
        }
        if (_clickStack.empty()) {
            return {};
        }
        SceneNode* node = _clickStack.front();
        if (event.repeat && event.modifiers == 0 && PruneSelection() && _selection.Count() == 1 && _selection.Primary()->GetRuntimeId() == _clickedNodeId) {
            node = NextInStack({_clickStack.data(), _clickStack.size()}, _selection.Primary());
        }
        return *eastl::find_if(_clickHits.begin(), _clickHits.end(), [node](const ScenePick::Hit& hit) { return hit.node == node; });
    }

    void SceneEditorWidget::OnViewportDelete(const ViewportDeleteRequestEvent& /*event*/) {
        if (Scene* const scene = FindActiveScene()) {
            DeleteSelection(*scene);
        }
    }

    void SceneEditorWidget::DeleteSelection(Scene& scene) {
        // False also in remote mode and for a scene that is not adopted yet, where nothing is selected to speak of
        if (!PruneSelection()) {
            return;
        }
        const SceneNode* const root = &scene.GetRootNode();
        const auto deletable = [root](const SceneNode* node) { return node != root && HierarchyModel::EditRefusal(*node).empty(); };
        const Span<SceneNode* const> selected = _selection.Nodes();
        Vector<SceneNode*> targets;
        for (SceneNode* const node : selected) {
            // A node below another one that goes, goes with it
            const bool goesWithAncestor =
                eastl::any_of(selected.begin(), selected.end(), [&](const SceneNode* other) { return other != node && deletable(other) && HierarchyModel::IsSelfOrAncestorOf(other, node); });
            if (deletable(node) && !goesWithAncestor) {
                targets.push_back(node);
            }
        }
        if (targets.empty()) {
            EditorToastEvent::Emit(ToastLevel::Info, selected.empty() ? "Nothing is selected to delete" : "Nothing was deleted: the root, locked nodes and nodes made at run time stay");
            return;
        }

        SceneEditHistory& history = History();
        const bool grouped = targets.size() > 1;
        if (grouped) {
            history.BeginGroup(scene, "Delete {} nodes"_format(targets.size()));
        }
        for (SceneNode* const node : targets) {
            HierarchyModel::ApplyOperation(scene, {.kind = HierarchyModel::OperationKind::Delete, .node = node}, &history);
        }
        if (grouped) {
            history.EndGroup();
        }

        // A node made later may take the address of a deleted one: nothing kept of the tree is used again
        ForgetTreePointers();
        _selection.Clear();
        _hierarchy.selected = nullptr;
        AnnounceSelection(&scene);
        AnnounceUIElement(&scene);
    }

    void SceneEditorWidget::OnSelectUIElementRequest(const SelectUIElementRequestEvent& event) {
        Scene* scene = CoreManager::GetSceneManager().GetActiveScene();
        if (!scene || FindRemote() != nullptr) {
            return;
        }
        AdoptScene(scene);
        if (!HierarchyPanel::Reveal(*scene, _hierarchy, event.scene, event.node)) {
            return;
        }
        _focusRequested = true;
        SyncSelection(*scene);
        // Reveal only validated the pointer; the writable node is the one the selection now holds
        if (SceneNode* const node = _selection.Primary(); node == event.node) {
            SelectUIElement(*node, event.element);
        }
    }

    void SceneEditorWidget::SelectUIElement(SceneNode& node, const UIElement* element) {
        // The node is the primary now: show the element in the "UI elements" section (the inspector keeps a UI selection of the selected node only)
        if (!element || &node != _selection.Primary()) {
            return;
        }
        if (const IntrusivePtr<UICanvasComponent> canvas = node.GetComponent<UICanvasComponent>()) {
            if (UIElement* const found = ScenePick::FindElement(*canvas, element)) {
                ResetUISelection();
                _uiSelectionNode = &node;
                _selectedUIElement = IntrusivePtr<UIElement>(found);
            }
        }
    }

    void SceneEditorWidget::OnViewportBoxSelect(const ViewportBoxSelectEvent& event) {
        Scene* scene = CoreManager::GetSceneManager().GetActiveScene();
        if (!scene || FindRemote() != nullptr) {
            return;
        }
        AdoptScene(scene);
        ScenePick::PickInRect(*scene, event.x0, event.y0, event.x1, event.y1, _boxHits);
        if (event.modifiers == 0) {
            _selection.Clear();
        }
        for (SceneNode* const node : _boxHits) {
            // The nodes of preview items stand for their zone, which Add() takes once
            SceneNode* const zone = FindPreviewZoneNode(*node);
            _selection.Add(zone ? zone : node);
        }
        _hierarchy.selected = _selection.Primary();
        if (_hierarchy.selected && HierarchyPanel::Reveal(*scene, _hierarchy, scene, _hierarchy.selected)) {
            _focusRequested = true;
        }
    }

    void SceneEditorWidget::OnViewportAssetDrop(const ViewportAssetDropEvent& event) {
        Scene* scene = CoreManager::GetSceneManager().GetActiveScene();
        if (!scene || FindRemote() != nullptr) {
            return;
        }
        SceneAssetDrop drop{event.kind, event.path, Vec2{scene->ScreenToSceneX(event.x), scene->ScreenToSceneY(event.y)}, Vec2{}};
        if (event.kind == AssetKind::Texture) {
            const ResourceHandle<ITexture> texture = CoreManager::GetResourceManager().Load<ITexture>(event.path.ToStringView());
            if (texture && texture->GetState() == ResourceState::Loaded) {
                drop.textureSize = Vec2{static_cast<float>(texture->GetWidth()), static_cast<float>(texture->GetHeight())};
            }
        }
        const std::expected<SceneNode*, String> added = AddNodeOfAsset(*scene, drop);
        if (!added) {
            LOG_ERROR("SceneEditor: nothing dropped into scene '{}': {}", scene->GetName().CStr(), added.error());
        }
    }

    const FileSystem& SceneEditorWidget::NodeFileSystem() const {
        return _nodeFileSystem != nullptr ? *_nodeFileSystem : CoreManager::GetFileSystem();
    }

    NodeFileLoader SceneEditorWidget::MakeNodeFileLoader() const {
        return _nodeFileSystem != nullptr ? MakeFileSystemNodeLoader(*_nodeFileSystem) : CoreManager::GetNodeFileImages().MakeLoader();
    }

    std::expected<SceneNode*, String> SceneEditorWidget::AddNodeOfAsset(Scene& scene, const SceneAssetDrop& drop) {
        const NodeFileLoader loader = MakeNodeFileLoader();
        const std::expected<SceneNode*, String> added = AddSceneNodeOfAsset(scene, drop, loader);
        if (!added) {
            return added;
        }
        History().RecordAddedNode(scene, **added);
        AdoptScene(&scene);
        // The drag started in another panel, yet the step is the scene's: the chords take it back at once
        EditorUndoRegistry::GetInstance().FocusScene();
        if (HierarchyPanel::Reveal(scene, _hierarchy, &scene, *added)) {
            _focusRequested = true;
            SyncSelection(scene);
        }
        return added;
    }

    Scene* SceneEditorWidget::FindSceneForNodeFileRow(StringView row) {
        Scene* const scene = FindActiveScene();
        String why;
        if (FindRemote() != nullptr) {
            why = "the editor is attached to another program: nothing local is edited";
        } else if (!CoreManager::GetPlaySession().IsEditing()) {
            why = "Stop the app first: a node file is not made while it plays";
        } else if (scene == nullptr) {
            why = "there is no active scene";
        } else {
            return scene;
        }
        // A toast for a person and the same sentence in the log for an agent, which reads it with `log_since`
        LOG_WARNING("SceneEditor: {} refused: {}", row, why);
        EditorToastEvent::Emit(ToastLevel::Warning, why);
        return nullptr;
    }

    void SceneEditorWidget::AddNodeFile(StringView ref) {
        Scene* const scene = FindSceneForNodeFileRow(EditorCommandIds::kSceneEditorAddNodeFile.View());
        if (scene == nullptr) {
            return;
        }
        // Text that is no reference is never interned
        String why;
        if (!IsValidNodeRef(ref)) {
            why = Format("'{}' is not a node file reference such as nodes/Hud", ref);
        } else {
            const PoolString path = PoolString::Intern(Format("{}/{}.xml", MountPoints::config.ToPoolString().ToStringView(), ref));
            const SceneAssetDrop drop{AssetKind::Node, path, Vec2{}, Vec2{}, true};
            const std::expected<SceneNode*, String> added = AddNodeOfAsset(*scene, drop);
            if (added) {
                return;
            }
            why = Format("the node file '{}' is not placed: {}", ref, added.error());
        }
        LOG_WARNING("SceneEditor: {}", why);
        EditorToastEvent::Emit(ToastLevel::Warning, why);
    }

    void SceneEditorWidget::SelectNodeByPath(StringView path) {
        Scene* const scene = FindActiveScene();
        String why;
        if (FindRemote() != nullptr) {
            why = "the editor is attached to another program: no local node is selected";
        } else if (scene == nullptr) {
            why = "there is no active scene";
        } else if (const auto found = FindSceneNodeByPath(scene->GetRootNode(), path); !found) {
            why = Format("'{}' is no node path: {}", ShownClientText(path), found.error());
        } else if (*found == nullptr) {
            why = Format("no node of the scene is at '{}'", ShownClientText(path));
        } else {
            OnSelectRequest(SelectSceneNodeRequestEvent(scene, *found));
            return;
        }
        LOG_WARNING("SceneEditor: {}", why);
        EditorToastEvent::Emit(ToastLevel::Warning, why);
    }

    void SceneEditorWidget::NewNodeFile(StringView ref) {
        Scene* const scene = FindSceneForNodeFileRow(EditorCommandIds::kSceneEditorNewNodeFile.View());
        if (scene == nullptr) {
            return;
        }
        SceneNode* const node = FindInspected();
        String why;
        if (node == nullptr) {
            why = "select the node that becomes a node file first";
        } else if (ref.empty()) {
            if (const auto allowed = CheckNodeForFile(*scene, *node); !allowed) {
                why = allowed.error();
            } else {
                SceneNewNodeFileRequestEvent::Emit(scene, node);
                return;
            }
        } else if (const auto validRef = ValidateNewNodeFileRef(NodeFileSystem(), ref); !validRef) {
            why = validRef.error();
        } else if (const auto made = ReplaceNodeByNodeFile(History(), *scene, *node, *validRef, NodeFileSystem(), MakeNodeFileLoader()); !made) {
            why = made.error();
        } else {
            SelectReplacement(*scene, **made);
            return;
        }
        LOG_WARNING("SceneEditor: {} refused: {}", EditorCommandIds::kSceneEditorNewNodeFile.View(), why);
        EditorToastEvent::Emit(ToastLevel::Warning, why);
    }

    void SceneEditorWidget::OnNodeFileMade(const SceneNodeFileMadeEvent& event) {
        if (event.scene != nullptr && event.scene == FindActiveScene() && event.instance != nullptr) {
            SelectReplacement(*event.scene, *event.instance);
        }
    }

    void SceneEditorWidget::SelectReplacement(Scene& scene, const SceneNode& instance) {
        AdoptScene(&scene);
        // The node that stood here is gone and a node made later may take its address: nothing kept of the tree is used again
        ForgetTreePointers();
        _selection.Clear();
        _inexactUIElement = nullptr;
        EditorUndoRegistry::GetInstance().FocusScene();
        if (HierarchyPanel::Reveal(scene, _hierarchy, &scene, &instance)) {
            _focusRequested = true;
            SyncSelection(scene);
        }
    }

    void SceneEditorWidget::OnTransformEdit(const NodeTransformEditEvent& event) {
        Scene* const scene = FindActiveScene();
        const bool local = scene != nullptr && scene == event.scene && FindRemote() == nullptr;
        switch (event.phase) {
            case NodeTransformEditPhase::Begin:
                if (local) {
                    // Both components of a node's geometry: the gizmo writes the size and the pivot into the rect of a node that has one
                    Vector<IComponent*> geometry;
                    geometry.reserve(event.edits.size() * 2);
                    for (const NodeTransformEdit& edit : event.edits) {
                        // No file holds such a node, so its drag is no step, as a control client's write of it is none
                        if (HierarchyModel::IsRefusedAsGenerated(*edit.node)) {
                            continue;
                        }
                        if (TransformComponent* const transform = edit.node->FindTransform()) {
                            geometry.push_back(transform);
                        }
                        if (RectComponent* const rect = edit.node->FindRect()) {
                            geometry.push_back(rect);
                        }
                    }
                    History().BeginEdit(*scene, _gizmoCapture, geometry);
                }
                break;
            case NodeTransformEditPhase::Change:
                break;
            case NodeTransformEditPhase::Commit:
                if (local && !event.edits.empty()) {
                    History().CommitEdit(*scene, _gizmoCapture, TransformStepLabel(event.edits));
                    for (const NodeTransformEdit& edit : event.edits) {
                        DismissMovedFieldMarks(edit);
                    }
                }
                _gizmoCapture.Release();
                break;
            case NodeTransformEditPhase::Cancel:
                CancelDragEdit(event.scene, _gizmoCapture);
                break;
        }
    }

    void SceneEditorWidget::OnColliderEdit(const ColliderEditEvent& event) {
        Scene* const scene = FindActiveScene();
        const bool local = scene != nullptr && scene == event.scene && event.component != nullptr && FindRemote() == nullptr;
        switch (event.phase) {
            case ColliderEditPhase::Begin:
                if (local && !HierarchyModel::IsRefusedAsGenerated(*event.node)) {
                    IComponent* const edited[] = {event.component};
                    History().BeginEdit(*scene, _colliderCapture, edited);
                }
                break;
            case ColliderEditPhase::Change:
                break;
            case ColliderEditPhase::Commit:
                if (local) {
                    History().CommitEdit(*scene, _colliderCapture, "Resize the collider of {}"_format(event.node->GetName().CStr()));
                    DismissResizedFieldMarks(event);
                }
                _colliderCapture.Release();
                break;
            case ColliderEditPhase::Cancel:
                CancelDragEdit(event.scene, _colliderCapture);
                break;
        }
    }

    void SceneEditorWidget::OnRopeEdit(const RopeEditEvent& event) {
        Scene* const scene = FindActiveScene();
        const bool local = scene != nullptr && scene == event.scene && event.component != nullptr && FindRemote() == nullptr;
        switch (event.phase) {
            case RopeEditPhase::Begin:
                if (local && !HierarchyModel::IsRefusedAsGenerated(*event.node)) {
                    IComponent* const edited[] = {event.component};
                    History().BeginEdit(*scene, _ropeCapture, edited);
                }
                break;
            case RopeEditPhase::Change:
                break;
            case RopeEditPhase::Commit:
                if (local) {
                    History().CommitEdit(*scene, _ropeCapture, "Move a rope pin of {}"_format(event.node->GetName().CStr()));
                    TouchHighlights::GetInstance().Dismiss(event.node->GetRuntimeId(), event.component->GetTypeMeta().typeName, event.end == RopeEnd::Start ? "start" : "end");
                }
                _ropeCapture.Release();
                break;
            case RopeEditPhase::Cancel:
                CancelDragEdit(event.scene, _ropeCapture);
                break;
        }
    }

    void SceneEditorWidget::OnSceneEdited(const SceneEditedEvent& event) {
        Scene* const scene = CoreManager::GetSceneManager().GetActiveScene();
        if (scene != nullptr && event.scene == scene) {
            History().MarkChangedOutside(*scene);
        }
    }

    void SceneEditorWidget::OnNodeEdited(const SceneEvents::SceneNodeEditedEvent& event) {
        Scene* const scene = CoreManager::GetSceneManager().GetActiveScene();
        if (scene == nullptr || event.scene != scene) {
            return;
        }
        if (event.node != nullptr && event.node->IsGeneratedInTree()) {
            return;
        }
        History().MarkChangedOutside(*scene);
    }

    void SceneEditorWidget::OnSceneSaved(const SceneEvents::SceneSavedEvent& event) {
        _recheckDisk = true;
        Scene* const scene = FindActiveScene();
        // The pending rects of any other node are in the scene file that was just written
        if (scene != nullptr && event.scene == scene && _uiFileSession.PendingFiles(*scene).empty()) {
            _uiFileSession.Clear();
            History().MarkSaved(*scene);
        }
    }

    void SceneEditorWidget::OnNodeAdded(const SceneNodeAddedEvent& event) {
        Scene* const scene = CoreManager::GetSceneManager().GetActiveScene();
        if (scene != nullptr && event.scene == scene && FindRemote() == nullptr) {
            AdoptScene(scene);
            SelectRevealed(*scene, event.node);
        }
    }

    void SceneEditorWidget::OnUIRectDrag(const UIRectDragEvent& event) {
        // A Cancel is taken all the same: the drag has written its start values back here
        if (FindRemote() != nullptr && event.phase != UIRectDragPhase::Cancel) {
            _rectCapture.Release();
            return;
        }
        const bool selected = event.element != nullptr && event.element == _selectedUIElement.Get();
        // The node is alive in the active scene at Begin and Commit (the session ends a drag that lost it)
        Scene* const scene = FindActiveScene();
        SceneNode* const node = scene != nullptr && scene == event.scene ? HierarchyModel::FindNode(scene->GetRootNode(), event.node) : nullptr;
        const IntrusivePtr<UICanvasComponent> canvas = node != nullptr ? node->GetComponent<UICanvasComponent>() : IntrusivePtr<UICanvasComponent>();
        switch (event.phase) {
            case UIRectDragPhase::Begin:
                if (canvas && !HierarchyModel::IsRefusedAsGenerated(*node)) {
                    IComponent* const edited[] = {canvas.Get()};
                    History().BeginEdit(*scene, _rectCapture, edited);
                }
                break;
            case UIRectDragPhase::Change:
                UIRectEditEvent::Emit(event.scene, event.node, event.element, event.before, event.after);
                if (selected) {
                    _inexactUIElement = event.exact ? IntrusivePtr<UIElement>() : _selectedUIElement;
                }
                break;
            case UIRectDragPhase::Commit:
                // The element is found in its canvas by pointer, never dereferenced before
                if (UIElement* const element = canvas ? ScenePick::FindElement(*canvas, event.element) : nullptr) {
                    History().CommitEdit(*scene, _rectCapture, "Edit the rect of {}"_format(element->name.CStr()));
                    if (!HierarchyModel::IsRefusedAsGenerated(*node)) {
                        _uiFileSession.Note(IntrusivePtr<UIElement>(element));
                    }
                    TouchHighlights::GetInstance().Dismiss(node->GetRuntimeId(), canvas->GetTypeMeta().typeName, kCanvasElementsField);
                }
                _rectCapture.Release();
                break;
            case UIRectDragPhase::Cancel:
                CancelDragEdit(event.scene, _rectCapture);
                if (selected) {
                    _inexactUIElement = nullptr;
                }
                break;
        }
    }

    void SceneEditorWidget::SyncSelection(Scene& scene) {
        if (_hierarchy.clickedNode != nullptr) {
            ApplyClick(_selection, _hierarchy.clickedNode, _hierarchy.clickModifiers);
            _hierarchy.clickedNode = nullptr;
            _hierarchy.clickModifiers = 0;
            _selection.Prune(scene);
        } else {
            _selection.Prune(scene);
            SceneNode* const selected = _hierarchy.selected;
            if (selected != nullptr && selected != _selection.Primary() && HierarchyModel::FindNode(scene.GetRootNode(), selected) != nullptr) {
                _selection.Set(selected);
            }
        }
        _hierarchy.selected = _selection.Primary();
    }

    void SceneEditorWidget::AnnounceSelection(const Scene* scene) {
        if (_announcedSelection.Changed(scene, _hierarchy.selected)) {
            SceneNodeSelectedEvent::Emit(scene, _hierarchy.selected);
        }
        const Span<SceneNode* const> nodes = _selection.Nodes();
        if (scene != _announcedNodesScene || nodes.size() != _announcedNodes.size() || !eastl::equal(nodes.begin(), nodes.end(), _announcedNodes.begin())) {
            _announcedNodesScene = scene;
            _announcedNodes.assign(nodes.begin(), nodes.end());
            SceneSelectionChangedEvent::Emit(scene, nodes);
        }
    }

    void SceneEditorWidget::AnnounceUIElement(const Scene* scene) {
        DropRemovedUIElement();
        const SceneNode* const node = _hierarchy.selected;
        // The inspector drops a UI selection that belongs to another node only when it draws, so the pair is checked here as well
        const UIElement* const element = node != nullptr && node == _uiSelectionNode ? _selectedUIElement.Get() : nullptr;
        if (scene == _announcedUIScene && node == _announcedUINode && element == _announcedUIElement) {
            return;
        }
        _announcedUIScene = scene;
        _announcedUINode = node;
        _announcedUIElement = element;
        UIElementSelectedEvent::Emit(scene, node, element);
    }

    void SceneEditorWidget::ForgetLocalSelection() {
        _hierarchy.Reset();
        _selection.Clear();
        ResetUISelection();
        _edits.Release();
        AnnounceSelection(nullptr);
        AnnounceUIElement(nullptr);
    }

    void SceneEditorWidget::Update() {
        _edits.SealFinishedGesture();
        // Also while the window is closed: the steps of a scene end when another one becomes active
        if (Scene* const active = FindActiveScene()) {
            _edits.TakeBackGestureOfAnotherScene(*active);
            History().Bind(*active);
        }
        RemoteSession* const remote = FindRemote();
        // Also while the window is closed: a switch of the active scene (the scene switcher) leaves the selection in a scene that is no longer shown, and the other panels follow it
        Scene* const active = FindActiveScene();
        if (remote == nullptr && _lastScene != nullptr && active != _lastScene) {
            AdoptScene(active);
            AnnounceSelection(active);
            AnnounceUIElement(active);
        }
        if (remote != nullptr) {
            // Before the open check: the other panels let go of the local scene also while this window is closed
            if (!_showsRemote) {
                ForgetLocalSelection();
                _remoteView.Reset();
            }
            RemoteSceneView::ReleaseTypedText(*remote);
            // A pick in the viewport opens a closed panel, as a local one does
            if (_remoteView.TakeReveal(*remote)) {
                _focusRequested = true;
            }
        }
        _showsRemote = remote != nullptr;
        // Before the open check: the commands load and save the scene with the window closed too
        if (remote == nullptr) {
            FollowSceneConfig();
        }

        // A reveal (a pick in the viewport, a request) opens a closed panel too
        if (_focusRequested) {
            _open = true;
        }
        if (!_open) {
            _focusArrival.Reset();
            _edits.Release();
            return;
        }
        // The Phone layout draws one page at a time: another page is on screen, so this window has no focus and no `End`; a reveal waits for the page
        ImGuiWindowFlags flags = ImGuiWindowFlags_None;
        if (!BeginPhonePage(EditorPanelIds::kSceneEditor, PhoneWindowRole::Page, flags)) {
            _focusArrival.Reset();
            _edits.Release();
            return;
        }
        SetNextDesktopWindowSize(ImVec2(kDefaultWindowWidth, kDefaultWindowHeight));
        if (_focusRequested) {
            ImGui::SetNextWindowFocus();
            _focusRequested = false;
        }
        const bool shown = ImGui::Begin(kSceneEditorWindowName, &_open, flags);
        if (IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get()) {
            host->DrawPanelHeader(EditorPanelIds::kSceneEditor);
        }
        if (_focusArrival.Update()) {
            EditorUndoRegistry::GetInstance().FocusScene();
        }
        if (!shown) {
            _edits.Release();
            ImGui::End();
            return;
        }

        if (remote != nullptr) {
            _remoteView.Draw(*remote, kToolbarAsset, kInspectorAsset);
            ImGui::End();
            return;
        }

        auto& sceneManager = CoreManager::GetSceneManager();
        auto* scene = sceneManager.GetActiveScene();
        AdoptScene(scene);

        if (!scene) {
            AnnounceSelection(nullptr);
            AnnounceUIElement(nullptr);
            EmptyState(ICON_LC_LAYERS, "No active scene");
            ImGui::End();
            return;
        }

        PanelBarsRegistry::Draw(kToolbarAsset);

        // The window itself, where a pick in the viewport leaves the focus: the hierarchy's child has a key of its own
        if (ImGui::IsWindowFocused() && DeleteKeyPressed()) {
            DeleteSelection(*scene);
        }

        SceneEditorSplit::BeginHierarchy();

        HierarchyPanel::Draw(*scene, _hierarchy, _selection, History());

        ImGui::EndChild();
        SyncSelection(*scene);
        ApplyHierarchyAnswers(*scene);
        if (_hierarchy.selected == nullptr) {
            _edits.Release();
        }
        _selectionHistory.Record(_hierarchy.selected != nullptr ? _hierarchy.selected->GetRuntimeId() : 0);
        AnnounceSelection(scene);
        AnnounceUIElement(scene);

        SceneEditorSplit::BeginInspector();

        DrawSelectionPath(*scene);
        if (_hierarchy.selected != nullptr && _uiSelectionNode != _hierarchy.selected) {
            ResetUISelection();
            _uiSelectionNode = _hierarchy.selected;
        }
        // The bar's fields are items of the inspected node: ImGui itself drops what is typed and not yet applied when another node is inspected
        const uint64_t inspected = _hierarchy.selected != nullptr ? _hierarchy.selected->GetRuntimeId() : 0;
        // The bytes of the whole id: PushID(int) would cut it
        ImGui::PushID(reinterpret_cast<const char*>(&inspected), reinterpret_cast<const char*>(&inspected + 1));
        const bool barDrawn = PanelBarsRegistry::Draw(kInspectorAsset);
        ImGui::PopID();
        if (!barDrawn) {
            DrawComponents();
        }

        ImGui::EndChild();

        ImGui::End();
    }

    void SceneEditorWidget::DrawSelectionPath(Scene& scene) {
        if (_hierarchy.selected == nullptr) {
            return;
        }
        if (const SceneNode* const ancestor = DrawBreadcrumbs(*_hierarchy.selected, _pathAncestors)) {
            SelectRevealed(scene, ancestor);
            // Told in the frame of the click, like a click in the hierarchy, so a model drops the edit of the node that was left
            AnnounceSelection(&scene);
            AnnounceUIElement(&scene);
        }
    }

    void SceneEditorWidget::Draw() {
        // All rendering is done in Update
    }

    void SceneEditorWidget::ApplyHierarchyAnswers(Scene& scene) {
        if (_hierarchy.nodeRemoved) {
            // A removed subtree may have held the canvas element in the inspector (the dialogs find their node again every frame)
            ResetUISelection();
            _hierarchy.nodeRemoved = false;
        }
        if (_hierarchy.deleteRequested) {
            _hierarchy.deleteRequested = false;
            DeleteSelection(scene);
        }
        if (_hierarchy.addNodeRequested) {
            _hierarchy.addNodeRequested = false;
            SceneNode* const parent = _hierarchy.addNodeParent;
            _hierarchy.addNodeParent = nullptr;
            SceneAddNodeRequestEvent::Emit(&scene, parent);
        }
        if (_hierarchy.newNodeFileNode != nullptr) {
            SceneNode* const node = _hierarchy.newNodeFileNode;
            _hierarchy.newNodeFileNode = nullptr;
            SceneNewNodeFileRequestEvent::Emit(&scene, node);
        }
    }

    void SceneEditorWidget::DrawUIFileStatus() {
        const SceneNode* const node = _hierarchy.selected;
        if (!node || !_lastScene) {
            return;
        }
        const UINodeFileSession::Status status = _uiFileSession.StatusFor(*_lastScene, *node);
        switch (status.target) {
            case UINodeFileTarget::Inline:
                ImGui::TextDisabled("Edits the authored rect, live; saved in the scene file");
                break;
            case UINodeFileTarget::Shared:
                ImGui::TextDisabled("%s has %zu instances in the scene: edits are saved as an override in the scene file", status.ref.CStr(), status.instances);
                break;
            case UINodeFileTarget::Nested:
                ImGui::TextDisabled("%s is nested inside another instance: edits are saved as an override in the scene file", status.ref.CStr());
                break;
            case UINodeFileTarget::File:
                if (status.elements > 0) {
                    ImGui::TextDisabled("%zu element(s) will be written into %s on Save", status.elements, status.ref.CStr());
                } else {
                    ImGui::TextDisabled("Edits of the rect are written into %s on Save", status.ref.CStr());
                }
                break;
        }
    }

    void SceneEditorWidget::ResetUISelection() {
        _selectedUIElement = nullptr;
        _inexactUIElement = nullptr;
        _uiSelectionNode = nullptr;
    }

    void SceneEditorWidget::DropRemovedUIElement() {
        // The node is read only while it is the selected one, which is known to be alive
        if (!_selectedUIElement || _uiSelectionNode == nullptr || _uiSelectionNode != _hierarchy.selected) {
            return;
        }
        const IntrusivePtr<UICanvasComponent> canvas = _uiSelectionNode->GetComponent<UICanvasComponent>();
        if (!canvas || !canvas->GetRoot().HasInSubtree(*_selectedUIElement)) {
            ResetUISelection();
        }
    }

    bool SceneEditorWidget::RenderUIElements(UICanvasComponent& canvas) {
        bool changed = false;
        if (ImGui::TreeNodeEx("UI elements", ImGuiTreeNodeFlags_DefaultOpen)) {
            DrawUIFileStatus();
            ImGui::BeginChild("##ui_tree", ImVec2(0.0f, kUITreeHeight), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
            DrawUIElementTree(canvas, _selectedUIElement);
            ImGui::EndChild();

            if (_selectedUIElement) {
                if (SectionHeader("Rect", ImGuiTreeNodeFlags_DefaultOpen)) {
                    const UIRectSpec before = _selectedUIElement->style.rect;
                    changed = InspectUIRect(canvas, *_selectedUIElement, _inexactUIElement);
                    if (changed) {
                        _uiFileSession.Note(_selectedUIElement);
                        UIRectEditEvent::Emit(_lastScene, _hierarchy.selected, _selectedUIElement.Get(), before, _selectedUIElement->style.rect);
                    }
                }
            } else {
                EmptyState(ICON_LC_MOUSE_POINTER_CLICK, "Select an element");
            }
            ImGui::TreePop();
        }
        return changed;
    }

    ConfigManager& SceneEditorWidget::Configs() const {
        return _configManager != nullptr ? *_configManager : CoreManager::GetConfigManager();
    }

    void SceneEditorWidget::DrawComponents() {
        if (RemoteSession* const remote = FindRemote()) {
            RemoteSceneView::DrawComponents(*remote);
            return;
        }
        SceneNode* const selected = _hierarchy.selected;
        if (selected == nullptr || _lastScene == nullptr) {
            return;
        }
        // An edit of these cards would be refused or lost: the whole list is disabled
        ImGui::BeginDisabled(!HierarchyModel::ComponentRefusal(*selected).empty());

        TouchHighlights& highlights = TouchHighlights::GetInstance();
        const uint64_t nodeId = selected->GetRuntimeId();
        const ComponentCardContext card{_componentDefaults, highlights, nodeId};
        // The overrides are of authored data: during a Play the objects hold what the game does with them
        PrefabOverridesInspector* const prefab = CoreManager::GetPlaySession().IsEditing() ? _prefabOverrides.get() : nullptr;
        if (prefab != nullptr) {
            prefab->Inspect(*selected);
            prefab->DrawSection();
        }
        const auto& components = selected->GetComponents();
        _edits.InspectCards(*selected, components.size());
        // What a card asked to remove or to move, held while the list it is in changes
        IntrusivePtr<IComponent> asked;
        Optional<size_t> moveTo;
        const ScopedNamesOnLeft namesOnLeft;
        // A piece a world's card asked for, held the same way
        IntrusivePtr<IComponent> world;
        Optional<WorldPieceRequest> piece;
        for (size_t i = 0; i < components.size(); ++i) {
            const auto& component = components[i];
            const auto& typeMeta = component->GetTypeMeta();

            _edits.BeginCard(*_lastScene, i, *component);
            ComponentApplyOffer applyOffer;
            if (prefab != nullptr && prefab->OffersApply(*component)) {
                applyOffer = {true, prefab->CanApplyComponent(*component)};
            }
            const ComponentCardAnswer answer = DrawComponentCard(static_cast<int>(i), *component, card, applyOffer, [&]() -> bool {
                bool changed = false;
                if (typeMeta.typeHash == UICanvasComponent::GetStaticTypeMeta().typeHash && RenderUIElements(static_cast<UICanvasComponent&>(*component.Get()))) {
                    changed = true;
                    highlights.Dismiss(nodeId, typeMeta.typeName, kCanvasElementsField);
                }
                // Pieces are opened in authored data only, as overrides are
                if (typeMeta.typeHash == WorldStreamingComponent::GetStaticTypeMeta().typeHash && CoreManager::GetPlaySession().IsEditing()) {
                    if (const Optional<WorldPieceRequest> request = DrawWorldPieces(static_cast<const WorldStreamingComponent&>(*component))) {
                        world = component;
                        piece = request;
                    }
                }
                const ComponentTouches touches{highlights, nodeId, typeMeta.typeName, ComponentOrdinalOf(*selected, *component), &AgentChanges::GetInstance()};
                ComponentBaseline* baseline = &_componentDefaults;
                if (prefab != nullptr && prefab->IsOfPrefab(*component)) {
                    baseline = prefab;
                }
                const auto makeText = [&](SceneNode& target) { return _edits.MakeReference(*_lastScene, i, *selected, target); };
                const ReferenceHost references{*selected, makeText};
                changed |= RenderComponentInspector(component.Get(), &touches, baseline, &_fieldTooltips, &references);
                return changed;
            });
            if (answer.changed) {
                _edits.CommitCard(*_lastScene, i, *component);
            }

            if (answer.applyToPrefab) {
                prefab->RequestApplyComponent(*component);
            }
            if (answer.remove || answer.moveTo) {
                asked = component;
                moveTo = answer.moveTo;
                break;
            }
        }

        if (asked) {
            // The marks name a component by its place among its class, which now is another one's
            if (asked->AllowsSeveral()) {
                highlights.DismissType(nodeId, asked->GetTypeMeta().typeName);
            }
            if (moveTo) {
                History().MoveComponent(*_lastScene, *selected, *asked, *moveTo);
            } else {
                History().RemoveComponent(*_lastScene, *selected, *asked);
            }
            _edits.Release();
        } else if (piece) {
            ApplyWorldPieceRequest(static_cast<const WorldStreamingComponent&>(*world), *piece);
        } else if (prefab != nullptr && prefab->HasRequest()) {
            // After the cards, which read the fields and hold what a revert may remove
            ApplyPrefabRequest(*selected);
        }

        ImGui::EndDisabled();
    }

    void SceneEditorWidget::ApplyWorldPieceRequest(const WorldStreamingComponent& world, const WorldPieceRequest& request) {
        if (request.open) {
            const NodeFileLoader loader = MakeNodeFileLoader();
            if (const auto opened = OpenWorldPiece(History(), world, request.piece, loader); !opened) {
                LOG_WARNING("SceneEditor: {}", opened.error());
                EditorToastEvent::Emit(ToastLevel::Warning, opened.error());
                return;
            }
        } else if (!CloseWorldPiece(History(), world, request.piece)) {
            return;
        }
        // The click was in the inspector, yet the step is the scene's: the chords take it back at once
        EditorUndoRegistry::GetInstance().FocusScene();
    }

    void SceneEditorWidget::ApplyPrefabRequest(SceneNode& node) {
        if (!_prefabOverrides->RequestChangesTree()) {
            _prefabOverrides->Apply(*_lastScene, node);
            _inexactUIElement = nullptr;
            return;
        }
        Vector<uint64_t> selected;
        CollectSelectedIds(selected);
        _prefabOverrides->Apply(*_lastScene, node);
        // What the revert removed is gone, and a node it made may have the address of such a one: nothing kept of the tree is used again
        _selection.Clear();
        ForgetTreePointers();
        for (const uint64_t id : selected) {
            if (SceneNode* const left = FindNodeByRuntimeId(_lastScene->GetRootNode(), id)) {
                _selection.Add(left);
            }
        }
        _hierarchy.selected = _selection.Primary();
        AnnounceSelection(_lastScene);
        AnnounceUIElement(_lastScene);
        if (const Optional<PrefabApplyToast> report = _prefabOverrides->TakeApplyReport()) {
            EditorToastEvent::Emit(report->level, report->text);
        }
    }

    bool SceneEditorWidget::SaveActiveScene() {
        if (FindRemote() != nullptr || CoreManager::GetPlaySession().IsSaveBlocked()) {
            return false;
        }
        return SaveScene();
    }

    bool SceneEditorWidget::SaveScene(SceneSaveMode mode) {
        auto* scene = CoreManager::GetSceneManager().GetActiveScene();
        if (!scene) {
            return false;
        }

        // The node files first: an instance whose rects are in its file then has nothing to override in the scene file. A failure here never stops the scene
        const UINodeFileReport nodeFiles = _uiFileSession.Save(*scene, NodeFileSystem());
        if (nodeFiles.filesWritten > 0) {
            // The instances take what was written, so the scene save below writes no override for it
            CoreManager::GetNodeFileSync().Apply();
        }

        const auto saved = SaveSceneToConfig(Configs(), *scene, mode);
        _recheckDisk = true;
        if (saved) {
            History().MarkSaved(*scene);
            if (nodeFiles.notes.size() > nodeFiles.overridesKept) {
                EditorToastEvent::Emit(ToastLevel::Warning, kNodeFilesNotWrittenText);
            }
            if (const size_t leftOut = CountAuthoredNodesLeftOut(scene->GetRootNode()); leftOut > 0) {
                EditorToastEvent::Emit(ToastLevel::Warning, "Scene saved without {} node(s) under one made at run time (see log)"_format(leftOut));
            }
            return true;
        }
        EditorToastEvent::Emit(ToastLevel::Error, saved.error() == kSceneWriteFailedReason ? String(kSaveFailedText) : "{}: {}"_format(kSaveFailedText, saved.error()));
        return false;
    }

}  // namespace BECore
