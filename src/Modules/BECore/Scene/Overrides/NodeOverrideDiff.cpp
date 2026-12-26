#include "NodeOverrideDiff.h"

#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/Overrides/NodeOverridePatch.h>
#include <BECore/Scene/Overrides/NodeOverridePath.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>

namespace BECore {

    namespace {

        // The fields of a node that a diff of node trees changes item by item, never whole
        constexpr Array<StringView, 2> kNodeListFields{kComponentsElementName, kChildrenElementName};

        // The attributes that can tell the items of a list apart, the preferred one first
        constexpr Array<StringView, 1> kComponentKeys{kComponentTypeAttribute};
        constexpr Array<StringView, 1> kMapKeys{"key"};
        constexpr Array<StringView, 3> kListKeys{kOverrideKeyAttribute, "id", "key"};

        /// What a key cannot hold: it could not be told from the rest of a selector
        constexpr StringView kNoKeyCharacters = "[]=";

        /// What the value of a selector that names its attribute cannot hold
        constexpr StringView kNoValueCharacters = "[]";

        /// The element that alone holds the field @p name of @p fields, empty when it has no such field; nullopt when the field is
        /// an attribute or several elements, which no path step names
        Optional<pugi::xml_node> SoleFieldElement(pugi::xml_node fields, const char* name) {
            const pugi::xml_node first = fields.child(name);
            if (fields.attribute(name) || first.next_sibling(name)) {
                return std::nullopt;
            }
            return first;
        }

        /// The three elements that alone hold one field; nullopt when one of them cannot
        Optional<NodeOverrideTrees> SoleFieldElements(const NodeOverrideTrees& trees, const char* name) {
            const Optional<pugi::xml_node> base = SoleFieldElement(trees.base, name);
            const Optional<pugi::xml_node> live = SoleFieldElement(trees.live, name);
            const Optional<pugi::xml_node> target = SoleFieldElement(trees.target, name);
            if (!base || !live || !target) {
                return std::nullopt;
            }
            return NodeOverrideTrees{*base, *live, *target};
        }

        /// The items of a list element and where each key stands among them
        struct KeyedItems {
            Vector<pugi::xml_node> items;
            Vector<StringView> keys;
            HashMap<StringView, size_t> places;
        };

        /// The items of @p list with the value of @p attribute of each, whether or not those tell them apart; `places` is left empty
        KeyedItems ListItems(pugi::xml_node list, StringView attribute) {
            KeyedItems listed;
            for (pugi::xml_node item = list.first_child(); item; item = item.next_sibling()) {
                if (item.type() == pugi::node_element) {
                    listed.items.push_back(item);
                    listed.keys.push_back(item.attribute(attribute.data()).value());
                }
            }
            return listed;
        }

        /// The items of @p list told apart by @p attribute; nullopt when one lacks it, shares it or has a value no selector can hold
        Optional<KeyedItems> KeyItems(pugi::xml_node list, StringView attribute) {
            KeyedItems keyed = ListItems(list, attribute);
            for (size_t i = 0; i < keyed.keys.size(); ++i) {
                const StringView key = keyed.keys[i];
                if (key.empty() || key.find_first_of(kNoKeyCharacters) != StringView::npos || !keyed.places.emplace(key, i).second) {
                    return std::nullopt;
                }
            }
            return keyed;
        }

        bool HoldsEveryKey(const KeyedItems& list, const KeyedItems& of) {
            return eastl::all_of(of.keys.begin(), of.keys.end(), [&](StringView key) { return list.places.find(key) != list.places.end(); });
        }

        /// The three lists of one field under the key they all can be told apart by
        struct KeyedLists {
            StringView attribute;
            KeyedItems base;
            KeyedItems live;
            KeyedItems target;
        };

        Optional<KeyedLists> KeyLists(const NodeOverrideTrees& lists, Span<const StringView> attributes) {
            for (const StringView attribute : attributes) {
                Optional<KeyedItems> base = KeyItems(lists.base, attribute);
                Optional<KeyedItems> live = base ? KeyItems(lists.live, attribute) : std::nullopt;
                Optional<KeyedItems> target = live ? KeyItems(lists.target, attribute) : std::nullopt;
                if (target) {
                    return KeyedLists{attribute, eastl::move(*base), eastl::move(*live), eastl::move(*target)};
                }
            }
            return std::nullopt;
        }

