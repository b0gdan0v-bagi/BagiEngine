#include "NodeOverrideDiff.h"

#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/Overrides/NodeOverridePatch.h>
#include <BECore/Scene/Overrides/NodeOverridePath.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>

namespace BECore {

    namespace {

        constexpr const char* kTypeAttribute = "type";

        // The attributes of a list item that say what the rest of it is read into: items that differ in one are not the same item
        constexpr Array<const char*, 2> kItemTypeAttributes{kTypeAttribute, "index"};
        constexpr Array<const char*, 2> kNodeTypeAttributes{kTypeAttribute, kNodeSourceAttribute.data()};

        // The fields of a node that a diff of node trees changes item by item, never whole
        constexpr Array<StringView, 2> kNodeListFields{kComponentsElementName, kChildrenElementName};

        // The attributes that can tell the items of a list apart, the preferred one first
        constexpr Array<StringView, 1> kComponentKeys{kComponentTypeAttribute};
        constexpr Array<StringView, 1> kMapKeys{"key"};
        constexpr Array<StringView, 3> kListKeys{kOverrideKeyAttribute, "id", "key"};

        /// What a key cannot hold: it could not be told from the rest of a selector
        constexpr StringView kNoKeyCharacters = "[]=";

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

        bool SameItemType(pugi::xml_node left, pugi::xml_node right, Span<const char* const> attributes = kItemTypeAttributes) {
            return eastl::all_of(attributes.begin(), attributes.end(), [&](const char* attribute) { return StringView{left.attribute(attribute).value()} == right.attribute(attribute).value(); });
        }

        /// How the live items of a list stand to those of the base
        struct ItemPairs {
            Vector<Optional<size_t>> keptFrom;  // per live item: the base item it still is
            Vector<bool> baseKept;
        };

