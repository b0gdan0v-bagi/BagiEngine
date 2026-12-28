#include "SceneSnapshot.h"

#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kNodeContext = "NodeSnapshot";
        constexpr StringView kComponentContext = "ComponentSnapshot";

    }  // namespace

    NodePlace PlaceOf(const SceneNode& node) {
        const SceneNode* const parent = node.GetParent();
        if (parent == nullptr) {
            return {};
        }
        const auto& siblings = parent->GetChildren();
        const auto at = eastl::find_if(siblings.begin(), siblings.end(), [&node](const IntrusivePtr<SceneNode>& child) { return child.Get() == &node; });
        return {parent->GetRuntimeId(), static_cast<size_t>(at - siblings.begin())};
    }

    void AppendSourceRefsUpFrom(const SceneNode& node, Vector<PoolString>& into) {
        for (const SceneNode* at = &node; at != nullptr; at = at->GetParent()) {
            if (!at->GetSourceRef().Empty()) {
                into.push_back(at->GetSourceRef());
            }
        }
    }

    size_t ComponentIndexOf(const SceneNode& node, const IComponent& component) {
        const auto& components = node.GetComponents();
        const auto at = eastl::find_if(components.begin(), components.end(), [&component](const IntrusivePtr<IComponent>& other) { return other.Get() == &component; });
        ASSERT(at != components.end());
        return static_cast<size_t>(at - components.begin());
    }

    uint32_t ComponentOrdinalOf(const SceneNode& node, const IComponent& component) {
        const StringView type = component.GetTypeMeta().typeName;
        uint32_t ordinal = 0;
        for (const IntrusivePtr<IComponent>& other : node.GetComponents()) {
            if (other.Get() == &component) {
                break;
            }
            ordinal += other->GetTypeMeta().typeName == type ? 1u : 0u;
        }
        return ordinal;
    }

    IComponent* FindComponentByOrdinal(const SceneNode& node, StringView type, uint32_t ordinal) {
        for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
            if (component->GetTypeMeta().typeName == type && ordinal-- == 0) {
                return component.Get();
            }
        }
        return nullptr;
    }

    NodeSnapshot NodeSnapshot::Of(const SceneNode& node) {
        NodeSnapshot snapshot;
        snapshot._place = PlaceOf(node);
        pugi::xml_document document;
        // The unsaved fields too: what comes back is what was there, not what a file would say
        AppendNodeElement(document, node, NodeWriteOptions{.skipGenerated = true, .keepUnsavedFields = true});
        snapshot._xml = XmlFieldDiff::CompactText(document.document_element());
        snapshot.Keep(node);
        if (const SceneNode* const parent = node.GetParent()) {
            AppendSourceRefsUpFrom(*parent, snapshot._above);
        }
        return snapshot;
    }

    void NodeSnapshot::Keep(const SceneNode& node) {
        _nodes.push_back({node.GetRuntimeId(), node.GetEditorFlags(), node.IsGenerated(), node.GetSourceRef()});
        for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
            if (!child->IsGenerated()) {
                Keep(*child);
            }
        }
    }

    bool NodeSnapshot::GiveBack(SceneNode& node, size_t& next) const {
        if (next == _nodes.size()) {
            return false;
        }
        const Kept& kept = _nodes[next++];
        node.RestoreRuntimeId(kept.id, {});
        node.SetEditorFlags(kept.flags);
        node.SetGenerated(kept.generated);
        node.SetSourceRef(kept.sourceRef);
        return eastl::all_of(node.GetChildren().begin(), node.GetChildren().end(), [&](const IntrusivePtr<SceneNode>& child) { return GiveBack(*child, next); });
    }

    SceneNode* NodeSnapshot::Restore(Scene& scene) const {
        SceneNode* const parent = FindNodeByRuntimeId(scene.GetRootNode(), _place.parent);
        if (parent == nullptr || _nodes.empty() || FindNodeByRuntimeId(scene.GetRootNode(), _nodes.front().id) != nullptr) {
            return nullptr;
        }
        XmlDeserializer reader;
        if (!reader.LoadFromString(_xml)) {
            return nullptr;
        }
        IntrusivePtr<SceneNode> node = DeserializeNode(reader, kNodeContext);
        // Before the wiring: a component may look at the node when it is attached, and may add children that were not noted
        size_t next = 0;
        if (!GiveBack(*node, next) || next != _nodes.size()) {
            return nullptr;
        }
        SceneNode* const restored = node.Get();
        return scene.InsertNode(eastl::move(node), parent, _place.index) ? restored : nullptr;
    }

    void NodeSnapshot::AppendIdsBelow(Vector<uint64_t>& into) const {
        // The first one is the node itself
        for (size_t i = 1; i < _nodes.size(); ++i) {
            into.push_back(_nodes[i].id);
        }
    }

    void NodeSnapshot::AppendSourceRefs(Vector<PoolString>& into) const {
        into.insert(into.end(), _above.begin(), _above.end());
        for (const Kept& kept : _nodes) {
            if (!kept.sourceRef.Empty()) {
                into.push_back(kept.sourceRef);
            }
        }
    }

    bool NodeSnapshot::HoldsSameContent(const NodeSnapshot& other) const {
        const auto sameId = [](const Kept& left, const Kept& right) { return left.id == right.id; };
        return _xml == other._xml && _nodes.size() == other._nodes.size() && eastl::equal(_nodes.begin(), _nodes.end(), other._nodes.begin(), sameId);
    }

    NodeSnapshot NodeSnapshot::Reparented(uint64_t parent) const {
        NodeSnapshot copy = *this;
        copy._place.parent = parent;
        return copy;
    }

    NodeSnapshot NodeSnapshot::At(const NodePlace& place) const {
        NodeSnapshot copy = *this;
        copy._place = place;
        return copy;
    }

    NodeSnapshot NodeSnapshot::WithEditorFlagsOf(const NodeSnapshot& other) const {
        NodeSnapshot copy = *this;
        for (Kept& kept : copy._nodes) {
            const auto found = eastl::find_if(other._nodes.begin(), other._nodes.end(), [&kept](const Kept& node) { return node.id == kept.id; });
            if (found != other._nodes.end()) {
                kept.flags = found->flags;
            }
        }
        return copy;
    }

    void NodeSnapshot::HandOver(const SceneNode& old, SceneNode& fresh) {
        fresh.RestoreRuntimeId(old.GetRuntimeId(), {});
        fresh.SetEditorFlags(old.GetEditorFlags());
        const auto& children = fresh.GetChildren();
        for (size_t i = 0; i < children.size(); ++i) {
            const PoolString name = children[i]->GetName();
            auto ordinal = eastl::count_if(children.begin(), children.begin() + static_cast<ptrdiff_t>(i), [name](const IntrusivePtr<SceneNode>& earlier) { return earlier->GetName() == name; });
            const auto partner = eastl::find_if(old.GetChildren().begin(), old.GetChildren().end(),
                                                [name, &ordinal](const IntrusivePtr<SceneNode>& child) { return !child->IsGenerated() && child->GetName() == name && ordinal-- == 0; });
            if (partner != old.GetChildren().end()) {
                HandOver(**partner, *children[i]);
            }
        }
    }

    ComponentSnapshot ComponentSnapshot::Of(const IComponent& component) {
        const SceneNode& node = component.GetNode();
        ComponentSnapshot snapshot;
        snapshot._node = node.GetRuntimeId();
        snapshot._index = ComponentIndexOf(node, component);
        pugi::xml_document document;
        AppendComponentElement(document, component, NodeWriteOptions{.keepUnsavedFields = true});
        snapshot._xml = XmlFieldDiff::CompactText(document.document_element());
        AppendSourceRefsUpFrom(node, snapshot._sources);
        return snapshot;
    }

    void ComponentSnapshot::AppendSourceRefs(Vector<PoolString>& into) const {
        into.insert(into.end(), _sources.begin(), _sources.end());
    }

    IComponent* ComponentSnapshot::Restore(Scene& scene) const {
        SceneNode* const node = FindNodeByRuntimeId(scene.GetRootNode(), _node);
        pugi::xml_document document;
        if (node == nullptr || !document.load_buffer(_xml.data(), _xml.size())) {
            return nullptr;
        }
        IntrusivePtr<IComponent> component = DeserializeComponent(document.document_element(), kComponentContext);
        IComponent* const restored = component.Get();
        return node->InsertComponent(eastl::move(component), _index) ? restored : nullptr;
    }

}  // namespace BECore