        bool HoldsComponents(pugi::xml_node list) {
            return !list.child(kComponentElementName.data()).empty();
        }

        Span<const StringView> KeyCandidates(const ValueAccess& list, const NodeOverrideTrees& lists) {
            if (list.shape == ValueShape::Map) {
                return kMapKeys;
            }
            if (HoldsComponents(lists.base) || HoldsComponents(lists.live)) {
                return kComponentKeys;
            }
            return kListKeys;
        }

        /// How the live items of a list stand to those of the base
        struct ItemPairs {
            Vector<Optional<size_t>> keptFrom;  // per live item: the base item it still is
            Vector<bool> baseKept;
        };

        /// nullopt when no patch can say the change: the kept items changed their order, or the file holds the key of a new item
        Optional<ItemPairs> PairItems(const KeyedLists& lists, Span<const StringView> identity = kValueItemIdentity) {
            ItemPairs pairs{Vector<Optional<size_t>>(lists.live.items.size()), Vector<bool>(lists.base.items.size(), false)};
            size_t next = 0;
            for (size_t i = 0; i < lists.live.items.size(); ++i) {
                const StringView key = lists.live.keys[i];
                const auto was = lists.base.places.find(key);
                if (was == lists.base.places.end()) {
                    // An element the file holds and its load drops (a disabled one) would take the new item's place
                    if (lists.target.places.find(key) != lists.target.places.end()) {
                        return std::nullopt;
                    }
                    continue;
                }
                if (!SameItemIdentity(lists.base.items[was->second], lists.live.items[i], identity)) {
                    continue;
                }
                if (was->second < next) {
                    return std::nullopt;
                }
                next = was->second + 1;
                pairs.keptFrom[i] = was->second;
                pairs.baseKept[was->second] = true;
            }
            return pairs;
        }

        size_t CountKey(const KeyedItems& list, StringView key, size_t end) {
            return static_cast<size_t>(eastl::count(list.keys.begin(), list.keys.begin() + end, key));
        }

        /// The text of every item of @p list with the key @p key, in order
        String TextOfKey(const KeyedItems& list, StringView key) {
            String text;
            for (size_t i = 0; i < list.items.size(); ++i) {
                if (list.keys[i] == key) {
                    text += XmlFieldDiff::CompactText(list.items[i]);
                }
            }
            return text;
        }

        /// The index of the item number @p ordinal (from 0) with the key @p key
        Optional<size_t> NthOfKey(const KeyedItems& list, StringView key, size_t ordinal) {
            for (size_t i = 0; i < list.keys.size(); ++i) {
                if (list.keys[i] == key && ordinal-- == 0) {
                    return i;
                }
            }
            return std::nullopt;
        }

        /// What a path names each item of a list by; nullopt for one that no path names alone
        using ItemSelectors = Vector<Optional<NodeOverrideSelector>>;

        ItemSelectors SelectorsByKey(const KeyedItems& list, StringView attribute) {
            ItemSelectors selectors;
            selectors.reserve(list.keys.size());
            for (const StringView key : list.keys) {
                selectors.push_back(NodeOverrideSelector{attribute, key});
            }
            return selectors;
        }

        StringView IdentityOf(pugi::xml_node component) {
            return component.attribute(kSeveralIdentityAttribute.data()).value();
        }

        /// The components of one side of a diff, keyed by type, and the other side: what says whether a type is held several times
        struct ComponentSide {
            const KeyedItems& own;
            const KeyedItems& other;

            /// Only a type that allows several is ever held more than once
            bool IsSeveral(StringView type) const {
                return CountKey(own, type, own.keys.size()) > 1 || CountKey(other, type, other.keys.size()) > 1;
            }

            /// The places of the items that stand for one another with item @p at of @p list: of its type and, when that is held several times, of its identity
            Vector<size_t> Group(const KeyedItems& list, size_t at) const {
                const StringView type = list.keys[at];
                const bool several = IsSeveral(type);
                Vector<size_t> places;
                for (size_t i = 0; i < own.items.size(); ++i) {
                    if (own.keys[i] == type && (!several || IdentityOf(own.items[i]) == IdentityOf(list.items[at]))) {
                        places.push_back(i);
                    }
                }
                return places;
            }

