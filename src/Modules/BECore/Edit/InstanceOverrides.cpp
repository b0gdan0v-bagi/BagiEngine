#include "InstanceOverrides.h"

#include <BECore/Edit/ComponentEditState.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/EditInternal.h>
#include <BECore/Edit/EditJournal.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/HashSerializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/UI/UICanvasComponent.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kElementsField = "elements";

        constexpr const char* kSecondOfType = "a node holds one component of this class, so a second one that the node file holds is left as it is";
        constexpr const char* kComponentInTheWay = "the node holds a component of that type: revert the added one first";
        constexpr const char* kChildInTheWay = "a child of that name is in the way: revert the added one first";
        constexpr const char* kElementInTheWay = "an element of that name is in the way: revert the added one first";
        constexpr const char* kNoStepOfNodeField = "the history keeps no step of this field of a node";
        constexpr const char* kIdOfReferences = "references name the node by this id: it is neither reverted nor written into the node file";

        /// The fields of a node that are its tree and its link, which are compared node by node
        bool IsNodeTreeField(const FieldRef& field) {
            const StringView name = field.field->name;
            return field.owner->Hash() == SceneNode::GetStaticTypeMeta().typeHash && (name == kComponentsElementName || name == kChildrenElementName || name == kNodeSourceAttribute);
        }

        bool IsSameChild(const SceneNode& live, const SceneNode& prefab) {
            return live.GetTypeMeta() == prefab.GetTypeMeta() && live.GetSourceRef() == prefab.GetSourceRef();
        }

        /// Pairs the authored children of a node, taken in their order, with those of its prefab: by the n-th of a name, the class and the node file
        class ChildPairing {
        public:
            ChildPairing(const SceneNode& live, const SceneNode& prefab) : _live(live), _prefab(prefab) {}

            /// The place among the children of the prefab of the one @p child still is; one that moved ahead of a paired one is none
            Optional<size_t> Take(const SceneNode& child) {
                size_t ordinal = 0;
                for (const IntrusivePtr<SceneNode>& earlier : _live.GetChildren()) {
                    if (earlier.Get() == &child) {
                        break;
                    }
                    ordinal += !earlier->IsGenerated() && earlier->GetName() == child.GetName() ? 1u : 0u;
                }
                const auto& children = _prefab.GetChildren();
                for (size_t i = 0; i < children.size(); ++i) {
                    if (children[i]->GetName() == child.GetName() && ordinal-- == 0) {
                        if (i < _next || !IsSameChild(child, *children[i])) {
                            return {};
                        }
                        _next = i + 1;
                        return i;
                    }
                }
                return {};
            }

        private:
            const SceneNode& _live;
            const SceneNode& _prefab;
            size_t _next = 0;
        };

        /// One item of a list of components, elements or UI components
        struct ListItem {
            PoolString key;
            uint64_t type = 0;
            size_t at = 0;             // in the list itself, which may hold empty places
            PoolString identity = {};  // SeveralIdentityOf(), for a component of a class held more than once
        };

        struct ListPairs {
            Vector<Optional<size_t>> partner;  // per live item: the item of the prefab it still is
            Vector<Optional<size_t>> liveOf;   // per item of the prefab: the live one
            bool reordered = false;            // items that are in both stand in another order
        };

        bool IsSameName(const ListItem& item, const ListItem& other) {
            return item.key == other.key && item.identity == other.identity;
        }

        /// The places in @p items of those with the key and identity of @p name
        Vector<size_t> PlacesOfName(const Vector<ListItem>& items, const ListItem& name) {
            Vector<size_t> places;
            for (size_t i = 0; i < items.size(); ++i) {
                if (IsSameName(items[i], name)) {
                    places.push_back(i);
                }
            }
            return places;
        }

        /// Per live item: the item of the prefab that is the n-th of its key and identity, as it is of its own
        Vector<Optional<size_t>> NthOfName(const Vector<ListItem>& live, const Vector<ListItem>& prefab) {
            Vector<Optional<size_t>> candidates(live.size());
            for (size_t i = 0; i < live.size(); ++i) {
                size_t ordinal = static_cast<size_t>(eastl::count_if(live.begin(), live.begin() + static_cast<ptrdiff_t>(i), [&](const ListItem& item) { return IsSameName(item, live[i]); }));
                for (size_t j = 0; j < prefab.size(); ++j) {
                    if (IsSameName(prefab[j], live[i]) && ordinal-- == 0) {
                        candidates[i] = j;
                        break;
                    }
                }
            }
            return candidates;
        }

        /// By the candidate of each live item, and the class; one that moved ahead of a paired one is no pair
        ListPairs PairItems(const Vector<ListItem>& live, const Vector<ListItem>& prefab, const Vector<Optional<size_t>>& candidates) {
            ListPairs pairs{Vector<Optional<size_t>>(live.size()), Vector<Optional<size_t>>(prefab.size()), false};
            size_t next = 0;
            for (size_t i = 0; i < live.size(); ++i) {
                if (!candidates[i] || prefab[*candidates[i]].type != live[i].type) {
                    continue;
                }
                const size_t j = *candidates[i];
                if (j < next) {
                    pairs.reordered = true;
                    continue;
                }
                pairs.partner[i] = j;
                pairs.liveOf[j] = i;
                next = j + 1;
            }
            return pairs;
        }

        ListPairs PairItems(const Vector<ListItem>& live, const Vector<ListItem>& prefab) {
            return PairItems(live, prefab, NthOfName(live, prefab));
        }

        /// The matching that keeps the order of both sides and has the most exact pairs, then the most pairs; on a tie the earlier live item takes a partner, the
        /// earliest it can. @p isExact holds one row of @p baseCount per live item. Per live item: the place of its partner among the base ones
        Vector<Optional<size_t>> MatchInOrder(size_t liveCount, size_t baseCount, const Vector<bool>& isExact) {
            // One exact pair outweighs any number of others
            const size_t exactWorth = eastl::min(liveCount, baseCount) + 1;
            const auto worth = [&](size_t i, size_t j) { return isExact[i * baseCount + j] ? exactWorth + 1 : size_t{1}; };
            const size_t row = baseCount + 1;
            Vector<size_t> best((liveCount + 1) * row, 0);  // of the items from i and j on
            for (size_t i = liveCount; i-- > 0;) {
                for (size_t j = baseCount; j-- > 0;) {
                    best[i * row + j] = eastl::max(worth(i, j) + best[(i + 1) * row + j + 1], eastl::max(best[i * row + j + 1], best[(i + 1) * row + j]));
                }
            }
            Vector<Optional<size_t>> partners(liveCount);
            for (size_t i = 0, j = 0; i < liveCount && j < baseCount;) {
                if (best[i * row + j] == worth(i, j) + best[(i + 1) * row + j + 1]) {
                    partners[i++] = j++;
                } else if (best[i * row + j] == best[i * row + j + 1]) {
                    ++j;
                } else {
                    ++i;
                }
            }
            return partners;
        }

        /// Where the item @p removed of the prefab goes back into the live list: behind the one it follows that is still there. @p liveAt gives the place of a live item
        template <typename TLiveAt>
        size_t PlaceBack(const Vector<Optional<size_t>>& liveOf, size_t removed, const TLiveAt& liveAt) {
            while (removed-- > 0) {
                if (liveOf[removed]) {
                    return liveAt(*liveOf[removed]) + 1;
                }
            }
            return 0;
        }

        bool AreToldApartByKey(const Vector<ListItem>& items) {
            for (size_t i = 0; i < items.size(); ++i) {
                if (items[i].key.Empty() || eastl::any_of(items.begin(), items.begin() + static_cast<ptrdiff_t>(i), [&](const ListItem& other) { return other.key == items[i].key; })) {
                    return false;
                }
            }
            return true;
        }

        /// Those of a class that @p node or @p other holds several of are told apart by their identity too, as the override writer pairs them
        Vector<ListItem> ComponentItems(const SceneNode& node, const SceneNode& other) {
            Vector<ListItem> items;
            const auto& components = node.GetComponents();
            for (size_t i = 0; i < components.size(); ++i) {
                const StringView type = components[i]->GetTypeMeta().typeName;
                ListItem item{PoolString::Intern(type), components[i]->GetTypeMeta().typeHash, i};
                if (components[i]->AllowsSeveral() && (CountOfClass(node, type) > 1 || CountOfClass(other, type) > 1)) {
                    item.identity = SeveralIdentityOf(*components[i]);
                }
                items.push_back(item);
            }
            return items;
        }

        Vector<ListItem> PartItems(const UIElement& element) {
            Vector<ListItem> items;
            for (size_t i = 0; i < element.components.size(); ++i) {
                if (const UIComponent* const part = element.components[i].Get()) {
                    items.push_back({PoolString::Intern(part->GetTypeMeta().typeName), part->GetTypeMeta().typeHash, i});
                }
            }
            return items;
        }

        uint32_t OrdinalOfKey(const Vector<ListItem>& items, size_t at) {
            return static_cast<uint32_t>(eastl::count_if(items.begin(), items.begin() + static_cast<ptrdiff_t>(at), [&](const ListItem& item) { return item.key == items[at].key; }));
        }

        size_t CountOfKey(const Vector<ListItem>& items, PoolString key) {
            return static_cast<size_t>(eastl::count_if(items.begin(), items.end(), [key](const ListItem& item) { return item.key == key; }));
        }

    }  // namespace

    size_t CountAuthoredNamed(const SceneNode& parent, PoolString name) {
        return static_cast<size_t>(
            eastl::count_if(parent.GetChildren().begin(), parent.GetChildren().end(), [name](const IntrusivePtr<SceneNode>& child) { return !child->IsGenerated() && child->GetName() == name; }));
    }

    size_t CountOfClass(const SceneNode& node, StringView type) {
        return static_cast<size_t>(
            eastl::count_if(node.GetComponents().begin(), node.GetComponents().end(), [type](const IntrusivePtr<IComponent>& component) { return component->GetTypeMeta().typeName == type; }));
    }

    String JoinNames(const Vector<PoolString>& names) {
        String text;
        for (const PoolString name : names) {
            if (!text.empty()) {
                text += "/";
            }
            text += name.CStr();
        }
        return text;
    }

    bool InstanceOverride::SameTarget(const InstanceOverride& other) const {
        return kind == other.kind && node == other.node && child == other.child && componentType == other.componentType && componentOrdinal == other.componentOrdinal && elements == other.elements &&
               part == other.part && field == other.field && name == other.name && ordinal == other.ordinal;
    }

    UIElement* FindAuthoredElement(const UICanvasComponent& canvas, const UIElementPath& indices) {
        const Vector<IntrusivePtr<UIElement>>* list = &canvas._elements;
        UIElement* element = nullptr;
        for (const uint32_t index : indices) {
            if (index >= list->size() || !(*list)[index]) {
                return nullptr;
            }
            element = (*list)[index].Get();
            list = &element->children;
        }
        return element;
    }

    bool IsFieldKind(InstanceOverrideKind kind) {
        return kind == InstanceOverrideKind::NodeField || kind == InstanceOverrideKind::ComponentField || kind == InstanceOverrideKind::ElementField;
    }

    const char* InstanceOverride::ApplyRefusal() const {
        if (refusal.empty()) {
            return nullptr;
        }
        switch (kind) {
            case InstanceOverrideKind::ChildRemoved:
            case InstanceOverrideKind::ElementRemoved:
                return nullptr;
            case InstanceOverrideKind::ComponentRemoved:
                return !_identity && componentOrdinal > 0 ? refusal.c_str() : nullptr;
            default:
                return refusal.c_str();
        }
    }

    bool InstanceOverride::IsRecordedRemoval() const {
        return kind == InstanceOverrideKind::ChildRemoved || (kind == InstanceOverrideKind::ComponentRemoved && _identity);
    }

    bool InstanceOverride::IsOfComponent(uint64_t nodeId, StringView type, uint32_t ordinal) const {
        if (node != nodeId || componentType != type) {
            return false;
        }
        return kind == InstanceOverrideKind::ComponentRemoved && _identity ? _movedTo == ordinal : componentOrdinal == ordinal;
    }

    EditKey InstanceOverride::MakeEditKey() const {
        switch (kind) {
            case InstanceOverrideKind::ComponentRemoved:
                if (_identity) {
                    return EditKey::OfComponentRemoved(node, componentType, *_identity, _removalOrdinal);
                }
                return EditKey::OfComponent(node, componentType, componentOrdinal);
            case InstanceOverrideKind::ComponentAdded:
            case InstanceOverrideKind::WholeComponent:
                return EditKey::OfComponent(node, componentType, componentOrdinal);
            case InstanceOverrideKind::ElementAdded:
            case InstanceOverrideKind::ElementRemoved:
            case InstanceOverrideKind::PartAdded:
            case InstanceOverrideKind::PartRemoved:
                return EditKey::OfElementList(node, componentType, componentOrdinal);
            case InstanceOverrideKind::ChildAdded:
                return EditKey::OfChildAdded(node, child);
            case InstanceOverrideKind::ChildRemoved:
                return EditKey::OfChildRemoved(node, name, _removalOrdinal);
            default:
                break;
        }
        EditKey key;
        key.node = node;
        key.componentType = componentType;
        key.componentOrdinal = componentOrdinal;
        key.part = part;
        key.field = field != nullptr ? field->name : StringView{};
        for (const PoolString element : elements) {
            key.elements.push_back(element);
        }
        return key;
    }

    Vector<EditKey> KeysLeavingWith(const InstanceOverride& item, Span<const InstanceOverride> list, FunctionRef<bool(const InstanceOverride&)> isGone) {
        Vector<EditKey> keys;
        const auto leaves = [&](const EditKey& key) {
            const auto stays = [&](const InstanceOverride& other) { return other.MakeEditKey() == key && !isGone(other); };
            if (eastl::none_of(list.begin(), list.end(), stays)) {
                keys.push_back(key);
            }
        };
        leaves(item.MakeEditKey());
        if (item.kind == InstanceOverrideKind::WholeComponent) {
            leaves(EditKey::OfElementList(item.node, item.componentType, item.componentOrdinal));
        }
        return keys;
    }

    bool InstanceOverrides::IsEdited(const InstanceOverride& item, const EditJournal& journal) {
        if (item.IsRecordedRemoval()) {
            return item._removalOrdinal < journal.CountRemovals(item.MakeEditKey());
        }
        if (journal.Has(item.MakeEditKey())) {
            return true;
        }
        // A component whose element lists changed is one item, whichever of the two the person edited
        return item.kind == InstanceOverrideKind::WholeComponent && journal.Has(EditKey::OfElementList(item.node, item.componentType, item.componentOrdinal));
    }

    /// One making of the list: walks the live nodes beside their prefabs
    class InstanceOverrides::Comparison {
    public:
        explicit Comparison(InstanceOverrides& owner) : _owner(owner), _ledger(CoreManager::GetDrawWriteLedger()) {}

        /// @p path names @p node below the asked one; empty for that one
        void Node(SceneNode& node, const SceneNode& prefab, const String& path) {
            NodeFields(node, prefab, path);
            Components(node, prefab, path);
            Children(node, prefab, path);
        }

        /// @p child is not in the prefab of @p parent. @p path names the child
        void AddedChild(const SceneNode& parent, SceneNode& child, const String& path) {
            InstanceOverride item;
            item.kind = InstanceOverrideKind::ChildAdded;
            item.node = parent.GetRuntimeId();
            item.child = child.GetRuntimeId();
            item.label = path.empty() ? "child {} added"_format(child.GetName().CStr()) : "child {} added"_format(path);
            _owner._items.push_back(eastl::move(item));
        }

        /// At and below a node that no prefab has: the instances there are read against their own node files
        void Unpaired(SceneNode& node, const String& path) {
            if (!node.GetSourceRef().Empty()) {
                if (const SceneNode* const prefab = _owner.Prefab(node.GetSourceRef())) {
                    Node(node, *prefab, path);
                }
                return;
            }
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                if (!child->IsGenerated()) {
                    Unpaired(*child, Below(path, child->GetName()));
                }
            }
        }

    private:
        /// The component a comparison is in
        struct Site {
            IComponent& live;
            uint64_t node = 0;
            StringView type;
            uint32_t ordinal = 0;
            const String& path;
            const String& name;  // what a label calls it
        };

        /// The element a comparison is in: how it is named and where it stands in `elements`
        struct Trail {
            Vector<PoolString> names;
            UIElementPath indices;
        };

        static String Below(const String& path, PoolString name) {
            return path.empty() ? String(name.CStr()) : "{}/{}"_format(path, name.CStr());
        }

        /// The class of @p component and, when the node or its file holds several of it, what tells it from them
        static String NameOf(const IComponent& component, bool several) {
            const StringView type = component.GetTypeMeta().typeName;
            const StringView label = component.GetInstanceLabel();
            return several && !label.empty() ? "{}[{}]"_format(type, label) : String(type.data(), type.size());
        }

        static String Labelled(const String& path, const String& text) {
            return path.empty() ? text : "{}: {}"_format(path, text);
        }

        static InstanceOverride ItemOf(InstanceOverrideKind kind, const Site& site) {
            InstanceOverride item;
            item.kind = kind;
            item.node = site.node;
            item.componentType = site.type;
            item.componentOrdinal = site.ordinal;
            return item;
        }

        /// An item about the element at @p trail, or its UI component @p part; @p what ends the label
        void AddElementItem(InstanceOverride item, const Site& site, const Trail& trail, StringView part, const String& what) {
            item.elements = trail.names;
            item.part = part;
            String text = "{} {}"_format(site.type, JoinNames(trail.names));
            if (!part.empty()) {
                text += " {}"_format(part);
            }
            text += what;
            item.label = Labelled(site.path, text);
            _owner._items.push_back(eastl::move(item));
        }

        void NodeFields(SceneNode& node, const SceneNode& prefab, const String& path) {
            const TypedRef live = TypedRef::Of(node);
            // A reference cannot change the class, so another one has nothing to compare field by field
            if (!live || node.GetTypeMeta() != prefab.GetTypeMeta()) {
                return;
            }
            const TypedRef base = TypedRef::Of(prefab);
            for (const FieldRef& field : _owner._nodeFields.Of(*live.type)) {
                const StringView name = field.field->name;
                // The identity of an instance is no override: a revert would take it, and Apply would put it into the node file
                if (name == kNodeInstanceIdAttribute) {
                    continue;
                }
                String prefabText = SaveReflectedField(base, field);
                if (SaveReflectedField(live, field) == prefabText) {
                    continue;
                }
                InstanceOverride item;
                item.kind = InstanceOverrideKind::NodeField;
                item.node = node.GetRuntimeId();
                item.field = field.field;
                item.prefab = eastl::move(prefabText);
                item.label = Labelled(path, String(name.data(), name.size()));
                item._prefabNode = &prefab;
                if (name == kNodeRefIdAttribute) {
                    item.refusal = kIdOfReferences;
                } else if (name != kNameField && name != kLayerField) {
                    item.refusal = kNoStepOfNodeField;
                }
                _owner._items.push_back(eastl::move(item));
            }
        }

        /// Names the component @p at of @p prefab for @p item, when its class allows several
        static void NameInFile(InstanceOverride& item, const SceneNode& prefab, size_t at) {
            const IComponent& component = *prefab.GetComponents()[at];
            if (!component.AllowsSeveral()) {
                return;
            }
            item._identity = SeveralIdentityOf(component);
            for (size_t i = 0; i < at; ++i) {
                const IComponent& earlier = *prefab.GetComponents()[i];
                item._identityOrdinal += earlier.GetTypeMeta() == component.GetTypeMeta() && SeveralIdentityOf(earlier) == *item._identity ? 1u : 0u;
            }
        }

        /// Whether the component of @p site differs in nothing from @p prefab
        bool IsExactTwin(const Site& site, const IComponent& prefab) {
            const size_t start = _owner._items.size();
            const bool exact = Component(site, prefab) && _owner._items.size() == start;
            _owner._items.resize(start);
            return exact;
        }

        /// What the pairing of the components knows of those of one identity that the node or its file holds several of
        struct Twins {
            Vector<Optional<size_t>> candidates;  // per live component: the one of the file it may be
            Vector<bool> isExact;                 // per live component: its candidate differs in nothing from it
        };

        /// Twins are matched by their values, the unchanged ones first, so that a removal or a move among them is read as one and no change is made up for those that
        /// stayed. The others stay with the n-th of their name
        Twins MatchTwins(SceneNode& node, const SceneNode& prefab, const Vector<ListItem>& live, const Vector<ListItem>& base, const String& path) {
            Twins twins{NthOfName(live, base), Vector<bool>(live.size(), false)};
            const String unnamed;  // the items of a trial comparison are dropped, so their labels are never read
            for (size_t first = 0; first < live.size(); ++first) {
                if (!node.GetComponents()[first]->AllowsSeveral()) {
                    continue;
                }
                const Vector<size_t> own = PlacesOfName(live, live[first]);
                const Vector<size_t> held = PlacesOfName(base, live[first]);
                if (own.front() != first || (own.size() < 2 && held.size() < 2)) {
                    continue;
                }
                Vector<bool> isExact(own.size() * held.size(), false);
                for (size_t x = 0; x < own.size(); ++x) {
                    IComponent& component = *node.GetComponents()[own[x]];
                    const Site site{component, node.GetRuntimeId(), component.GetTypeMeta().typeName, OrdinalOfKey(live, own[x]), path, unnamed};
                    for (size_t y = 0; y < held.size(); ++y) {
                        isExact[x * held.size() + y] = IsExactTwin(site, *prefab.GetComponents()[held[y]]);
                    }
                }
                const Vector<Optional<size_t>> matched = MatchInOrder(own.size(), held.size(), isExact);
                for (size_t x = 0; x < own.size(); ++x) {
                    twins.candidates[own[x]] = matched[x] ? Optional<size_t>(held[*matched[x]]) : Optional<size_t>();
                    twins.isExact[own[x]] = matched[x] && isExact[x * held.size() + *matched[x]];
                }
            }
            return twins;
        }

        /// The group of the identity of @p name, of the class @p type on @p node, when which of the file's components of it each live one is cannot be told: two or
        /// more of the pairs differ, or one does and one of the file's has no live one. None for a component held once on either side, whose pair is no choice
        static Optional<InstanceOverride::Guess> GuessOf(uint64_t node, StringView type, const ListItem& name, const Vector<ListItem>& live, const Vector<ListItem>& base, const ListPairs& pairs,
                                                         const Twins& twins) {
            const Vector<size_t> own = PlacesOfName(live, name);
            const Vector<size_t> held = PlacesOfName(base, name);
            if (own.size() < 2 && held.size() < 2) {
                return {};
            }
            const auto inexact = eastl::count_if(own.begin(), own.end(), [&](size_t i) { return pairs.partner[i] && !twins.isExact[i]; });
            const bool removed = eastl::any_of(held.begin(), held.end(), [&pairs](size_t j) { return !pairs.liveOf[j]; });
            if (inexact < 2 && (inexact == 0 || !removed)) {
                return {};
            }
            return InstanceOverride::Guess{EditKey::OfComponentRemoved(node, type, name.identity, 0), removed};
        }

        static void Mark(InstanceOverride& item, const Optional<InstanceOverride::Guess>& guess) {
            if (guess) {
                item._guessed.push_back(*guess);
            }
        }

        void Components(SceneNode& node, const SceneNode& prefab, const String& path) {
            const Vector<ListItem> live = ComponentItems(node, prefab);
            const Vector<ListItem> base = ComponentItems(prefab, node);
            const Twins twins = MatchTwins(node, prefab, live, base, path);
            const ListPairs pairs = PairItems(live, base, twins.candidates);
            for (size_t i = 0; i < live.size(); ++i) {
                IComponent& component = *node.GetComponents()[i];
                const bool several = CountOfKey(live, live[i].key) > 1 || CountOfKey(base, live[i].key) > 1;
                const bool refused = several && !component.AllowsSeveral();
                const String name = NameOf(component, several);
                const Site site{component, node.GetRuntimeId(), component.GetTypeMeta().typeName, OrdinalOfKey(live, i), path, name};
                const Optional<InstanceOverride::Guess> guess = component.AllowsSeveral() ? GuessOf(site.node, site.type, live[i], live, base, pairs, twins) : Optional<InstanceOverride::Guess>();
                if (!pairs.partner[i]) {
                    InstanceOverride item = ItemOf(InstanceOverrideKind::ComponentAdded, site);
                    Mark(item, guess);
                    item.label = Labelled(path, "{} added"_format(name));
                    if (refused) {
                        item.refusal = kSecondOfType;
                    }
                    _owner._items.push_back(eastl::move(item));
                    continue;
                }
                const size_t partner = *pairs.partner[i];
                const size_t start = _owner._items.size();
                if (!Component(site, *prefab.GetComponents()[partner])) {
                    // What its fields gave is part of the whole
                    _owner._items.resize(start);
                    InstanceOverride item = ItemOf(InstanceOverrideKind::WholeComponent, site);
                    item.label = Labelled(path, "{} as a whole"_format(name));
                    item._at = i;
                    item._prefabComponent = prefab.GetComponents()[partner].Get();
                    if (refused) {
                        item.refusal = kSecondOfType;
                    }
                    _owner._items.push_back(eastl::move(item));
                }
                for (size_t k = start; k < _owner._items.size(); ++k) {
                    NameInFile(_owner._items[k], prefab, partner);
                    Mark(_owner._items[k], guess);
                }
            }
            const size_t removals = _owner._items.size();
            Vector<bool> isTaken(live.size(), false);
            for (size_t j = 0; j < base.size(); ++j) {
                if (pairs.liveOf[j]) {
                    continue;
                }
                const IComponent& removed = *prefab.GetComponents()[j];
                InstanceOverride item;
                item.kind = InstanceOverrideKind::ComponentRemoved;
                item.node = node.GetRuntimeId();
                item.componentType = removed.GetTypeMeta().typeName;
                item.componentOrdinal = OrdinalOfKey(base, j);
                item.label = Labelled(path, "{} removed"_format(NameOf(removed, CountOfKey(live, base[j].key) > 1 || CountOfKey(base, base[j].key) > 1)));
                item._at = PlaceBack(pairs.liveOf, j, [&live](size_t at) { return live[at].at; });
                item._prefabComponent = &removed;
                NameInFile(item, prefab, j);
                if (item._identity) {
                    Mark(item, GuessOf(item.node, item.componentType, base[j], live, base, pairs, twins));
                    item._removalOrdinal =
                        static_cast<uint32_t>(eastl::count_if(_owner._items.begin() + static_cast<ptrdiff_t>(removals), _owner._items.end(),
                                                              [&item](const InstanceOverride& earlier) { return earlier.componentType == item.componentType && earlier._identity == item._identity; }));
                    for (size_t i = 0; i < live.size(); ++i) {
                        if (!pairs.partner[i] && !isTaken[i] && live[i].key == base[j].key && SeveralIdentityOf(*node.GetComponents()[i]) == *item._identity) {
                            item._movedTo = OrdinalOfKey(live, i);
                            isTaken[i] = true;
                            break;
                        }
                    }
                } else if (item.componentOrdinal > 0) {
                    item.refusal = kSecondOfType;
                } else if (CountOfKey(live, base[j].key) > 0) {
                    item.refusal = kComponentInTheWay;
                }
                _owner._items.push_back(eastl::move(item));
            }
        }

        /// False when the elements of the canvas cannot be told item by item; what was added to the list is then to be dropped
        bool Component(const Site& site, const IComponent& prefab) {
            const TypedRef live = TypedRef::Of(site.live);
            if (!live) {
                return true;
            }
            const TypedRef base = TypedRef::Of(prefab);
            UICanvasComponent* const canvas = site.live.Cast<UICanvasComponent>();
            for (const FieldRef& field : _owner._fields.Of(*live.type)) {
                if (!site.live.IsFieldSaved(field.field->name)) {
                    continue;
                }
                if (canvas != nullptr && ComponentEditState::IsTreeField(field)) {
                    Trail trail;
                    const auto& elements = static_cast<const UICanvasComponent&>(prefab)._elements;
                    if (!Elements(site, canvas->_elements, elements, base, kElementsField, trail)) {
                        return false;
                    }
                    continue;
                }
                if (Optional<String> prefabText = Differing(site, live, base, field, nullptr, nullptr)) {
                    InstanceOverride item = ItemOf(InstanceOverrideKind::ComponentField, site);
                    item.field = field.field;
                    item.prefab = eastl::move(*prefabText);
                    item.label = Labelled(site.path, "{}.{}"_format(site.name, field.field->name));
                    _owner._items.push_back(eastl::move(item));
                }
            }
            return true;
        }

        /// The saved text of @p field in the prefab, when the authored value of the live object is another one
        Optional<String> Differing(const Site& site, const TypedRef& live, const TypedRef& prefab, const FieldRef& field, const UIElement* element, const UIComponent* part) {
            String prefabText = SaveReflectedField(prefab, field);
            const String* const authored = _ledger.FindAuthoredText(site.live, element, part, *field.field);
            if ((authored != nullptr ? *authored : SaveReflectedField(live, field)) == prefabText) {
                return {};
            }
            return prefabText;
        }

        Vector<ListItem> ElementItems(const Site& site, const Vector<IntrusivePtr<UIElement>>& elements, bool authored) {
            Vector<ListItem> items;
            for (size_t i = 0; i < elements.size(); ++i) {
                if (const UIElement* const element = elements[i].Get()) {
                    items.push_back({authored ? _ledger.FindAuthoredName(site.live, *element) : element->name, element->GetTypeMeta().typeHash, i});
                }
            }
            return items;
        }

        /// The list @p listName of @p owner, a canvas or an element of the prefab, beside the live one; @p trail leads to the owner
        bool Elements(const Site& site, const Vector<IntrusivePtr<UIElement>>& elements, const Vector<IntrusivePtr<UIElement>>& prefab, const TypedRef& owner, StringView listName, Trail& trail) {
            const Vector<ListItem> live = ElementItems(site, elements, true);
            const Vector<ListItem> base = ElementItems(site, prefab, false);
            const ListPairs pairs = PairItems(live, base);
            if (pairs.reordered) {
                return false;
            }
            // Without names that tell them apart, only a list of the same items can be read item by item, and nothing in it may differ
            const bool named = AreToldApartByKey(live) && AreToldApartByKey(base);
            if (!named && (live.size() != base.size() || !eastl::all_of(pairs.partner.begin(), pairs.partner.end(), [](const Optional<size_t>& partner) { return partner.has_value(); }))) {
                return false;
            }
            const size_t start = _owner._items.size();
            for (size_t i = 0; i < live.size(); ++i) {
                trail.names.push_back(live[i].key);
                if (!pairs.partner[i]) {
                    InstanceOverride item = ItemOf(InstanceOverrideKind::ElementAdded, site);
                    item._indices = trail.indices;
                    item._at = live[i].at;
                    AddElementItem(eastl::move(item), site, trail, {}, " element added");
                } else {
                    trail.indices.push_back(static_cast<uint32_t>(live[i].at));
                    const bool read = Element(site, *elements[live[i].at], *prefab[base[*pairs.partner[i]].at], trail);
                    trail.indices.pop_back();
                    if (!read) {
                        trail.names.pop_back();
                        return false;
                    }
                }
                trail.names.pop_back();
            }
            for (size_t j = 0; j < base.size(); ++j) {
                if (pairs.liveOf[j]) {
                    continue;
                }
                InstanceOverride item = ItemOf(InstanceOverrideKind::ElementRemoved, site);
                item._indices = trail.indices;
                item._at = PlaceBack(pairs.liveOf, j, [&live](size_t at) { return live[at].at; });
                item._prefabOwner = owner;
                item._prefabAt = j;
                if (CountOfKey(live, base[j].key) > 0) {
                    item.refusal = kElementInTheWay;
                }
                trail.names.push_back(base[j].key);
                AddElementItem(eastl::move(item), site, trail, {}, " element removed");
                trail.names.pop_back();
            }
            return named || _owner._items.size() == start;
        }

        /// The fields, the UI components and the children of one element
        bool Element(const Site& site, UIElement& element, const UIElement& prefab, Trail& trail) {
            const TypedRef base = TypedRef::Of(prefab);
            ElementFields(site, TypedRef::Of(element), base, element, nullptr, trail);

            const Vector<ListItem> live = PartItems(element);
            const Vector<ListItem> parts = PartItems(prefab);
            const ListPairs pairs = PairItems(live, parts);
            const bool named = AreToldApartByKey(live) && AreToldApartByKey(parts);
            if (pairs.reordered ||
                (!named && (live.size() != parts.size() || !eastl::all_of(pairs.partner.begin(), pairs.partner.end(), [](const Optional<size_t>& partner) { return partner.has_value(); })))) {
                return false;
            }
            const size_t start = _owner._items.size();
            for (size_t i = 0; i < live.size(); ++i) {
                UIComponent& part = *element.components[live[i].at];
                const StringView type = part.GetTypeMeta().typeName;
                if (!pairs.partner[i]) {
                    InstanceOverride item = ItemOf(InstanceOverrideKind::PartAdded, site);
                    item._indices = trail.indices;
                    item._at = live[i].at;
                    AddElementItem(eastl::move(item), site, trail, type, " added");
                    continue;
                }
                ElementFields(site, TypedRef::Of(part), TypedRef::Of(*prefab.components[parts[*pairs.partner[i]].at]), element, &part, trail);
            }
            for (size_t j = 0; j < parts.size(); ++j) {
                if (pairs.liveOf[j]) {
                    continue;
                }
                InstanceOverride item = ItemOf(InstanceOverrideKind::PartRemoved, site);
                item._indices = trail.indices;
                item._at = PlaceBack(pairs.liveOf, j, [&live](size_t at) { return live[at].at; });
                item._prefabOwner = base;
                item._prefabAt = j;
                AddElementItem(eastl::move(item), site, trail, prefab.components[parts[j].at]->GetTypeMeta().typeName, " removed");
            }
            if (!named && _owner._items.size() != start) {
                return false;
            }
            return Elements(site, element.children, prefab.children, base, kChildrenElementName, trail);
        }

        void ElementFields(const Site& site, const TypedRef& live, const TypedRef& prefab, const UIElement& element, const UIComponent* part, const Trail& trail) {
            if (!live) {
                return;
            }
            const StringView type = part != nullptr ? part->GetTypeMeta().typeName : StringView{};
            for (const FieldRef& field : _owner._fields.Of(*live.type)) {
                if (part == nullptr && ComponentEditState::IsTreeField(field)) {
                    continue;
                }
                if (Optional<String> prefabText = Differing(site, live, prefab, field, &element, part)) {
                    InstanceOverride item = ItemOf(InstanceOverrideKind::ElementField, site);
                    item._indices = trail.indices;
                    item.field = field.field;
                    item.prefab = eastl::move(*prefabText);
                    AddElementItem(eastl::move(item), site, trail, type, ".{}"_format(field.field->name));
                }
            }
        }

        /// The items a paired child gave
        struct PairedChild {
            PoolString name;
            size_t start = 0;
            size_t end = 0;
        };

        void Children(SceneNode& node, const SceneNode& prefab, const String& path) {
            ChildPairing pairing(node, prefab);
            Vector<Optional<size_t>> liveOf(prefab.GetChildren().size());
            Vector<PairedChild> paired;
            const auto& children = node.GetChildren();
            for (size_t i = 0; i < children.size(); ++i) {
                SceneNode& child = *children[i];
                if (child.IsGenerated()) {
                    continue;
                }
                const String childPath = Below(path, child.GetName());
                if (const Optional<size_t> partner = pairing.Take(child)) {
                    liveOf[*partner] = i;
                    const size_t start = _owner._items.size();
                    Node(child, *prefab.GetChildren()[*partner], childPath);
                    paired.push_back({child.GetName(), start, _owner._items.size()});
                } else {
                    AddedChild(node, child, childPath);
                    Unpaired(child, childPath);
                }
            }
            const size_t removals = _owner._items.size();
            for (size_t j = 0; j < liveOf.size(); ++j) {
                if (liveOf[j]) {
                    continue;
                }
                const SceneNode& removed = *prefab.GetChildren()[j];
                InstanceOverride item;
                item.kind = InstanceOverrideKind::ChildRemoved;
                item.node = node.GetRuntimeId();
                item.name = removed.GetName();
                item.ordinal = static_cast<uint32_t>(eastl::count_if(prefab.GetChildren().begin(), prefab.GetChildren().begin() + static_cast<ptrdiff_t>(j),
                                                                     [&removed](const IntrusivePtr<SceneNode>& other) { return other->GetName() == removed.GetName(); }));
                item.label = "child {} removed"_format(Below(path, removed.GetName()));
                item._at = PlaceBack(liveOf, j, [](size_t at) { return at; });
                item._prefabNode = &removed;
                item._removalOrdinal = static_cast<uint32_t>(
                    eastl::count_if(_owner._items.begin() + static_cast<ptrdiff_t>(removals), _owner._items.end(), [&item](const InstanceOverride& earlier) { return earlier.name == item.name; }));
                if (CountAuthoredNamed(node, removed.GetName()) >= CountAuthoredNamed(prefab, removed.GetName())) {
                    item.refusal = kChildInTheWay;
                }
                _owner._items.push_back(eastl::move(item));
            }
            MarkGuessedChildren(node, prefab, paired, removals);
        }

        /// Children of one name pair by their order alone. Which of the file's each is cannot be told when two or more of the pairs differ, or one does and one
        /// of the file's has no live one: what they and the removed ones gave is marked. The removed ones are the items from @p removals on
        void MarkGuessedChildren(const SceneNode& node, const SceneNode& prefab, const Vector<PairedChild>& paired, size_t removals) {
            Vector<InstanceOverride>& items = _owner._items;
            for (size_t first = 0; first < paired.size(); ++first) {
                const PoolString name = paired[first].name;
                const auto isNamed = [name](const PairedChild& child) { return child.name == name; };
                if (eastl::any_of(paired.begin(), paired.begin() + static_cast<ptrdiff_t>(first), isNamed) || (CountAuthoredNamed(node, name) < 2 && CountAuthoredNamed(prefab, name) < 2)) {
                    continue;
                }
                const auto inexact = eastl::count_if(paired.begin(), paired.end(), [&isNamed](const PairedChild& child) { return isNamed(child) && child.start != child.end; });
                const bool removed = eastl::any_of(items.begin() + static_cast<ptrdiff_t>(removals), items.end(), [name](const InstanceOverride& item) { return item.name == name; });
                if (inexact < 2 && (inexact == 0 || !removed)) {
                    continue;
                }
                const InstanceOverride::Guess guess{EditKey::OfChildRemoved(node.GetRuntimeId(), name), removed};
                for (const PairedChild& child : paired) {
                    for (size_t k = child.start; isNamed(child) && k < child.end; ++k) {
                        items[k]._guessed.push_back(guess);
                    }
                }
                for (size_t k = removals; k < items.size(); ++k) {
                    if (items[k].name == name) {
                        items[k]._guessed.push_back(guess);
                    }
                }
            }
        }

        InstanceOverrides& _owner;
        DrawWriteLedger& _ledger;
    };

    InstanceOverrides::InstanceOverrides(NodeFileImages& images) : _images(images), _nodeFields(&IsNodeTreeField) {}

    InstanceOverrides::~InstanceOverrides() = default;

    void InstanceOverrides::FollowImages() {
        if (_imagesVersion != _images.GetVersion()) {
            _prefabs.clear();
            _signature.reset();
            _imagesVersion = _images.GetVersion();
        }
    }

    const SceneNode* InstanceOverrides::Prefab(PoolString ref) {
        if (const auto found = _prefabs.find(ref); found != _prefabs.end()) {
            return found->second.Get();
        }
        pugi::xml_document bare;
        bare.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(ref.CStr());
        const auto loader = [this](StringView asked, pugi::xml_document& out, String& error) { return _images.Load(asked, out, error); };
        pugi::xml_document expanded;
        String error;
        NestedNodeFindings nested;
        IntrusivePtr<SceneNode> prefab;
        // Against a prefab cut by a limit, what stands below the cut reads as added, and a revert removes it
        if (ExpandNodeReference(bare.document_element(), loader, true, expanded, error, nullptr, &nested) && !nested.cutByLimit) {
            prefab = DeserializeNode(expanded.document_element(), ref.ToStringView());
        } else {
            LOG_WARNING("The overrides of the instances of '{}' cannot be told: {}", ref.CStr(), error.empty() && !nested.errors.empty() ? nested.errors.front() : error);
        }
        // A file read for the first time becomes an image, which changes none that a prefab was made of
        _imagesVersion = _images.GetVersion();
        return _prefabs.emplace(ref, eastl::move(prefab)).first->second.Get();
    }

    InstanceOverrides::Place InstanceOverrides::PlaceOfBase(SceneNode& node) {
        const SceneNode* const prefab = Prefab(node.GetSourceRef());
        return {prefab != nullptr ? InstancePlaceKind::Paired : InstancePlaceKind::Unreadable, &node, prefab};
    }

    InstanceOverrides::Place InstanceOverrides::Locate(SceneNode& node) {
        SceneNode* const parent = node.GetParent();
        if (parent == nullptr) {
            return {};
        }
        if (node.IsGenerated()) {
            return {InstancePlaceKind::Generated};
        }
        const Place above = Locate(*parent);
        switch (above.kind) {
            case InstancePlaceKind::Generated:
            case InstancePlaceKind::Unreadable:
                return above;
            case InstancePlaceKind::Paired: {
                ChildPairing pairing(*parent, *above.prefab);
                for (const IntrusivePtr<SceneNode>& child : parent->GetChildren()) {
                    if (child->IsGenerated()) {
                        continue;
                    }
                    const Optional<size_t> partner = pairing.Take(*child);
                    if (child.Get() != &node) {
                        continue;
                    }
                    if (partner) {
                        return {InstancePlaceKind::Paired, above.base, above.prefab->GetChildren()[*partner].Get()};
                    }
                    break;
                }
                return node.GetSourceRef().Empty() ? Place{InstancePlaceKind::Added, above.base} : PlaceOfBase(node);
            }
            case InstancePlaceKind::Added:
            case InstancePlaceKind::BelowAdded:
                return node.GetSourceRef().Empty() ? Place{InstancePlaceKind::BelowAdded, above.base} : PlaceOfBase(node);
            case InstancePlaceKind::Outside:
                break;
        }
        return node.GetSourceRef().Empty() ? Place{} : PlaceOfBase(node);
    }

    SceneNode* InstanceOverrides::FindBase(SceneNode& node) {
        FollowImages();
        return Locate(node).base;
    }

    InstancePlaceKind InstanceOverrides::PlaceOf(SceneNode& node) {
        FollowImages();
        return Locate(node).kind;
    }

    void InstanceOverrides::SignTree(SceneNode& node, HashSerializer& hash) {
        hash.WriteAttribute("node", node.GetRuntimeId());
        hash.WriteAttribute("type", node.GetTypeMeta().typeHash);
        hash.WriteAttribute("source", node.GetSourceRef());
        if (const TypedRef object = TypedRef::Of(node)) {
            for (const FieldRef& field : _nodeFields.Of(*object.type)) {
                hash.WriteAttribute("field", HashReflectedField(object, field));
            }
        }
        hash.WriteAttribute("drawn", CoreManager::GetDrawWriteLedger().HashApplying(node));
        for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
            hash.WriteAttribute("component", component->GetTypeMeta().typeHash);
            if (const TypedRef object = TypedRef::Of(*component)) {
                for (const FieldRef& field : _fields.Of(*object.type)) {
                    if (component->IsFieldSaved(field.field->name)) {
                        hash.WriteAttribute("field", HashReflectedField(object, field));
                    }
                }
            }
        }
        for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
            if (!child->IsGenerated()) {
                SignTree(*child, hash);
            }
        }
        hash.WriteAttribute("end", node.GetRuntimeId());
    }

    uint64_t InstanceOverrides::Sign(SceneNode& node, const Place& place) {
        HashSerializer hash;
        hash.WriteAttribute("place", static_cast<uint8_t>(place.kind));
        hash.WriteAttribute("base", place.base->GetRuntimeId());
        hash.WriteAttribute("prefab", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(place.prefab)));
        SignTree(node, hash);
        return hash.Hash();
    }

    Span<const InstanceOverride> InstanceOverrides::Of(SceneNode& node) {
        FollowImages();
        const Place place = Locate(node);
        if (place.kind != InstancePlaceKind::Paired && place.kind != InstancePlaceKind::Added && place.kind != InstancePlaceKind::BelowAdded) {
            _items.clear();
            _signature.reset();
            return {};
        }
        const uint64_t signature = Sign(node, place);
        if (_signature != signature) {
            _items.clear();
            Comparison comparison(*this);
            if (place.kind == InstancePlaceKind::Paired) {
                comparison.Node(node, *place.prefab, {});
            } else {
                if (place.kind == InstancePlaceKind::Added) {
                    comparison.AddedChild(*node.GetParent(), node, {});
                }
                comparison.Unpaired(node, {});
            }
            _signature = signature;
            ++_listVersion;
        }
        return {_items.data(), _items.size()};
    }

}  // namespace BECore
