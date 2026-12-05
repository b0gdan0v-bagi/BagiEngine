#include "NodeOverrideDiff.h"

#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/Overrides/NodeOverridePatch.h>
#include <BECore/Scene/Overrides/NodeOverridePath.h>
#include <BECore/Scene/SceneNodeFiles.h>

namespace BECore {

    namespace {

        constexpr const char* kTypeAttribute = "type";

        // The attributes of a list item that say what the rest of it is read into: items that differ in one are not the same item
        constexpr Array<const char*, 2> kItemTypeAttributes{kTypeAttribute, "index"};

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

        /// The items of @p list told apart by @p attribute; nullopt when one lacks it, shares it or has a value no selector can hold
        Optional<KeyedItems> KeyItems(pugi::xml_node list, StringView attribute) {
            KeyedItems keyed;
            for (pugi::xml_node item = list.first_child(); item; item = item.next_sibling()) {
                if (item.type() != pugi::node_element) {
                    continue;
                }
                const StringView key = item.attribute(attribute.data()).value();
                if (key.empty() || key.find_first_of(kNoKeyCharacters) != StringView::npos || !keyed.places.emplace(key, keyed.items.size()).second) {
                    return std::nullopt;
                }
                keyed.items.push_back(item);
                keyed.keys.push_back(key);
            }
            return keyed;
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

        bool SameItemType(pugi::xml_node left, pugi::xml_node right) {
            return eastl::all_of(kItemTypeAttributes.begin(), kItemTypeAttributes.end(),
                                 [&](const char* attribute) { return StringView{left.attribute(attribute).value()} == right.attribute(attribute).value(); });
        }

        /// How the live items of a list stand to those of the base
        struct ItemPairs {
            Vector<Optional<size_t>> keptFrom;  // per live item: the base item it still is
            Vector<bool> baseKept;
        };

        /// nullopt when no patch can say the change: the kept items changed their order, or the file holds the key of a new item
        Optional<ItemPairs> PairItems(const KeyedLists& lists) {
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
                if (!SameItemType(lists.base.items[was->second], lists.live.items[i])) {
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

            /// The fields of the object at the current path
            std::expected<void, String> DiffObject(const NodeOverrideTrees& trees, const TypeInfo* type) {
                pugi::xml_node set;  // where the whole fields of this object go, made for the first one
                for (const String& name : XmlFieldDiff::FieldNames(trees.live, trees.base)) {
                    const XmlFieldDiff::Field live = XmlFieldDiff::ReadField(trees.live, name.c_str());
                    if (live == XmlFieldDiff::ReadField(trees.base, name.c_str())) {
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

            void AppendPatches() {
                for (pugi::xml_node patch = _patches.first_child(); patch; patch = patch.next_sibling()) {
                    _out.append_copy(patch);
                }
            }

        private:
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
                // A patch needs its target in the file, which has to hold every item that its load gives
                for (const StringView key : keyed->base.keys) {
                    if (keyed->target.places.find(key) == keyed->target.places.end()) {
                        return false;
                    }
                }
                const Optional<ItemPairs> pairs = PairItems(*keyed);
                if (!pairs) {
                    return false;
                }

                for (size_t i = 0; i < keyed->base.items.size(); ++i) {
                    if (!pairs->baseKept[i]) {
                        PushItem(name, keyed->attribute, keyed->base.keys[i]);
                        AppendPatch(kPatchRemoveElementName);
                        _path.pop_back();
                    }
                }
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
                AppendAddedItems(*keyed, *pairs, name);
                return true;
            }

            /// A `patch-add` per new item, in the order of the live list: one that a kept item follows is placed, the others go to the end
            void AppendAddedItems(const KeyedLists& lists, const ItemPairs& pairs, const char* name) {
                const size_t count = lists.live.items.size();
                for (size_t i = 0; i < count; ++i) {
                    if (pairs.keptFrom[i]) {
                        continue;
                    }
                    size_t kept = i + 1;
                    while (kept < count && !pairs.keptFrom[kept]) {
                        ++kept;
                    }
                    PushItem(name, lists.attribute, lists.live.keys[i]);
                    pugi::xml_node patch = AppendPatch(kPatchAddElementName);
                    _path.pop_back();
                    if (kept < count) {
                        // The item before it is there when this patch applies; the first one has none, and only a kept one follows it for sure
                        const StringView anchorKey = lists.live.keys[i > 0 ? i - 1 : kept];
                        String anchor;
                        AppendNodeOverrideSelector(anchor, {lists.attribute, anchorKey});
                        patch.append_attribute((i > 0 ? kPatchAfterAttribute : kPatchBeforeAttribute).data()).set_value(anchor.c_str());
                    }
                    patch.append_copy(lists.live.items[i]);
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

}  // namespace BECore