            /// Item @p at by its type, or by its identity when its type is held several times; nullopt when no path reaches it alone
            Optional<NodeOverrideSelector> Selector(size_t at) const {
                if (!IsSeveral(own.keys[at])) {
                    return NodeOverrideSelector{kComponentTypeAttribute, own.keys[at]};
                }
                const StringView identity = IdentityOf(own.items[at]);
                const auto holds = [identity](pugi::xml_node item) { return IdentityOf(item) == identity; };
                if (identity.empty() || identity.find_first_of(kNoValueCharacters) != StringView::npos || eastl::count_if(own.items.begin(), own.items.end(), holds) != 1) {
                    return std::nullopt;
                }
                return NodeOverrideSelector{kSeveralIdentityAttribute, identity};
            }
        };

        String TextOf(const KeyedItems& list, Span<const size_t> places) {
            String text;
            for (const size_t place : places) {
                text += XmlFieldDiff::CompactText(list.items[place]);
            }
            return text;
        }

        /// How the components of a node stand to those of the file, and what a path names each one by
        struct ComponentPairs {
            ItemPairs items;
            ItemSelectors base;
            ItemSelectors live;
        };

        std::unexpected<String> Unnamed(StringView type) {
            return std::unexpected(Format("no path names the component '{}': its '{}' is empty or another component holds the same", type, kSeveralIdentityAttribute));
        }

        /**
         * @brief The components of a node, paired by type, those of a type held several times by their identity too
         *
         * Components of one identity are told apart by nothing a path can say, so they have to be as they were. Refused as well: kept
         * ones in another order, and one that is removed, changed or added and that no path names alone.
         */
        std::expected<ComponentPairs, String> PairComponents(const KeyedItems& base, const KeyedItems& live) {
            const ComponentSide was{base, live};
            const ComponentSide is{live, base};
            for (const ComponentSide* side : {&was, &is}) {
                for (size_t i = 0; i < side->own.items.size(); ++i) {
                    const Vector<size_t> ofBase = was.Group(side->own, i);
                    const Vector<size_t> ofLive = is.Group(side->own, i);
                    if ((ofBase.size() > 1 || ofLive.size() > 1) && TextOf(base, ofBase) != TextOf(live, ofLive)) {
                        return std::unexpected(Format("it holds the component '{}' more than once with one '{}' and they differ from the node file", side->own.keys[i], kSeveralIdentityAttribute));
                    }
                }
            }

            ComponentPairs pairs{{Vector<Optional<size_t>>(live.items.size()), Vector<bool>(base.items.size(), false)}, {}, {}};
            for (size_t i = 0; i < base.items.size(); ++i) {
                pairs.base.push_back(was.Selector(i));
            }
            size_t next = 0;
            for (size_t i = 0; i < live.items.size(); ++i) {
                pairs.live.push_back(is.Selector(i));
                const Vector<size_t> ofBase = was.Group(live, i);
                const Vector<size_t> ofLive = is.Group(live, i);
                const size_t ordinal = static_cast<size_t>(eastl::find(ofLive.begin(), ofLive.end(), i) - ofLive.begin());
                if (ordinal >= ofBase.size()) {
                    if (!pairs.live[i]) {
                        return Unnamed(live.keys[i]);
                    }
                    continue;
                }
                const size_t from = ofBase[ordinal];
                if (from < next) {
                    return std::unexpected(String("its components changed their order"));
                }
                next = from + 1;
                pairs.items.keptFrom[i] = from;
                pairs.items.baseKept[from] = true;
                if (!pairs.live[i] && XmlFieldDiff::CompactText(base.items[from]) != XmlFieldDiff::CompactText(live.items[i])) {
                    return Unnamed(live.keys[i]);
                }
            }
            for (size_t i = 0; i < base.items.size(); ++i) {
                if (!pairs.items.baseKept[i] && !pairs.base[i]) {
                    return Unnamed(base.keys[i]);
                }
            }
            return pairs;
        }

        /// The list @p name of a node in the three documents a diff compares
        NodeOverrideTrees ListsOf(const NodeOverrideNodes& node, StringView name) {
            return {node.base.child(name.data()), node.live.child(name.data()), FindOnlyChildElement(node.target, name)};
        }

