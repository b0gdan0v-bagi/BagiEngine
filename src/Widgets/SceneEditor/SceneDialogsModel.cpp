#include "SceneDialogsModel.h"

#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileEdit/NodeFileFromNode.h>
#include <BECore/Scene/NodeFileEdit/NodeFileReplace.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneDialogsModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/HierarchyModel.h>

namespace BECore {

    namespace {

        constexpr StringView kRootChildName = "NewNode";
        constexpr StringView kChildName = "ChildNode";

    }  // namespace

    void SceneDialogsModel::Initialize() {
        Subscribe<SceneAddNodeRequestEvent, &SceneDialogsModel::OnAddNodeRequest>(this);
        Subscribe<SceneAddComponentRequestEvent, &SceneDialogsModel::OnAddComponentRequest>(this);
        Subscribe<SceneNewNodeFileRequestEvent, &SceneDialogsModel::OnNewNodeFileRequest>(this);
        Subscribe<SceneEvents::SceneStructureEditedEvent, &SceneDialogsModel::OnSceneStructureEdited>(this);
        Subscribe<ScenesWillRestoreEvent, &SceneDialogsModel::OnScenesWillRestore>(this);
        BuildComponentRows();
    }

    TypedRef SceneDialogsModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void SceneDialogsModel::BuildComponentRows() {
        _view.components.clear();
        for (const ClassMeta& meta : AbstractFactory<IComponent>::GetInstance().GetRegisteredTypes()) {
            SceneComponentRow& row = _view.components.emplace_back();
            row.typeName.assign(meta.typeName.data(), meta.typeName.size());
            char label[HierarchyModel::kComponentLabelSize];
            HierarchyModel::FormatComponentLabel(meta, label);
            row.label = label;
        }
    }

    void SceneDialogsModel::OnAddNodeRequest(const SceneAddNodeRequestEvent& event) {
        Scene* const active = CoreManager::GetSceneManager().GetActiveScene();
        if (active == nullptr || active != event.scene) {
            return;
        }
        SceneNode& root = active->GetRootNode();
        if (event.parent != nullptr && !HierarchyModel::ContainsNode(root, event.parent)) {
            return;
        }
        SceneNode* const parent = event.parent != nullptr ? event.parent : &root;
        if (!HierarchyModel::EditRefusal(*parent).empty()) {
            return;
        }
        _scene = active;
        _node = parent;
        const StringView name = event.parent != nullptr ? kChildName : kRootChildName;
        _view.nodeName.assign(name.data(), name.size());
        _view.canAdd = true;
        _view.addComponentOpen = false;
        _view.addNodeOpen = true;
    }

    void SceneDialogsModel::OnAddComponentRequest(const SceneAddComponentRequestEvent& event) {
        Scene* const active = CoreManager::GetSceneManager().GetActiveScene();
        if (active == nullptr || active != event.scene || event.node == nullptr || !HierarchyModel::ContainsNode(active->GetRootNode(), event.node)) {
            return;
        }
        if (!HierarchyModel::ComponentRefusal(*event.node).empty()) {
            return;
        }
        _scene = active;
        _node = event.node;
        _view.addNodeOpen = false;
        _view.addComponentOpen = true;
    }

    void SceneDialogsModel::OnNewNodeFileRequest(const SceneNewNodeFileRequestEvent& event) {
        Scene* const active = CoreManager::GetSceneManager().GetActiveScene();
        if (active == nullptr || active != event.scene || event.node == nullptr || !HierarchyModel::ContainsNode(active->GetRootNode(), event.node)) {
            return;
        }
        _scene = active;
        _node = event.node;
        _view.nodeFileRef = DefaultNodeFileRef(*event.node);
        _nodeFileChecked = false;
        _view.addNodeOpen = false;
        _view.addComponentOpen = false;
        _view.nodeFileOpen = true;
        CheckNodeFile(*active);
    }

    void SceneDialogsModel::OnSceneStructureEdited(const SceneEvents::SceneStructureEditedEvent& /*event*/) {
        // A removed target is forgotten before a new node can take its address; the next Update() closes the dialog
        static_cast<void>(ResolveTarget());
    }

    void SceneDialogsModel::OnScenesWillRestore() {
        Close();
        _scene = nullptr;
        _node = nullptr;
    }

    Scene* SceneDialogsModel::ResolveTarget() {
        Scene* const active = CoreManager::GetSceneManager().GetActiveScene();
        // A dialog that is open when the editor enters remote mode closes: it adds to the local scene
        const bool local = RemoteSessionRegistry::GetInstance().GetRemote() == nullptr;
        if (local && active != nullptr && active == _scene && _node != nullptr && HierarchyModel::ContainsNode(active->GetRootNode(), _node)) {
            return active;
        }
        _scene = nullptr;
        _node = nullptr;
        return nullptr;
    }

