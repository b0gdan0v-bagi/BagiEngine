#include "SceneSnapshot.h"

#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <EASTL/algorithm.h>
#include <EASTL/iterator.h>

namespace BECore {

    namespace {

        constexpr StringView kNodeContext = "NodeSnapshot";
        constexpr StringView kComponentContext = "ComponentSnapshot";

        // NodeSnapshot::WithChanges(): a three-way merge of inline node texts, `ours` with what `theirs` holds differently from `base`

        /// Marks the nodes of a text being merged with their runtime ids, which tell them apart; no kept text holds it
        constexpr const char* kIdAttribute = "snapshotId";
        /// What tells the other elements of a list apart
        constexpr const char* kKeyAttributes[] = {kNodeTypeAttribute.data(), "name", kSeveralIdentityAttribute.data()};

        /// The `<node>` element and those in its `<children>`, to any depth, in the order NodeSnapshot notes its nodes
        void ForEachNodeElement(pugi::xml_node node, FunctionRef<void(pugi::xml_node)> callback) {
            callback(node);
            for (pugi::xml_node child : node.child(kChildrenElementName.data()).children(kNodeElementName.data())) {
                ForEachNodeElement(child, callback);
            }
        }

        bool SameText(pugi::xml_node left, pugi::xml_node right) {
            return XmlFieldDiff::CompactText(left) == XmlFieldDiff::CompactText(right);
        }

        bool SameKey(pugi::xml_node left, pugi::xml_node right) {
            const auto sameAttribute = [left, right](const char* name) { return StringView(left.attribute(name).value()) == right.attribute(name).value(); };
            if (StringView(left.name()) != right.name()) {
                return false;
            }
            return left.name() == kNodeElementName ? sameAttribute(kIdAttribute) : eastl::all_of(eastl::begin(kKeyAttributes), eastl::end(kKeyAttributes), sameAttribute);
        }

        Vector<pugi::xml_node> ElementsOf(pugi::xml_node list) {
            Vector<pugi::xml_node> elements;
            for (pugi::xml_node element : list.children()) {
                elements.push_back(element);
            }
            return elements;
        }

        bool Contains(const Vector<pugi::xml_node>& elements, pugi::xml_node element) {
            return eastl::find(elements.begin(), elements.end(), element) != elements.end();
        }

        /// For each element of @p from the one of @p to with its key, null when there is none: those of equal text first, then in order
        Vector<pugi::xml_node> Partners(const Vector<pugi::xml_node>& from, const Vector<pugi::xml_node>& to) {
            Vector<pugi::xml_node> partners(from.size());
            for (const bool sameText : {true, false}) {
                for (size_t i = 0; i < from.size(); ++i) {
                    if (partners[i]) {
                        continue;
                    }
                    const auto found =
                        eastl::find_if(to.begin(), to.end(), [&](pugi::xml_node other) { return !Contains(partners, other) && SameKey(from[i], other) && (!sameText || SameText(from[i], other)); });
                    if (found != to.end()) {
                        partners[i] = *found;
                    }
                }
            }
            return partners;
        }

        /// Whether the field @p name of @p holder is a list whose elements can be told apart, or is not there: an empty one
        bool IsKeyedList(pugi::xml_node holder, const char* name) {
            const pugi::xml_node list = holder.child(name);
            if (holder.attribute(name) || list.next_sibling(name) || list.first_attribute()) {
                return false;
            }
            return eastl::all_of(list.children().begin(), list.children().end(),
                                 [](pugi::xml_node element) { return element.name() == kNodeElementName || element.attribute(kNodeTypeAttribute.data()); });
        }

        void AppendMerged(pugi::xml_node parent, pugi::xml_node ours, pugi::xml_node base, pugi::xml_node theirs);

