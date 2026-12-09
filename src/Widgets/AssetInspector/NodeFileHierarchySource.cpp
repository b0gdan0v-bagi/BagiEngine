#include "NodeFileHierarchySource.h"

#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Widgets/AssetInspector/NodeFileView.h>
#include <Widgets/EditorLayout/IconTable.h>
#include <Widgets/SceneEditor/HierarchyModel.h>

namespace BECore {

    bool NodeFileHierarchySource::Update() {
        _opening = false;
        if (_generation == _view.GetGeneration()) {
            return false;
        }
        _generation = _view.GetGeneration();
        _rows.clear();
        _clicked = nullptr;
        if (SceneNode* const root = _view.GetRoot()) {
            AddRow(*root);
            _opening = !_opened;
            _opened = true;
        }
        return true;
    }

    uint32_t NodeFileHierarchySource::AddRow(SceneNode& node) {
        const uint32_t index = static_cast<uint32_t>(_rows.size());
        _rows.emplace_back();
        _path.clear();
        AppendSceneNodePath(_path, node);
        _rows[index].node = &node;
        _rows[index].id = static_cast<uintptr_t>(StringUtils::GetHash(_path));
        for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
            // The recursion grows `_rows`: the row is reached by its index
            const uint32_t childIndex = AddRow(*child);
            _rows[index].children.push_back(childIndex);
        }
        return index;
    }

    HierarchyRow NodeFileHierarchySource::GetRoot() const {
        return _rows.empty() ? HierarchyRow{} : HandleOf(0);
    }

    size_t NodeFileHierarchySource::GetChildCount(HierarchyRow row) const {
        return RowOf(row).children.size();
    }

    HierarchyRow NodeFileHierarchySource::GetChild(HierarchyRow row, size_t index) const {
        return HandleOf(RowOf(row).children[index]);
    }

    const char* NodeFileHierarchySource::GetName(HierarchyRow row) const {
        return RowOf(row).node->GetName().CStr();
    }

    const char* NodeFileHierarchySource::GetIcon(HierarchyRow row) const {
        return IconOfNode(*RowOf(row).node);
    }

    const void* NodeFileHierarchySource::GetId(HierarchyRow row) const {
        // ImGui takes the value of this pointer as the id and never reads through it
        return reinterpret_cast<const void*>(RowOf(row).id);
    }

    bool NodeFileHierarchySource::HasComponent(HierarchyRow row, StringView type) const {
        for (const IntrusivePtr<IComponent>& component : RowOf(row).node->GetComponents()) {
            if (component->GetTypeMeta().typeName == type) {
                return true;
            }
        }
        return false;
    }

    void NodeFileHierarchySource::CollectComponentTypes(Vector<String>& out) const {
        out.clear();
        if (_rows.empty()) {
            return;
        }
        Vector<StringView> types;
        HierarchyModel::CollectComponentTypes(*_rows[0].node, types);
        for (const StringView type : types) {
            out.emplace_back(type.data(), type.size());
        }
    }

    bool NodeFileHierarchySource::IsSelected(HierarchyRow row) const {
        return RowOf(row).node == _view.GetSelected();
    }

    void NodeFileHierarchySource::Click(HierarchyRow row, uint32_t /*modifiers*/) {
        _clicked = RowOf(row).node;
    }

}  // namespace BECore