    void SceneDialogsModel::Update() {
        if (!_view.addNodeOpen && !_view.addComponentOpen && !_view.nodeFileOpen) {
            return;
        }
        Scene* const scene = ResolveTarget();
        // A play session holds the scenes: nothing is made of a node while the game runs on it
        if (scene == nullptr || (_view.nodeFileOpen && !CoreManager::GetPlaySession().IsEditing())) {
            Close();
            return;
        }
        if (_view.nodeFileOpen) {
            CheckNodeFile(*scene);
            return;
        }
        _view.canAdd = HierarchyModel::ValidateName(StringView(_view.nodeName.data(), _view.nodeName.size()));
    }

    bool SceneDialogsModel::RunCommand(StringView id, StringView argument) {
        using namespace EditorCommandIds;
        if (id == kSceneDialogsAddNode.View()) {
            AddNode();
        } else if (id == kSceneDialogsAddComponent.View()) {
            AddComponent(argument);
        } else if (id == kSceneDialogsNewNodeFile.View()) {
            MakeNodeFile();
        } else if (id == kSceneDialogsCancel.View()) {
            Close();
        } else {
            return false;
        }
        return true;
    }

    void SceneDialogsModel::AddNode() {
        if (!_view.addNodeOpen || !HierarchyModel::ValidateName(StringView(_view.nodeName.data(), _view.nodeName.size()))) {
            return;
        }
        Scene* const scene = ResolveTarget();
        if (scene == nullptr) {
            Close();
            return;
        }
        SceneNode& parent = *_node;
        if (!HierarchyModel::EditRefusal(parent).empty()) {
            Close();
            return;
        }
        const PoolString name = PoolString::Intern(StringView(_view.nodeName.data(), _view.nodeName.size()));
        if (const IntrusivePtr<SceneNode> node = CoreManager::GetSceneEditHistory().AddNode(*scene, name, &parent)) {
            SceneNodeAddedEvent::Emit(scene, &parent, node.Get());
        }
        Close();
    }

    void SceneDialogsModel::AddComponent(StringView typeName) {
        if (!_view.addComponentOpen) {
            return;
        }
        Scene* const scene = ResolveTarget();
        if (scene == nullptr) {
            Close();
            return;
        }
        if (!HierarchyModel::ComponentRefusal(*_node).empty()) {
            Close();
            return;
        }
        const AbstractFactory<IComponent>& factory = AbstractFactory<IComponent>::GetInstance();
        const ClassMeta* const meta = factory.FindMeta(typeName);
        if (meta == nullptr) {
            return;
        }
        IntrusivePtr<IComponent> component = factory.Create(*meta);
        if (!component) {
            return;
        }
        CoreManager::GetSceneEditHistory().AddComponent(*scene, *_node, std::move(component));
        Close();
    }

    const FileSystem& SceneDialogsModel::NodeFileSystem() const {
        return _fileSystem != nullptr ? *_fileSystem : CoreManager::GetFileSystem();
    }

    NodeFileLoader SceneDialogsModel::MakeNodeFileLoader() const {
        return _fileSystem != nullptr ? MakeFileSystemNodeLoader(*_fileSystem) : CoreManager::GetNodeFileImages().MakeLoader();
    }

    void SceneDialogsModel::CheckNodeFile(const Scene& scene) {
        if (_nodeFileChecked && _checkedNodeFileRef == _view.nodeFileRef) {
            return;
        }
        _nodeFileChecked = true;
        _checkedNodeFileRef = _view.nodeFileRef;
        _view.nodeFileError.clear();
        if (const auto allowed = CheckNodeForFile(scene, *_node); !allowed) {
            _view.nodeFileError = allowed.error();
        } else if (const auto ref = ValidateNewNodeFileRef(NodeFileSystem(), StringView(_view.nodeFileRef.data(), _view.nodeFileRef.size())); !ref) {
            _view.nodeFileError = ref.error();
        }
        _view.canMakeNodeFile = _view.nodeFileError.empty();
    }

    void SceneDialogsModel::MakeNodeFile() {
        if (!_view.nodeFileOpen) {
            return;
        }
        Scene* const scene = ResolveTarget();
        if (scene == nullptr || !CoreManager::GetPlaySession().IsEditing()) {
            Close();
            return;
        }
        const std::expected<PoolString, String> ref = ValidateNewNodeFileRef(NodeFileSystem(), StringView(_view.nodeFileRef.data(), _view.nodeFileRef.size()));
        if (!ref) {
            _view.nodeFileError = ref.error();
            _view.canMakeNodeFile = false;
            return;
        }
        const NodeFileLoader loader = MakeNodeFileLoader();
        const std::expected<SceneNode*, String> instance = ReplaceNodeByNodeFile(CoreManager::GetSceneEditHistory(), *scene, *_node, *ref, NodeFileSystem(), loader);
        if (!instance) {
            _view.nodeFileError = instance.error();
            _view.canMakeNodeFile = false;
            return;
        }
        // The old node is gone: no pointer to it stays
        _node = nullptr;
        Close();
        SceneNodeFileMadeEvent::Emit(scene, *instance);
    }

    void SceneDialogsModel::Close() {
        _view.addNodeOpen = false;
        _view.addComponentOpen = false;
        _view.nodeFileOpen = false;
        _nodeFileChecked = false;
    }

}  // namespace BECore