        const TypeInfo* NodeType(pugi::xml_node node) {
            const pugi::xml_attribute type = node.attribute(kNodeTypeAttribute.data());
            return TypeRegistry::GetInstance().Find(type ? StringView{type.value()} : SceneNode::GetStaticTypeName());
        }

        /// The class of the object @p element holds for a pointer of @p access: the one it names, else the declared one
        const TypeInfo* PointeeType(const ValueAccess& access, pugi::xml_node element) {
            const TypeRegistry& registry = TypeRegistry::GetInstance();
            if (const pugi::xml_attribute type = element.attribute(kComponentTypeAttribute.data())) {
                return registry.Find(StringView{type.value()});
            }
            return access.objectMeta ? registry.Find(access.objectMeta().typeHash) : nullptr;
        }

        /// The class of the object that @p element, an item of a list or a map, holds; null when it holds none that is registered
        const TypeInfo* ItemType(const ValueAccess& list, pugi::xml_node element) {
            if (!list.item) {
                return nullptr;
            }
            if (list.item->shape == ValueShape::Pointer) {
                return PointeeType(*list.item, element);
            }
            return list.item->shape == ValueShape::Object ? TypeRegistry::GetInstance().Find(list.item->objectMeta().typeHash) : nullptr;
        }

        const ValueAccess* FindFieldAccess(const TypeInfo& type, StringView name) {
            for (const FieldRef& field : TypeRegistry::GetInstance().AllFields(type)) {
                if (field.field->name == name) {
                    return field.field->access;
                }
            }
            return nullptr;
        }

        class Differ {
        public:
            Differ(NodeOverrideDepth depth, pugi::xml_node out) : _depth(depth), _out(out) {}

            /// The fields of the object at the current path but those of @p skipped
            std::expected<void, String> DiffObject(const NodeOverrideTrees& trees, const TypeInfo* type, Span<const StringView> skipped = {}) {
                pugi::xml_node set;  // where the whole fields of this object go, made for the first one
                for (const String& name : XmlFieldDiff::FieldNames(trees.live, trees.base)) {
                    const XmlFieldDiff::Field live = XmlFieldDiff::ReadField(trees.live, name.c_str());
                    if (eastl::find(skipped.begin(), skipped.end(), StringView{name.c_str(), name.size()}) != skipped.end() || live == XmlFieldDiff::ReadField(trees.base, name.c_str())) {
                        continue;
                    }
                    if (_depth == NodeOverrideDepth::Deep && type) {
                        const std::expected<bool, String> walked = Walk(trees, *type, name.c_str());
                        if (!walked) {
                            return std::unexpected(walked.error());
                        }
                        if (*walked) {
                            continue;
                        }
                    }
                    if (live.hasAttribute && live.hasElements) {
                        return std::unexpected(Format("field '{}' is written as an attribute and as an element", name));
                    }
                    if (!set) {
                        set = FieldDestination();
                    }
                    WriteWholeField(trees.live, name.c_str(), live, set);
                }
                return {};
            }

            /**
             * @brief The components of the node at the current path: patches that remove and add them, and the changes of the ones that stay
             *
             * Those of the node of the reference itself are `<component type="..">` overrides, those of a child are patches under its path.
             */
            std::expected<void, String> DiffComponents(const NodeOverrideNodes& node) {
                const NodeOverrideTrees lists = ListsOf(node, kComponentsElementName);
                if (XmlFieldDiff::CompactText(lists.base) == XmlFieldDiff::CompactText(lists.live)) {
                    return {};
                }
                const KeyedItems base = ListItems(lists.base, kComponentTypeAttribute);
                const KeyedItems live = ListItems(lists.live, kComponentTypeAttribute);
                const std::expected<ComponentPairs, String> paired = PairComponents(base, live);
                if (!paired) {
                    return std::unexpected(paired.error());
                }

                const ItemPairs& pairs = paired->items;
                const char* field = kComponentsElementName.data();
                AppendRemovedItems(paired->base, pairs, field);
                for (size_t i = 0; i < live.items.size(); ++i) {
                    const Optional<size_t> was = pairs.keptFrom[i];
                    if (!was || XmlFieldDiff::CompactText(base.items[*was]) == XmlFieldDiff::CompactText(live.items[i])) {
                        continue;
                    }
                    const StringView type = live.keys[i];
                    const NodeOverrideSelector& selector = *paired->live[i];
                    const NodeOverrideTrees item{base.items[*was], live.items[i], FindSelectedElement(lists.target, selector)};
                    const TypeInfo* info = TypeRegistry::GetInstance().Find(type);
                    std::expected<void, String> diffed;
                    // A `<component type>` override means the first of its type, so one of several is patched by its identity
                    if (_path.empty() && selector.attribute == kComponentTypeAttribute) {
                        diffed = AppendComponentOverride(item, info, type);
                    } else {
                        PushItem(field, selector);
                        diffed = DiffObject(item, info);
                        _path.pop_back();
                    }
                    if (!diffed) {
                        return std::unexpected(Format("component '{}': {}", type, diffed.error()));
                    }
                }
                const Vector<pugi::xml_node> added = ListItems(node.added.child(field), kComponentTypeAttribute).items;
                if (!AppendAddedItems(paired->live, pairs, field, [&added](size_t item, pugi::xml_node patch) { patch.append_copy(added[item]); })) {
                    return std::unexpected(String("no path names the component that a new one stands next to"));
                }
                return {};
            }