        /// Appends to @p out the elements of the merged list: what `theirs` added or removed is, and so is its order when it changed that of `base`
        void MergeList(pugi::xml_node out, pugi::xml_node oursList, pugi::xml_node baseList, pugi::xml_node theirsList) {
            struct Item {
                pugi::xml_node ours;
                pugi::xml_node base;
                pugi::xml_node theirs;
            };
            const Vector<pugi::xml_node> ours = ElementsOf(oursList);
            const Vector<pugi::xml_node> base = ElementsOf(baseList);
            const Vector<pugi::xml_node> theirs = ElementsOf(theirsList);
            const Vector<pugi::xml_node> inOurs = Partners(base, ours);
            const Vector<pugi::xml_node> inTheirs = Partners(base, theirs);

            Vector<Item> items;
            for (size_t i = 0; i < base.size(); ++i) {
                items.push_back({inOurs[i], base[i], inTheirs[i]});
            }
            Vector<pugi::xml_node> oursOnly;
            Vector<pugi::xml_node> theirsOnly;
            eastl::copy_if(ours.begin(), ours.end(), eastl::back_inserter(oursOnly), [&inOurs](pugi::xml_node element) { return !Contains(inOurs, element); });
            eastl::copy_if(theirs.begin(), theirs.end(), eastl::back_inserter(theirsOnly), [&inTheirs](pugi::xml_node element) { return !Contains(inTheirs, element); });
            const Vector<pugi::xml_node> added = Partners(oursOnly, theirsOnly);
            for (size_t i = 0; i < oursOnly.size(); ++i) {
                items.push_back({oursOnly[i], {}, added[i]});
            }
            for (const pugi::xml_node element : theirsOnly) {
                if (!Contains(added, element)) {
                    items.push_back({{}, {}, element});
                }
            }

            const auto stays = [](const Item& item) { return !item.base || (item.theirs && (item.ours || !SameText(item.base, item.theirs))); };
            const auto positionIn = [](const Vector<pugi::xml_node>& list, pugi::xml_node element) { return eastl::find(list.begin(), list.end(), element) - list.begin(); };
            bool reordered = false;
            ptrdiff_t last = 0;
            for (const pugi::xml_node element : inTheirs) {
                if (element) {
                    const ptrdiff_t position = positionIn(theirs, element);
                    reordered = reordered || position < last;
                    last = position;
                }
            }
            // The order of one side, with what only the other has behind the element it follows there
            Vector<const Item*> order;
            size_t at = 0;
            for (const bool isFirst : {true, false}) {
                const bool fromTheirs = isFirst == reordered;
                for (const pugi::xml_node element : fromTheirs ? theirs : ours) {
                    const auto item = eastl::find_if(items.begin(), items.end(), [&](const Item& other) { return (fromTheirs ? other.theirs : other.ours) == element; });
                    if (item == items.end() || !stays(*item)) {
                        continue;
                    }
                    const auto placed = eastl::find(order.begin(), order.end(), &*item);
                    if (placed != order.end()) {
                        at = static_cast<size_t>(placed - order.begin()) + 1;
                    } else {
                        order.insert(order.begin() + static_cast<ptrdiff_t>(isFirst ? order.size() : at++), &*item);
                    }
                }
                at = 0;
            }
            for (const Item* item : order) {
                if (item->ours && item->base && item->theirs) {
                    AppendMerged(out, item->ours, item->base, item->theirs);
                } else {
                    out.append_copy(item->theirs ? item->theirs : item->ours);
                }
            }
        }

        /// Appends to @p parent the merge of three writings of one element: field by field, and a list of keyed elements element by element
        void AppendMerged(pugi::xml_node parent, pugi::xml_node ours, pugi::xml_node base, pugi::xml_node theirs) {
            if (SameText(base, theirs)) {
                parent.append_copy(ours);
                return;
            }
            if (SameText(ours, base)) {
                parent.append_copy(theirs);
                return;
            }
            pugi::xml_node out = parent.append_child(ours.name());
            for (const String& field : XmlFieldDiff::FieldNames(ours, theirs)) {
                const char* const name = field.c_str();
                const bool hasElements = ours.child(name).first_child() || theirs.child(name).first_child();
                if (hasElements && IsKeyedList(ours, name) && IsKeyedList(base, name) && IsKeyedList(theirs, name)) {
                    MergeList(out.append_child(name), ours.child(name), base.child(name), theirs.child(name));
                    continue;
                }
                const pugi::xml_node source = XmlFieldDiff::ReadField(theirs, name) == XmlFieldDiff::ReadField(base, name) ? ours : theirs;
                if (const pugi::xml_attribute attribute = source.attribute(name)) {
                    out.append_attribute(name).set_value(attribute.value());
                }
                for (const pugi::xml_node element : source.children(name)) {
                    out.append_copy(element);
                }
            }
        }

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

    size_t CountOfClass(const SceneNode& node, StringView type) {
        return static_cast<size_t>(
            eastl::count_if(node.GetComponents().begin(), node.GetComponents().end(), [type](const IntrusivePtr<IComponent>& component) { return component->GetTypeMeta().typeName == type; }));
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

    NodeSnapshot NodeSnapshot::WithChanges(const NodeSnapshot& from, const NodeSnapshot& to) const {
        const auto read = [](const NodeSnapshot& snapshot, pugi::xml_document& document) {
            if (!document.load_buffer(snapshot._xml.data(), snapshot._xml.size())) {
                return false;
            }
            size_t next = 0;
            ForEachNodeElement(document.document_element(), [&](pugi::xml_node node) { node.append_attribute(kIdAttribute).set_value(snapshot._nodes[next++].id); });
            return true;
        };
        pugi::xml_document ours;
        pugi::xml_document base;
        pugi::xml_document theirs;
        if (!read(*this, ours) || !read(from, base) || !read(to, theirs)) {
            return *this;
        }
        pugi::xml_document merged;
        AppendMerged(merged, ours.document_element(), base.document_element(), theirs.document_element());

        NodeSnapshot result = *this;
        result._nodes.clear();
        ForEachNodeElement(merged.document_element(), [&](pugi::xml_node node) {
            const pugi::xml_attribute mark = node.attribute(kIdAttribute);
            const uint64_t id = mark.as_ullong();
            const auto isIt = [id](const Kept& kept) { return kept.id == id; };
            const auto later = eastl::find_if(to._nodes.begin(), to._nodes.end(), isIt);
            result._nodes.push_back(later != to._nodes.end() ? *later : *eastl::find_if(_nodes.begin(), _nodes.end(), isIt));
            node.remove_attribute(mark);
        });
        result._xml = XmlFieldDiff::CompactText(merged.document_element());
        return result;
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
