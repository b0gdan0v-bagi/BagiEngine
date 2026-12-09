#include "NodeFileView.h"

#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/SceneNodePath.h>

namespace BECore {

    namespace {

        /// A tree read from a file is wired to no scene, so its nodes know no parent until told: the paths and the ancestors need them
        IntrusivePtr<SceneNode> MakeLinkedView(const NodeFileDocument& document) {
            IntrusivePtr<SceneNode> view = document.MakeView();
            if (view) {
                view->LinkParents();
            }
            return view;
        }

        SceneNode* FindByPath(SceneNode& root, StringView path, String& segment) {
            if (path.empty()) {
                return &root;
            }
            const std::expected<SceneNode*, StringView> found = FindSceneNodeByPath(root, path, segment);
            return found ? *found : nullptr;
        }

    }  // namespace

    bool NodeFileView::Sync(const NodeFileDocument& document) {
        if (_edited && _document == &document && _revision == document.GetRevision()) {
            return false;
        }
        const uint64_t revision = document.GetRevision();
        IntrusivePtr<SceneNode> edited = MakeLinkedView(document);
        IntrusivePtr<SceneNode> reference = MakeLinkedView(document);
        _document = &document;
        if (!edited || !reference) {
            Clear();
            return false;
        }
        _revision = revision;
        _edited = std::move(edited);
        _reference = std::move(reference);
        ++_generation;
        FindSelection();
        return true;
    }

    void NodeFileView::Invalidate() {
        Clear();
    }

    void NodeFileView::Clear() {
        _edited.Reset();
        _reference.Reset();
        _selected = nullptr;
        _selectedReference = nullptr;
    }

    void NodeFileView::FindSelection() {
        _selected = FindByPath(*_edited, _selectedPath, _segment);
        _selectedReference = _selected != nullptr ? FindByPath(*_reference, _selectedPath, _segment) : nullptr;
        if (_selectedReference == nullptr) {
            _selectedPath.clear();
            _selected = _edited.Get();
            _selectedReference = _reference.Get();
        }
    }

    void NodeFileView::Select(const SceneNode* node) {
        if (!_edited) {
            return;
        }
        _path.clear();
        const bool below = node != nullptr && node != _edited.Get() && node->IsDescendantOf(*_edited);
        if (below) {
            AppendSceneNodePath(_path, *node);
        }
        _selectedPath = _path;
        FindSelection();
    }

    SceneNode* NodeFileView::FindReference(const SceneNode& node) {
        if (!_edited || !_reference) {
            return nullptr;
        }
        if (&node == _edited.Get()) {
            return _reference.Get();
        }
        if (!node.IsDescendantOf(*_edited)) {
            return nullptr;
        }
        _path.clear();
        AppendSceneNodePath(_path, node);
        return FindByPath(*_reference, _path, _segment);
    }

    bool NodeFileView::IsInstance(const SceneNode& node) {
        for (const SceneNode* at = &node; at->GetParent() != nullptr; at = at->GetParent()) {
            if (!at->GetSourceRef().Empty()) {
                return true;
            }
        }
        return false;
    }

    ContentAddress NodeFileView::AddressOf(const SceneNode& node, const IComponent* component) {
        ContentAddress address;
        if (node.GetParent() != nullptr) {
            String path;
            AppendSceneNodePath(path, node);
            address.node = SceneNodeRef{std::move(path), 0};
        }
        if (component != nullptr) {
            const StringView type = component->GetTypeMeta().typeName;
            address.component = String(type);
            for (const auto& other : node.GetComponents()) {
                if (other.Get() == component) {
                    break;
                }
                if (other->GetTypeMeta().typeName == type) {
                    ++address.index;
                }
            }
        }
        return address;
    }

}  // namespace BECore