            /// The child nodes of the node at the current path, told apart by name: removed, changed (to any depth) and added ones
            std::expected<void, String> DiffChildren(const NodeOverrideNodes& node, NewNodeWriterRef writeNew) {
                const NodeOverrideTrees lists = ListsOf(node, kChildrenElementName);
                if (XmlFieldDiff::CompactText(lists.base) == XmlFieldDiff::CompactText(lists.live)) {
                    return {};
                }
                constexpr Array<StringView, 1> kChildKeys{kOverrideKeyAttribute};
                const Optional<KeyedLists> keyed = KeyLists(lists, kChildKeys);
                if (!keyed || !HoldsEveryKey(keyed->target, keyed->base)) {
                    return std::unexpected(String("its child nodes differ from the node file and their names do not tell them apart"));
                }
                Optional<ItemPairs> pairs = PairItems(*keyed, kSourcedNodeIdentity);
                if (!pairs) {
                    return std::unexpected(String("its child nodes changed their order"));
                }

                const char* field = kChildrenElementName.data();
                const Vector<pugi::xml_node> added = ListItems(node.added.child(field), kOverrideKeyAttribute).items;
                AppendRemovedItems(SelectorsByKey(keyed->base, kOverrideKeyAttribute), *pairs, field);
                for (size_t i = 0; i < keyed->live.items.size(); ++i) {
                    const Optional<size_t> was = pairs->keptFrom[i];
                    if (!was || XmlFieldDiff::CompactText(keyed->base.items[*was]) == XmlFieldDiff::CompactText(keyed->live.items[i])) {
                        continue;
                    }
                    const StringView key = keyed->live.keys[i];
                    const NodeOverrideNodes child{keyed->base.items[*was], keyed->live.items[i], added[i], keyed->target.items[keyed->target.places.find(key)->second]};
                    const pugi::xml_node last = _patches.last_child();
                    PushItem(field, {kOverrideKeyAttribute, key});
                    const std::expected<void, String> diffed = DiffNode(child, writeNew);
                    if (!diffed) {
                        if (!keyed->live.items[i].attribute(kNodeSourceAttribute.data())) {
                            _path.pop_back();
                            return std::unexpected(Format("child node '{}': {}", key, diffed.error()));
                        }
                        // No patch says what became of this instance, and the one around it need not be given up: it is removed and added as it lives
                        while (_patches.last_child() != last) {
                            _patches.remove_child(_patches.last_child());
                        }
                        AppendPatch(kPatchRemoveElementName);
                        pairs->keptFrom[i] = std::nullopt;
                    }
                    _path.pop_back();
                }
                // Every name is a selector, so every place can be said
                [[maybe_unused]] const bool placed =
                    AppendAddedItems(SelectorsByKey(keyed->live, kOverrideKeyAttribute), *pairs, field, [&added, writeNew](size_t item, pugi::xml_node patch) { writeNew(added[item], patch); });
                ASSERT(placed);
                return {};
            }

            void AppendPatches() {
                for (pugi::xml_node patch = _patches.first_child(); patch; patch = patch.next_sibling()) {
                    _out.append_copy(patch);
                }
            }