        /// nullopt when no patch can say the change: the kept items changed their order, or the file holds the key of a new item
        Optional<ItemPairs> PairItems(const KeyedLists& lists, Span<const char* const> typeAttributes = kItemTypeAttributes) {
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
                if (!SameItemType(lists.base.items[was->second], lists.live.items[i], typeAttributes)) {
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

        /// The components of a node, paired by type. A selector reaches only the first of a type, so those a node holds more than once have to be as they were
        std::expected<ItemPairs, String> PairComponents(const KeyedItems& base, const KeyedItems& live) {
            for (const KeyedItems* side : {&base, &live}) {
                for (const StringView type : side->keys) {
                    const bool repeated = CountKey(base, type, base.keys.size()) > 1 || CountKey(live, type, live.keys.size()) > 1;
                    if (repeated && TextOfKey(base, type) != TextOfKey(live, type)) {
                        return std::unexpected(Format("it holds the component '{}' more than once and they differ from the node file", type));
                    }
                }
            }
            ItemPairs pairs{Vector<Optional<size_t>>(live.items.size()), Vector<bool>(base.items.size(), false)};
            size_t next = 0;
            for (size_t i = 0; i < live.items.size(); ++i) {
                const Optional<size_t> was = NthOfKey(base, live.keys[i], CountKey(live, live.keys[i], i));
                if (!was) {
                    continue;
                }
                if (*was < next) {
                    return std::unexpected(String("its components changed their order"));
                }
                next = *was + 1;
                pairs.keptFrom[i] = was;
                pairs.baseKept[*was] = true;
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
            if (const pugi::xml_attribute type = element.attribute(kTypeAttribute)) {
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
                const std::expected<ItemPairs, String> pairs = PairComponents(base, live);
                if (!pairs) {
                    return std::unexpected(pairs.error());
                }

                const char* field = kComponentsElementName.data();
                AppendRemovedItems(base, kComponentTypeAttribute, *pairs, field);
                for (size_t i = 0; i < live.items.size(); ++i) {
                    const Optional<size_t> was = pairs->keptFrom[i];
                    if (!was || XmlFieldDiff::CompactText(base.items[*was]) == XmlFieldDiff::CompactText(live.items[i])) {
                        continue;
                    }
                    const StringView type = live.keys[i];
                    const NodeOverrideTrees item{base.items[*was], live.items[i], FindSelectedElement(lists.target, {kComponentTypeAttribute, type})};
                    const TypeInfo* info = TypeRegistry::GetInstance().Find(type);
                    std::expected<void, String> diffed;
                    if (_path.empty()) {
                        diffed = AppendComponentOverride(item, info, type);
                    } else {
                        PushItem(field, kComponentTypeAttribute, type);
                        diffed = DiffObject(item, info);
                        _path.pop_back();
                    }
                    if (!diffed) {
                        return std::unexpected(Format("component '{}': {}", type, diffed.error()));
                    }
                }
                const Vector<pugi::xml_node> added = ListItems(node.added.child(field), kComponentTypeAttribute).items;
                AppendAddedItems(live, kComponentTypeAttribute, *pairs, field, [&added](size_t item, pugi::xml_node patch) { patch.append_copy(added[item]); });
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
                Optional<ItemPairs> pairs = PairItems(*keyed, kNodeTypeAttributes);
                if (!pairs) {
                    return std::unexpected(String("its child nodes changed their order"));
                }

                const char* field = kChildrenElementName.data();
                const Vector<pugi::xml_node> added = ListItems(node.added.child(field), kOverrideKeyAttribute).items;
                AppendRemovedItems(keyed->base, kOverrideKeyAttribute, *pairs, field);
                for (size_t i = 0; i < keyed->live.items.size(); ++i) {
                    const Optional<size_t> was = pairs->keptFrom[i];
                    if (!was || XmlFieldDiff::CompactText(keyed->base.items[*was]) == XmlFieldDiff::CompactText(keyed->live.items[i])) {
                        continue;
                    }
                    const StringView key = keyed->live.keys[i];
                    const NodeOverrideNodes child{keyed->base.items[*was], keyed->live.items[i], added[i], keyed->target.items[keyed->target.places.find(key)->second]};
                    const pugi::xml_node last = _patches.last_child();
                    PushItem(field, kOverrideKeyAttribute, key);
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
                AppendAddedItems(keyed->live, kOverrideKeyAttribute, *pairs, field, [&added, writeNew](size_t item, pugi::xml_node patch) { writeNew(added[item], patch); });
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

            /// A `patch-remove` per item of the file that the live list does not keep
            void AppendRemovedItems(const KeyedItems& base, StringView attribute, const ItemPairs& pairs, const char* name) {
                for (size_t i = 0; i < base.items.size(); ++i) {
                    if (!pairs.baseKept[i]) {
                        PushItem(name, attribute, base.keys[i]);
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
                        if (!SameItemType(field->base, field->live)) {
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

                AppendRemovedItems(keyed->base, keyed->attribute, *pairs, name);
                for (size_t i = 0; i < keyed->live.items.size(); ++i) {
                    const Optional<size_t> was = pairs->keptFrom[i];
                    if (!was || XmlFieldDiff::CompactText(keyed->base.items[*was]) == XmlFieldDiff::CompactText(keyed->live.items[i])) {
                        continue;
                    }
                    const StringView key = keyed->live.keys[i];
                    const NodeOverrideTrees item{keyed->base.items[*was], keyed->live.items[i], keyed->target.items[keyed->target.places.find(key)->second]};
                    PushItem(name, keyed->attribute, key);
                    const std::expected<void, String> diffed = DiffObject(item, ItemType(access, item.live));
                    _path.pop_back();
                    if (!diffed) {
                        return std::unexpected(diffed.error());
                    }
                }
                AppendAddedItems(keyed->live, keyed->attribute, *pairs, name, [&keyed](size_t item, pugi::xml_node patch) { patch.append_copy(keyed->live.items[item]); });
                return true;
            }

            /// A `patch-add` per new item, in the order of the live list: one that a kept item follows is placed, the others go to the end.
            /// @p writeItem puts into the patch the element the live item of the given place is written as
            void AppendAddedItems(const KeyedItems& live, StringView attribute, const ItemPairs& pairs, const char* name, FunctionRef<void(size_t, pugi::xml_node)> writeItem) {
                const size_t count = live.items.size();
                for (size_t i = 0; i < count; ++i) {
                    if (pairs.keptFrom[i]) {
                        continue;
                    }
                    size_t kept = i + 1;
                    while (kept < count && !pairs.keptFrom[kept]) {
                        ++kept;
                    }
                    PushItem(name, attribute, live.keys[i]);
                    pugi::xml_node patch = AppendPatch(kPatchAddElementName);
                    _path.pop_back();
                    if (kept < count) {
                        // The item before it is there when this patch applies; the first one has none, and only a kept one follows it for sure
                        const StringView anchorKey = live.keys[i > 0 ? i - 1 : kept];
                        String anchor;
                        AppendNodeOverrideSelector(anchor, {attribute, anchorKey});
                        patch.append_attribute((i > 0 ? kPatchAfterAttribute : kPatchBeforeAttribute).data()).set_value(anchor.c_str());
                    }
                    writeItem(i, patch);
                }
            }

            void PushItem(const char* field, StringView attribute, StringView key) {
                _path.push_back(NodeOverrideStep{.field = field, .selector = NodeOverrideSelector{attribute, key}});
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
