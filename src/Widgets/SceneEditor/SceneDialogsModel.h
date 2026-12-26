#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/SceneEditor/SceneDialogEvents.h>

namespace BECore {

    class FileSystem;
    class Scene;
    class SceneNode;

    namespace SceneEvents {
        struct SceneStructureEditedEvent;
    }  // namespace SceneEvents

    /// A row of the Add Component list: the text shown (icon and class name) and the class name the command takes
    struct SceneComponentRow {
        BE_CLASS(SceneComponentRow)

        BE_REFLECT_FIELD String label;
        BE_REFLECT_FIELD String typeName;
    };

    /**
     * @brief What `SceneDialogsPanel.xml` binds to: the Add Node, Add Component and New Node File dialogs
     *
     * The name input writes `nodeName` at every change; the model reads it in its next `Update`. Every other field is the model's.
     */
    struct SceneDialogsView {
        BE_CLASS(SceneDialogsView)

        /// The `open` of the Add Node popup
        BE_REFLECT_FIELD bool addNodeOpen = false;
        BE_REFLECT_FIELD String nodeName;
        /// The name is not empty
        BE_REFLECT_FIELD bool canAdd = false;
        /// The `open` of the Add Component popup
        BE_REFLECT_FIELD bool addComponentOpen = false;
        /// Every registered component class, made once
        BE_REFLECT_FIELD Vector<SceneComponentRow> components;
        /// The `open` of the New Node File popup
        BE_REFLECT_FIELD bool nodeFileOpen = false;
        /// The reference typed for the new node file (`nodes/Hud`); written at every change like `nodeName`
        BE_REFLECT_FIELD String nodeFileRef;
        /// Why the dialog's OK is refused, empty when it is not
        BE_REFLECT_FIELD String nodeFileError;
        /// The node may become a node file and the reference is free
        BE_REFLECT_FIELD bool canMakeNodeFile = false;
    };

    /**
     * @brief The model of the Scene Editor's Add Node, Add Component and New Node File dialogs (an asset of the window kind `Dialogs`)
     *
     * `SceneAddNodeRequestEvent`, `SceneAddComponentRequestEvent` and `SceneNewNodeFileRequestEvent` open them. The model keeps the scene and the node as raw pointers and, every frame a dialog
     * is open, closes it when the scene is no longer the active one or the node is no longer in its tree (`HierarchyModel::ContainsNode`, which compares pointers
     * only); a command checks the same before it touches the node, and so does a client's structural edit (SceneEvents::SceneStructureEditedEvent) at once. A restore of the scenes
     * (ScenesWillRestoreEvent) closes the dialogs and forgets the target. Add Node adds an authored child (Save
     * writes it) and reports it with `SceneNodeAddedEvent`; Add Component adds a new component. Each is a step of `CoreManager::GetSceneEditHistory()`. A locked node gets no component.
     * New Node File runs `ReplaceNodeByNodeFile` for the node (the file is written and the node becomes an instance of it, one step), answers with `SceneNodeFileMadeEvent` and, while a reason
     * refuses it (`CheckNodeForFile`, `ValidateNewNodeFileRef`: the line `nodeFileError`), leaves the dialog open. A play session that does not edit closes it.
     *
     * Commands (`EditorCommandIds`): `sceneDialogs.addNode`, `sceneDialogs.addComponent` (the class name is the argument), `sceneDialogs.newNodeFile` and `sceneDialogs.cancel`.
     */
    class SceneDialogsModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(SceneDialogsModel)
    public:
        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        [[nodiscard]] const SceneDialogsView& GetView() const {
            return _view;
        }
        [[nodiscard]] SceneDialogsView& GetView() {
            return _view;
        }

        /// New Node File reads and writes its files through @p fileSystem in place of the program's, for a test whose files lie elsewhere; it outlives the model
        void SetFileSystem(const FileSystem& fileSystem) {
            _fileSystem = &fileSystem;
        }

    private:
        void OnAddNodeRequest(const SceneAddNodeRequestEvent& event);
        void OnAddComponentRequest(const SceneAddComponentRequestEvent& event);
        void OnSceneStructureEdited(const SceneEvents::SceneStructureEditedEvent& event);
        void OnNewNodeFileRequest(const SceneNewNodeFileRequestEvent& event);
        void OnScenesWillRestore();
        void BuildComponentRows();
        /// The scene when it is the active one and holds the node, else null (and the target is forgotten)
        [[nodiscard]] Scene* ResolveTarget();
        void AddNode();
        void AddComponent(StringView typeName);
        void MakeNodeFile();
        [[nodiscard]] const FileSystem& NodeFileSystem() const;
        /// Reads the node files of the file system the model was given, else the program's images of them
        [[nodiscard]] NodeFileLoader MakeNodeFileLoader() const;
        /// Sets the line and the OK flag for the typed reference and the node, when the reference changed since the last call. A node locked or a
        /// file that appears while the dialog is open leaves OK as it was; MakeNodeFile() still refuses
        void CheckNodeFile(const Scene& scene);
        void Close();

        SceneDialogsView _view;
        const FileSystem* _fileSystem = nullptr;  // null: the program's
        Scene* _scene = nullptr;                  // never dereferenced before ResolveTarget has found it to be the active scene
        String _checkedNodeFileRef;               // the reference the line and `canMakeNodeFile` were made for
        bool _nodeFileChecked = false;
        SceneNode* _node = nullptr;  // the parent of Add Node (the root when the request named none), the target of Add Component
    };

}  // namespace BECore