        private:
            /// Everything of a child node at the current path
            std::expected<void, String> DiffNode(const NodeOverrideNodes& node, NewNodeWriterRef writeNew) {
                if (const auto own = DiffObject({node.base, node.live, node.target}, NodeType(node.live), kNodeListFields); !own) {
                    return std::unexpected(own.error());
                }
                if (const auto components = DiffComponents(node); !components) {
                    return std::unexpected(components.error());
                }
                return DiffChildren(node, writeNew);
            }

            /// Appends the `<component type="..">` override of a component of the node of the reference, whose paths start at the component
            std::expected<void, String> AppendComponentOverride(const NodeOverrideTrees& component, const TypeInfo* info, StringView type) {
                pugi::xml_document holder;
                pugi::xml_node overrideEl = holder.append_child(kComponentElementName.data());
                if (const auto diffed = AppendNodeOverrideDiff(component, info, _depth, overrideEl); !diffed) {
                    return std::unexpected(diffed.error());
                }
                if (!overrideEl.first_attribute() && !overrideEl.first_child()) {
                    return {};
                }
                overrideEl.prepend_attribute(kComponentTypeAttribute.data()).set_value(type.data(), type.size());
                pugi::xml_node list = _out.child(kComponentsElementName.data());
                if (!list) {
                    list = _out.append_child(kComponentsElementName.data());
                }
                list.append_copy(overrideEl);
                return {};
            }

            /// A `patch-remove` per item of the file that the live list does not keep; each of those has its selector
            void AppendRemovedItems(const ItemSelectors& base, const ItemPairs& pairs, const char* name) {
                for (size_t i = 0; i < base.size(); ++i) {
                    if (!pairs.baseKept[i]) {
                        PushItem(name, *base[i]);
                        AppendPatch(kPatchRemoveElementName);
                        _path.pop_back();
                    }
                }
            }

            /// The element that takes the fields written whole at the current path
            pugi::xml_node FieldDestination() {
                return _path.empty() ? _out : AppendPatch(kPatchSetElementName);
            }

            pugi::xml_node AppendPatch(StringView name) {
                pugi::xml_node patch = _patches.append_child(name.data());
                patch.append_attribute(kPatchPathAttribute.data()).set_value(WriteNodeOverridePath(_path).c_str());
                return patch;
            }

            static void WriteWholeField(pugi::xml_node live, const char* name, const XmlFieldDiff::Field& field, pugi::xml_node out) {
                if (field.hasAttribute) {
                    out.append_attribute(name).set_value(field.attribute.c_str());
                } else if (field.hasElements) {
                    for (pugi::xml_node child = live.child(name); child; child = child.next_sibling(name)) {
                        out.append_copy(child);
                    }
                } else {
                    // The base has it and the live object does not write it (an emptied list): an empty element stands for that
                    out.append_child(name);
                }
            }

            /// Writes the differences inside the field @p name as patches; false when it has to be written whole
            std::expected<bool, String> Walk(const NodeOverrideTrees& trees, const TypeInfo& type, const char* name) {
                const ValueAccess* access = FindFieldAccess(type, name);
                const Optional<NodeOverrideTrees> field = access ? SoleFieldElements(trees, name) : std::nullopt;
                // A list the file does not hold can still be filled; anything else needs its element on all three sides
                if (!field || !field->live) {
                    return false;
                }
                switch (access->shape) {
                    case ValueShape::Sequence:
                    case ValueShape::Map:
                        return DiffList(*field, *access, name);
                    case ValueShape::Object:
                        return DiffMember(*field, TypeRegistry::GetInstance().Find(access->objectMeta().typeHash), name);
                    case ValueShape::Pointer:
                        if (!SameItemIdentity(field->base, field->live, kValueItemIdentity)) {
                            return false;
                        }
                        return DiffMember(*field, PointeeType(*access, field->live), name);
                    default:
                        return false;
                }
            }

            std::expected<bool, String> DiffMember(const NodeOverrideTrees& member, const TypeInfo* type, const char* name) {
                if (!type || !member.base || !member.target) {
                    return false;
                }
                _path.push_back(NodeOverrideStep{.field = name});
                const std::expected<void, String> diffed = DiffObject(member, type);
                _path.pop_back();
                if (!diffed) {
                    return std::unexpected(diffed.error());
                }
                return true;
            }

            std::expected<bool, String> DiffList(const NodeOverrideTrees& list, const ValueAccess& access, const char* name) {
                const Optional<KeyedLists> keyed = KeyLists(list, KeyCandidates(access, list));
                if (!keyed) {
                    return false;
                }
                if (!HoldsEveryKey(keyed->target, keyed->base)) {
                    return false;
                }
                const Optional<ItemPairs> pairs = PairItems(*keyed);
                if (!pairs) {
                    return false;
                }

                AppendRemovedItems(SelectorsByKey(keyed->base, keyed->attribute), *pairs, name);
                for (size_t i = 0; i < keyed->live.items.size(); ++i) {
                    const Optional<size_t> was = pairs->keptFrom[i];
                    if (!was || XmlFieldDiff::CompactText(keyed->base.items[*was]) == XmlFieldDiff::CompactText(keyed->live.items[i])) {
                        continue;
                    }
                    const StringView key = keyed->live.keys[i];
                    const NodeOverrideTrees item{keyed->base.items[*was], keyed->live.items[i], keyed->target.items[keyed->target.places.find(key)->second]};
                    PushItem(name, {keyed->attribute, key});
                    const std::expected<void, String> diffed = DiffObject(item, ItemType(access, item.live));
                    _path.pop_back();
                    if (!diffed) {
                        return std::unexpected(diffed.error());
                    }
                }
                [[maybe_unused]] const bool placed =
                    AppendAddedItems(SelectorsByKey(keyed->live, keyed->attribute), *pairs, name, [&keyed](size_t item, pugi::xml_node patch) { patch.append_copy(keyed->live.items[item]); });
                ASSERT(placed);
                return true;
            }

            /// A `patch-add` per new item, in the order of the live list: one that a kept item follows is placed, the others go to the end.
            /// @p writeItem puts into the patch the element the live item of the given place is written as. False when no selector says where one of them goes
            bool AppendAddedItems(const ItemSelectors& live, const ItemPairs& pairs, const char* name, FunctionRef<void(size_t, pugi::xml_node)> writeItem) {
                const size_t count = live.size();
                for (size_t i = 0; i < count; ++i) {
                    if (pairs.keptFrom[i]) {
                        continue;
                    }
                    size_t kept = i + 1;
                    while (kept < count && !pairs.keptFrom[kept]) {
                        ++kept;
                    }
                    PushItem(name, *live[i]);
                    pugi::xml_node patch = AppendPatch(kPatchAddElementName);
                    _path.pop_back();
                    if (kept < count) {
                        // The item before it is there when this patch applies; the first one has none, and only a kept one follows it for sure
                        const bool after = i > 0 && live[i - 1];
                        const Optional<NodeOverrideSelector>& place = after ? live[i - 1] : live[kept];
                        if (!place) {
                            return false;
                        }
                        String anchor;
                        AppendNodeOverrideSelector(anchor, *place);
                        patch.append_attribute((after ? kPatchAfterAttribute : kPatchBeforeAttribute).data()).set_value(anchor.c_str());
                    }
                    writeItem(i, patch);
                }
                return true;
            }

            void PushItem(const char* field, const NodeOverrideSelector& selector) {
                _path.push_back(NodeOverrideStep{.field = field, .selector = selector});
            }

            NodeOverrideDepth _depth;
            pugi::xml_node _out;
            pugi::xml_document _patches;
            NodeOverridePath _path;  // views into the documents of the diff and the names of the fields being walked
        };

    }  // namespace

    std::expected<void, String> AppendNodeOverrideDiff(const NodeOverrideTrees& trees, const TypeInfo* type, NodeOverrideDepth depth, pugi::xml_node out) {
        Differ differ(depth, out);
        const std::expected<void, String> diffed = differ.DiffObject(trees, type);
        if (diffed) {
            differ.AppendPatches();
        }
        return diffed;
    }

    std::expected<void, String> AppendNodeTreeDiff(const NodeOverrideNodes& node, NodeOverrideDepth depth, NewNodeWriterRef writeNew, pugi::xml_node reference) {
        Differ differ(depth, reference);
        std::expected<void, String> diffed = differ.DiffComponents(node);
        if (diffed) {
            diffed = differ.DiffChildren(node, writeNew);
        }
        if (diffed) {
            differ.AppendPatches();
        }
        return diffed;
    }

}  // namespace BECore
