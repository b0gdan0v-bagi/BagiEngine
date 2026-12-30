#include "SceneElementPatch.h"

#include <BECore/Config/XmlElements.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Overrides/NodeOverridePatch.h>
#include <BECore/Scene/Overrides/NodeOverridePath.h>
#include <BECore/Scene/SceneNodeFiles.h>

namespace BECore {

    namespace {

        constexpr const char* kNameAttribute = "name";

        // The child elements that are not fields: each is a list with rules of its own
        constexpr Array<StringView, 1> kSceneLists{kNodesElementName};
        constexpr Array<StringView, 2> kNodeLists{kComponentsElementName, kChildrenElementName};

        constexpr size_t kUnpaired = static_cast<size_t>(-1);

        // What patch elements stand in
        CORE_ENUM(PatchPlace, uint8_t, Node, Component)

        /// An element of a list of the file with what goes where it goes: the siblings from `first` to `element`
        struct Block {
            pugi::xml_node first;
            pugi::xml_node element;
        };

        /// One place of a list as it is to be: the element of the file that stays there, else the element that is copied in
        struct Slot {
            pugi::xml_node kept;
            pugi::xml_node added;
        };

        Vector<pugi::xml_node> ElementsNamed(pugi::xml_node list, StringView name) {
            Vector<pugi::xml_node> elements;
            for (pugi::xml_node child = list.child(name.data()); child; child = child.next_sibling(name.data())) {
                elements.push_back(child);
            }
            return elements;
        }

        bool SameText(pugi::xml_node left, pugi::xml_node right) {
            return XmlFieldDiff::CompactText(left) == XmlFieldDiff::CompactText(right);
        }

        Vector<pugi::xml_node> PatchElements(pugi::xml_node holder) {
            Vector<pugi::xml_node> patches;
            for (pugi::xml_node child = holder.first_child(); child; child = child.next_sibling()) {
                if (IsNodePatchElement(child)) {
                    patches.push_back(child);
                }
            }
            return patches;
        }

        /// @p element without its patch elements, copied into @p holder
        pugi::xml_node FieldsOf(pugi::xml_node element, pugi::xml_document& holder) {
            pugi::xml_node fields = holder.append_copy(element);
            for (const pugi::xml_node patch : PatchElements(fields)) {
                fields.remove_child(patch);
            }
            return fields;
        }

        void PatchFieldsBesides(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, Span<const StringView> lists) {
            pugi::xml_document currentCopy;
            pugi::xml_document baseCopy;
            pugi::xml_node currentFields = FieldsOf(current, currentCopy);
            pugi::xml_node baseFields = FieldsOf(base, baseCopy);
            for (const StringView list : lists) {
                while (currentFields.remove_child(list.data())) {
                }
                while (baseFields.remove_child(list.data())) {
                }
            }
            XmlFieldDiff::PatchChangedFields(currentFields, baseFields, target);
        }

        Block WithCommentsAbove(pugi::xml_node element) {
            pugi::xml_node first = element;
            while (first.previous_sibling().type() == pugi::node_comment) {
                first = first.previous_sibling();
            }
            return {first, element};
        }

        void RemoveBlock(pugi::xml_node list, const Block& block) {
            for (pugi::xml_node node = block.first; node != block.element;) {
                const pugi::xml_node next = node.next_sibling();
                list.remove_child(node);
                node = next;
            }
            list.remove_child(block.element);
        }

        void MoveBlockBefore(pugi::xml_node list, const Block& block, pugi::xml_node place) {
            for (pugi::xml_node node = block.first; node != block.element;) {
                const pugi::xml_node next = node.next_sibling();
                list.insert_move_before(node, place);
                node = next;
            }
            list.insert_move_before(block.element, place);
        }

        /**
         * @brief Gives @p list the order of @p slots, moving as little as possible; what no slot and no block names stays where it is
         *
         * @param waiting The blocks that the slots keep, in the order they stand in
         */
        void ArrangeList(pugi::xml_node list, Vector<Block> waiting, Span<const Slot> slots) {
            pugi::xml_node placed;  // the element of the last slot
            for (const Slot& slot : slots) {
                if (slot.kept) {
                    const auto found = eastl::find_if(waiting.begin(), waiting.end(), [&](const Block& block) { return block.element == slot.kept; });
                    if (found != waiting.begin()) {
                        MoveBlockBefore(list, *found, waiting.front().first);
                    }
                    placed = slot.kept;
                    waiting.erase(found);
                } else if (!waiting.empty()) {
                    placed = list.insert_copy_before(slot.added, waiting.front().first);
                } else if (placed) {
                    placed = list.insert_copy_after(slot.added, placed);
                } else {
                    placed = list.append_copy(slot.added);
                }
            }
        }

        bool IsReference(pugi::xml_node node) {
            return !node.attribute(kNodeRefAttribute.data()).empty();
        }

        bool SameIdentity(pugi::xml_node current, pugi::xml_node file) {
            return SameItemIdentity(current, file, kFileNodeIdentity) && SameAttribute(current, file, kNameAttribute);
        }

        /// True when @p current may be @p file under another name: a reference of the same file, or an inline node of the same type and component types
        bool SameShape(pugi::xml_node current, pugi::xml_node file) {
            if (!SameItemIdentity(current, file, kFileNodeIdentity)) {
                return false;
            }
            if (IsReference(current)) {
                return true;
            }
            const Vector<pugi::xml_node> ours = ElementsNamed(current.child(kComponentsElementName.data()), kComponentElementName);
            const Vector<pugi::xml_node> theirs = ElementsNamed(file.child(kComponentsElementName.data()), kComponentElementName);
            return ours.size() == theirs.size() &&
                   eastl::equal(ours.begin(), ours.end(), theirs.begin(), [](pugi::xml_node left, pugi::xml_node right) { return SameAttribute(left, right, kComponentTypeAttribute.data()); });
        }

        bool SameName(pugi::xml_node current, pugi::xml_node file) {
            return !StringView{current.attribute(kNameAttribute).value()}.empty() && SameAttribute(current, file, kNameAttribute);
        }

        using NodeMatch = bool (*)(pugi::xml_node current, pugi::xml_node file);

        /// What makes two nodes of different texts one, the surest first: for the elements of a file and the nodes of a form
        constexpr Array<NodeMatch, 2> kElementMatches{&SameIdentity, &SameShape};
        /// For two forms of one list, where a node may be written under another `ref` or `type` (an instance written inline): its name
        /// tells it, ahead of the shape, which would take a sibling for it
        constexpr Array<NodeMatch, 3> kFormMatches{&SameIdentity, &SameName, &SameShape};

        /// The nodes of one list with the compact text of each: printed once, however many others it is compared with
        struct NodeList {
            Vector<pugi::xml_node> nodes;
            Vector<String> texts;
        };

        NodeList WithTexts(Vector<pugi::xml_node> nodes) {
            NodeList list{.nodes = eastl::move(nodes)};
            list.texts.reserve(list.nodes.size());
            for (const pugi::xml_node node : list.nodes) {
                list.texts.push_back(XmlFieldDiff::CompactText(node));
            }
            return list;
        }

        /// For each node of @p current the index in @p normals of the node of the file it stands for, kUnpaired for a new one: equal texts
        /// pair first, then by kElementMatches. An empty normal form pairs with nothing
        Vector<size_t> PairNodes(const NodeList& current, const NodeList& normals) {
            Vector<size_t> pairs(current.nodes.size(), kUnpaired);
            Vector<bool> taken(normals.nodes.size(), false);
            const auto pairWhere = [&](auto matches) {
                for (size_t i = 0; i < current.nodes.size(); ++i) {
                    for (size_t j = 0; pairs[i] == kUnpaired && j < normals.nodes.size(); ++j) {
                        if (!taken[j] && normals.nodes[j] && matches(i, j)) {
                            pairs[i] = j;
                            taken[j] = true;
                        }
                    }
                }
            };
            // The surest match first, over the whole list: a weaker one must not take a node that a later one matches better
            pairWhere([&](size_t i, size_t j) { return current.texts[i] == normals.texts[j]; });
            for (const NodeMatch matches : kElementMatches) {
                pairWhere([&](size_t i, size_t j) { return matches(current.nodes[i], normals.nodes[j]); });
            }
            return pairs;
        }

        /// The index in @p other of the element that stands where current[@p at] does among those that @p matches it, kUnpaired when there
        /// are not that many
        size_t SamePlaceIn(const NodeList& current, size_t at, const NodeList& other, NodeMatch matches) {
            size_t place = static_cast<size_t>(eastl::count_if(current.nodes.begin(), current.nodes.begin() + at, [&](pugi::xml_node earlier) { return matches(earlier, current.nodes[at]); }));
            for (size_t j = 0; j < other.nodes.size(); ++j) {
                if (other.nodes[j] && matches(current.nodes[at], other.nodes[j]) && place-- == 0) {
                    return j;
                }
            }
            return kUnpaired;
        }

        /// The indices of the nodes of @p list that @p matches @p node
        Vector<size_t> MatchingWith(pugi::xml_node node, const NodeList& list, NodeMatch matches) {
            Vector<size_t> indices;
            for (size_t i = 0; i < list.nodes.size(); ++i) {
                if (list.nodes[i] && matches(node, list.nodes[i])) {
                    indices.push_back(i);
                }
            }
            return indices;
        }

        /**
         * @brief The pairing of a merge, which prefers no pair to a doubtful one: a merge writes only the changed fields into what it pairs, so
         * a wrong pair writes them over data of another element
         *
         * Equal texts pair, first those at the same place among their namesakes (the elements that the first rule matches). Each later rule
         * then decides for a whole group, the elements it matches with each other, and pairs its unpaired ones all or none: all when both sides
         * have as many and they stand at the same places in the group, which reads as edits in place, unless one of them would take an element
         * of another shape while a free one of the group has its own. Else any of them may have been removed, added or moved, and one that
         * happens to have a free place is no surer than the rest. A group that cannot be paired is left out of the weaker rules, which would
         * only guess.
         */
        Vector<size_t> PairForMerge(const NodeList& current, const NodeList& other, Span<const NodeMatch> rules) {
            Vector<size_t> pairs(current.nodes.size(), kUnpaired);
            // Those of each side that a later step may still pair
            Vector<bool> pending(current.nodes.size(), true);
            Vector<bool> available(other.nodes.size(), true);
            const auto pairWith = [&](auto candidateFor) {
                for (size_t i = 0; i < current.nodes.size(); ++i) {
                    const size_t j = pending[i] ? candidateFor(i) : kUnpaired;
                    if (j != kUnpaired && available[j]) {
                        pairs[i] = j;
                        pending[i] = false;
                        available[j] = false;
                    }
                }
            };
            pairWith([&](size_t i) {
                const size_t j = SamePlaceIn(current, i, other, rules.front());
                return j != kUnpaired && current.texts[i] == other.texts[j] ? j : kUnpaired;
            });
            pairWith([&](size_t i) {
                for (size_t j = 0; j < other.nodes.size(); ++j) {
                    if (available[j] && current.texts[i] == other.texts[j]) {
                        return j;
                    }
                }
                return kUnpaired;
            });
            for (const NodeMatch matches : rules) {
                Vector<bool> decided(current.nodes.size(), false);
                for (size_t i = 0; i < current.nodes.size(); ++i) {
                    if (!pending[i] || decided[i]) {
                        continue;
                    }
                    // The paired ones are of the group too: they hold their places
                    const Vector<size_t> ours = MatchingWith(current.nodes[i], current, matches);
                    const Vector<size_t> theirs = MatchingWith(current.nodes[i], other, matches);
                    for (const size_t k : ours) {
                        decided[k] = true;
                    }
                    const auto unpaired = eastl::count_if(ours.begin(), ours.end(), [&](size_t k) { return pending[k]; });
                    const auto free = eastl::count_if(theirs.begin(), theirs.end(), [&](size_t j) { return available[j]; });
                    if (free == 0) {
                        continue;
                    }
                    bool inPlace = unpaired == free;
                    for (size_t place = 0; inPlace && place < ours.size(); ++place) {
                        inPlace = !pending[ours[place]] || (place < theirs.size() && available[theirs[place]]);
                    }
                    // A place says nothing when the shapes show that the elements swapped or shifted
                    for (size_t place = 0; inPlace && place < ours.size(); ++place) {
                        const size_t k = ours[place];
                        if (pending[k] && !SameShape(current.nodes[k], other.nodes[theirs[place]])) {
                            inPlace = eastl::none_of(theirs.begin(), theirs.end(), [&](size_t j) { return available[j] && SameShape(current.nodes[k], other.nodes[j]); });
                        }
                    }
                    for (size_t place = 0; place < ours.size(); ++place) {
                        const size_t k = ours[place];
                        if (pending[k] && inPlace) {
                            pairs[k] = theirs[place];
                        }
                        pending[k] = false;
                    }
                    for (const size_t j : theirs) {
                        available[j] = false;
                    }
                }
            }
            return pairs;
        }

        /// The normal form of each element of @p file, held by @p holder; an empty node for one that loads as nothing
        Vector<pugi::xml_node> NormalForms(Span<const pugi::xml_node> file, NodeNormalFormRef normalFormOf, pugi::xml_document& holder) {
            Vector<pugi::xml_node> normals(file.size());
            for (size_t i = 0; i < file.size(); ++i) {
                pugi::xml_node entry = holder.append_child(kNodeElementName.data());
                if (normalFormOf(file[i], entry)) {
                    normals[i] = entry.first_child();
                }
            }
            return normals;
        }

        void PatchNode(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, NodeNormalFormRef normalFormOf, bool keepUnloaded);

        /// Patches a `<nodes>` or `<children>` element; true when a node of it was removed. A node of the file that loads as nothing goes, or stays when @p keepUnloaded
        bool PatchNodeList(pugi::xml_node target, pugi::xml_node current, NodeNormalFormRef normalFormOf, bool keepUnloaded) {
            const Vector<pugi::xml_node> file = ElementsNamed(target, kNodeElementName);
            const NodeList wanted = WithTexts(ElementsNamed(current, kNodeElementName));

            pugi::xml_document normalForms;
            const NodeList normals = WithTexts(NormalForms(file, normalFormOf, normalForms));
            // Taken before the list changes
            Vector<Block> blocks(file.size());
            for (size_t i = 0; i < file.size(); ++i) {
                blocks[i] = WithCommentsAbove(file[i]);
            }

            const Vector<size_t> pairs = PairNodes(wanted, normals);
            Vector<bool> kept(file.size(), false);
            Vector<Slot> slots(wanted.nodes.size());
            for (size_t i = 0; i < wanted.nodes.size(); ++i) {
                if (pairs[i] == kUnpaired) {
                    slots[i].added = wanted.nodes[i];
                } else {
                    slots[i].kept = file[pairs[i]];
                    kept[pairs[i]] = true;
                }
            }

            bool removed = false;
            Vector<Block> waiting;
            for (size_t i = 0; i < file.size(); ++i) {
                if (kept[i]) {
                    waiting.push_back(blocks[i]);
                } else if (!(keepUnloaded && !normals.nodes[i])) {
                    RemoveBlock(target, blocks[i]);
                    removed = true;
                }
            }
            ArrangeList(target, eastl::move(waiting), slots);

            for (size_t i = 0; i < wanted.nodes.size(); ++i) {
                if (pairs[i] != kUnpaired && wanted.texts[i] != normals.texts[pairs[i]]) {
                    PatchNode(file[pairs[i]], wanted.nodes[i], normals.nodes[pairs[i]], normalFormOf, keepUnloaded);
                }
            }
            return removed;
        }

        StringView TypeOf(pugi::xml_node component) {
            return component.attribute(kComponentTypeAttribute.data()).value();
        }

        /// The `<component>` number @p index (from 0) of type @p type among @p components, empty when there are not that many
        pugi::xml_node NthOfType(Span<const pugi::xml_node> components, StringView type, size_t index) {
            for (const pugi::xml_node component : components) {
                if (TypeOf(component) == type && index-- == 0) {
                    return component;
                }
            }
            return {};
        }

        /// How many components of the type of components[@p index] stand before it
        size_t OrdinalOfType(Span<const pugi::xml_node> components, size_t index) {
            return static_cast<size_t>(eastl::count_if(components.begin(), components.begin() + index, [&](pugi::xml_node earlier) { return TypeOf(earlier) == TypeOf(components[index]); }));
        }

        size_t CountOfType(Span<const pugi::xml_node> components, StringView type) {
            return static_cast<size_t>(eastl::count_if(components.begin(), components.end(), [&](pugi::xml_node component) { return TypeOf(component) == type; }));
        }

        /// One type and, for a type that allows several, one identity: the others of both sides hold no such field
        bool SameComponentIdentity(pugi::xml_node left, pugi::xml_node right) {
            return TypeOf(left) == TypeOf(right) && SameAttribute(left, right, kSeveralIdentityAttribute.data());
        }

        bool SameType(pugi::xml_node left, pugi::xml_node right) {
            return TypeOf(left) == TypeOf(right);
        }

        /// For PairForMerge: between two forms a changed identity is told by the type; against the file only the identity says which of
        /// several it is
        constexpr Array<NodeMatch, 2> kFormComponentMatches{&SameComponentIdentity, &SameType};
        constexpr Array<NodeMatch, 1> kFileComponentMatches{&SameComponentIdentity};

        /**
         * @brief For each component of @p wanted the index in @p loaded of the one it was, kUnpaired for a new one
         *
         * Those of one identity pair in order. One left over pairs with one of its type: any when both sides hold at most one of it,
         * else one that stands between the places of its neighbours, so that a changed identity is a write of a field.
         */
        Vector<size_t> PairComponents(Span<const pugi::xml_node> wanted, Span<const pugi::xml_node> loaded) {
            Vector<size_t> pairs(wanted.size(), kUnpaired);
            Vector<bool> taken(loaded.size(), false);
            const auto take = [&](size_t i, size_t j) {
                pairs[i] = j;
                taken[j] = true;
            };
            for (size_t i = 0; i < wanted.size(); ++i) {
                for (size_t j = 0; pairs[i] == kUnpaired && j < loaded.size(); ++j) {
                    if (!taken[j] && SameComponentIdentity(wanted[i], loaded[j])) {
                        take(i, j);
                    }
                }
            }
            size_t from = 0;
            for (size_t i = 0; i < wanted.size(); ++i) {
                const StringView type = TypeOf(wanted[i]);
                const bool single = CountOfType(wanted, type) <= 1 && CountOfType(loaded, type) <= 1;
                size_t end = loaded.size();
                for (size_t later = i + 1; later < wanted.size(); ++later) {
                    end = pairs[later] != kUnpaired ? eastl::min(end, pairs[later]) : end;
                }
                for (size_t j = single ? 0 : from; pairs[i] == kUnpaired && j < (single ? loaded.size() : end); ++j) {
                    if (!taken[j] && TypeOf(loaded[j]) == type) {
                        take(i, j);
                    }
                }
                if (pairs[i] != kUnpaired) {
                    from = eastl::max(from, pairs[i] + 1);
                }
            }
            return pairs;
        }

        /// Patches the `<components>` of an inline node; true when a component was removed
        bool PatchComponentList(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base) {
            const Vector<pugi::xml_node> file = ElementsNamed(target, kComponentElementName);
            const Vector<pugi::xml_node> loaded = ElementsNamed(base, kComponentElementName);
            const Vector<pugi::xml_node> wanted = ElementsNamed(current, kComponentElementName);

            const Vector<size_t> pairs = PairComponents(wanted, loaded);
            Vector<Slot> slots(wanted.size());
            // A component of a type this build does not know loads as a plain one, which no element of the file has by type: it stands for the next such element
            size_t unloaded = 0;
            for (size_t i = 0; i < wanted.size(); ++i) {
                const pugi::xml_node was = pairs[i] == kUnpaired ? pugi::xml_node{} : loaded[pairs[i]];
                const pugi::xml_node element = was ? NthOfType(file, TypeOf(was), OrdinalOfType(loaded, pairs[i])) : pugi::xml_node{};
                if (element) {
                    XmlFieldDiff::PatchChangedFields(wanted[i], was, element);
                    slots[i].kept = element;
                    continue;
                }
                if (was && SameText(wanted[i], was)) {
                    for (; unloaded < file.size(); ++unloaded) {
                        if (!NthOfType(loaded, TypeOf(file[unloaded]), OrdinalOfType(file, unloaded))) {
                            slots[i].kept = file[unloaded++];
                            break;
                        }
                    }
                }
                if (!slots[i].kept) {
                    slots[i].added = wanted[i];
                }
            }

            bool removed = false;
            Vector<Block> waiting;
            for (size_t i = 0; i < file.size(); ++i) {
                if (eastl::any_of(slots.begin(), slots.end(), [&](const Slot& slot) { return slot.kept == file[i]; })) {
                    waiting.push_back(WithCommentsAbove(file[i]));
                    continue;
                }
                // One that does not load is not in the base: it is nothing the current scene could have removed
                if (NthOfType(loaded, TypeOf(file[i]), OrdinalOfType(file, i))) {
                    RemoveBlock(target, WithCommentsAbove(file[i]));
                    removed = true;
                }
            }
            ArrangeList(target, eastl::move(waiting), slots);
            return removed;
        }

        /// Runs @p patch on the list @p name of @p node when the list differs between the normal forms; makes the element when it is needed and drops it when it is emptied
        template <typename Patch>
        void PatchListOf(pugi::xml_node node, pugi::xml_node current, pugi::xml_node base, StringView name, Patch patch) {
            const pugi::xml_node currentList = current.child(name.data());
            const pugi::xml_node baseList = base.child(name.data());
            if (SameText(currentList, baseList)) {
                return;
            }
            pugi::xml_node list = node.child(name.data());
            if (!list) {
                if (!currentList.first_child()) {
                    return;
                }
                const auto follows = [](pugi::xml_node child) { return IsNodePatchElement(child) || StringView{child.name()} == kChildrenElementName; };
                const pugi::xml_node next = name == kComponentsElementName ? node.find_child(follows) : pugi::xml_node{};
                list = next ? node.insert_child_before(name.data(), WithCommentsAbove(next).first) : node.append_child(name.data());
            }
            if (patch(list, currentList, baseList) && !list.first_child()) {
                node.remove_child(list);
            }
        }

        /// The `<component type="@p type">` of @p list, empty when there is none
        pugi::xml_node FindOverride(pugi::xml_node list, const char* type) {
            return list.find_child_by_attribute(kComponentElementName.data(), kComponentTypeAttribute.data(), type);
        }

        bool OverridesNothing(pugi::xml_node component) {
            const pugi::xml_attribute first = component.first_attribute();
            return StringView{first.name()} == kComponentTypeAttribute && !first.next_attribute() && !component.first_child();
        }

        /// A patch element with what a save compares it by
        struct PatchEntry {
            pugi::xml_node element;
            String key;    // its name and path, however the path is spelled
            String path;   // the path alone
            String list;   // the list that the last step of the path names an item of
            String group;  // the patches of one group are replaced together when they cannot be edited one by one
        };

        PatchEntry ReadEntry(pugi::xml_node patch, PatchPlace place) {
            const StringView written = patch.attribute(kPatchPathAttribute.data()).value();
            PatchEntry entry{.element = patch, .path = String(written)};
            if (const auto steps = ParseNodeOverridePath(written)) {
                entry.path = WriteNodeOverridePath(*steps);
                entry.list = Format("{} {}", WriteNodeOverridePath(Span<const NodeOverrideStep>{steps->data(), steps->size() - 1}), steps->back().field);
                entry.group = place == PatchPlace::Component ? String(steps->front().field) : WriteNodeOverridePath(Span<const NodeOverrideStep>{steps->data(), 1});
            }
            entry.key = Format("{} {}", patch.name(), entry.path);
            return entry;
        }

        Vector<PatchEntry> PatchEntries(pugi::xml_node holder, PatchPlace place) {
            Vector<PatchEntry> entries;
            for (const pugi::xml_node patch : PatchElements(holder)) {
                entries.push_back(ReadEntry(patch, place));
            }
            return entries;
        }

        const PatchEntry* FindEntry(Span<const PatchEntry> entries, StringView key) {
            const auto found = eastl::find_if(entries.begin(), entries.end(), [&](const PatchEntry& entry) { return StringView{entry.key} == key; });
            return found != entries.end() ? &*found : nullptr;
        }

        /// The patch elements of @p holder with the key @p key, in document order
        Vector<pugi::xml_node> PatchesOfKey(pugi::xml_node holder, StringView key, PatchPlace place) {
            Vector<pugi::xml_node> patches;
            for (const PatchEntry& entry : PatchEntries(holder, place)) {
                if (StringView{entry.key} == key) {
                    patches.push_back(entry.element);
                }
            }
            return patches;
        }

        bool IsNamed(pugi::xml_node element, StringView name) {
            return StringView{element.name()} == name;
        }

        void RemoveWithComments(pugi::xml_node element) {
            RemoveBlock(element.parent(), WithCommentsAbove(element));
        }

        void RemoveWithComments(Span<const pugi::xml_node> elements) {
            for (const pugi::xml_node element : elements) {
                RemoveWithComments(element);
            }
        }

        bool Precedes(pugi::xml_node first, pugi::xml_node second) {
            for (pugi::xml_node node = first.next_sibling(); node; node = node.next_sibling()) {
                if (node == second) {
                    return true;
                }
            }
            return false;
        }

        /// The patch elements after @p add, a `patch-add` at @p path, that write into the item it brings
        Vector<pugi::xml_node> PatchesInto(pugi::xml_node add, StringView path, PatchPlace place) {
            Vector<pugi::xml_node> patches;
            for (const PatchEntry& entry : PatchEntries(add.parent(), place)) {
                const StringView written = entry.path;
                const bool item = written == path && IsNamed(entry.element, kPatchSetElementName);
                const bool below = written.size() > path.size() && written.starts_with(path) && written[path.size()] == kOverrideStepSeparator;
                if ((item || below) && Precedes(add, entry.element)) {
                    patches.push_back(entry.element);
                }
            }
            return patches;
        }

        void MoveWithCommentsBefore(pugi::xml_node element, pugi::xml_node place) {
            MoveBlockBefore(element.parent(), WithCommentsAbove(element), WithCommentsAbove(place).first);
        }

        bool Contains(Span<const String> names, StringView name) {
            return eastl::any_of(names.begin(), names.end(), [&](const String& known) { return StringView{known} == name; });
        }

        void AddOnce(Vector<String>& names, const String& name) {
            if (!Contains(names, name)) {
                names.push_back(name);
            }
        }

        bool HasField(pugi::xml_node fields, const char* name) {
            return XmlFieldDiff::ReadField(fields, name) != XmlFieldDiff::Field{};
        }

        /// Takes the field @p name out of @p fields, in both of its spellings
        void RemoveField(pugi::xml_node fields, const char* name) {
            fields.remove_attribute(name);
            while (fields.remove_child(name)) {
            }
        }

        bool SetsNothing(pugi::xml_node set) {
            for (pugi::xml_attribute attr = set.first_attribute(); attr; attr = attr.next_attribute()) {
                if (StringView{attr.name()} != kPatchPathAttribute) {
                    return false;
                }
            }
            return !FirstElementChild(set);
        }

        /// A `patch-set` at the path of @p like that sets nothing, made in @p holder
        pugi::xml_node EmptySet(pugi::xml_document& holder, pugi::xml_node like) {
            pugi::xml_node set = holder.append_child(kPatchSetElementName.data());
            set.append_attribute(kPatchPathAttribute.data()).set_value(like.attribute(kPatchPathAttribute.data()).value());
            return set;
        }

        /// Makes the `patch-set` elements of one path set what @p now sets where it differs from @p was: the last one, which wins, is edited
        /// and the earlier ones stop setting those fields
        void PatchSets(Span<const pugi::xml_node> sets, pugi::xml_node now, pugi::xml_node was) {
            for (size_t i = 0; i < sets.size(); ++i) {
                const pugi::xml_node set = sets[i];
                if (i + 1 == sets.size()) {
                    XmlFieldDiff::PatchChangedFields(now, was, set);
                } else {
                    for (const String& name : XmlFieldDiff::FieldNames(now, was)) {
                        if (XmlFieldDiff::ReadField(now, name.c_str()) != XmlFieldDiff::ReadField(was, name.c_str())) {
                            RemoveField(set, name.c_str());
                        }
                    }
                }
                if (SetsNothing(set)) {
                    RemoveWithComments(set);
                }
            }
        }

        /// True when the item that @p entry, a `patch-add` standing in @p place, brings is a node of the tree
        bool AddsNode(const PatchEntry& entry, PatchPlace place) {
            const auto steps = ParseNodeOverridePath(entry.path);
            return place == PatchPlace::Node && steps && eastl::all_of(steps->begin(), steps->end(), [](const NodeOverrideStep& step) { return step.field == kChildrenElementName; }) &&
                   IsNamed(FirstElementChild(entry.element), kNodeElementName);
        }

        /**
         * @brief Edits @p add, a `patch-add` of the file, from @p was to that of @p wanted
         *
         * @param was Empty when what the file loads as has no such patch
         * @param into The patches of the file that write into the item: when it changes, the item of @p wanted takes the place of it and of them
         */
        void PatchAdd(pugi::xml_node add, const PatchEntry& wanted, pugi::xml_node was, Span<const pugi::xml_node> into, PatchPlace place, NodeNormalFormRef normalFormOf) {
            const pugi::xml_node now = wanted.element;
            const char* after = kPatchAfterAttribute.data();
            const char* before = kPatchBeforeAttribute.data();
            if (!was || !SameAttribute(now, was, after) || !SameAttribute(now, was, before)) {
                for (const char* name : {after, before}) {
                    add.remove_attribute(name);
                    if (const pugi::xml_attribute anchor = now.attribute(name)) {
                        add.append_copy(anchor);
                    }
                }
            }

            const pugi::xml_node item = FirstElementChild(now);
            const pugi::xml_node oldItem = FirstElementChild(was);
            if (was && SameText(item, oldItem)) {
                return;
            }
            const pugi::xml_node fileItem = FirstElementChild(add);
            const bool isNode = AddsNode(wanted, place);
            const Span<const StringView> identity = isNode ? Span<const StringView>{kFileNodeIdentity} : Span<const StringView>{kValueItemIdentity};
            if (was && into.empty() && SameItemIdentity(item, oldItem, identity) && SameItemIdentity(item, fileItem, identity)) {
                if (isNode) {
                    PatchNode(fileItem, item, oldItem, normalFormOf, /*keepUnloaded=*/false);
                } else {
                    XmlFieldDiff::PatchChangedFields(item, oldItem, fileItem);
                }
                return;
            }
            add.insert_copy_before(item, fileItem);
            add.remove_child(fileItem);
            RemoveWithComments(into);
        }

        /// Takes out of @p target what @p old, a patch that the current form no longer has, does
        void DropPatch(pugi::xml_node target, const PatchEntry& old, PatchPlace place) {
            const Vector<pugi::xml_node> patches = PatchesOfKey(target, old.key, place);
            if (IsNamed(old.element, kPatchSetElementName)) {
                pugi::xml_document holder;
                PatchSets(patches, EmptySet(holder, old.element), old.element);
                return;
            }
            if (!patches.empty() && IsNamed(old.element, kPatchAddElementName)) {
                RemoveWithComments(PatchesInto(patches.front(), old.path, place));
            }
            RemoveWithComments(patches);
        }

        /// Makes the patches of @p target do what @p wanted does; @p was is the patch of its key in what the file loads as, empty when there is none
        void EditPatch(pugi::xml_node target, const PatchEntry& wanted, pugi::xml_node was, PatchPlace place, NodeNormalFormRef normalFormOf) {
            const Vector<pugi::xml_node> patches = PatchesOfKey(target, wanted.key, place);
            if (patches.empty()) {
                target.append_copy(wanted.element);
            } else if (IsNamed(wanted.element, kPatchSetElementName)) {
                pugi::xml_document holder;
                PatchSets(patches, wanted.element, was ? was : EmptySet(holder, wanted.element));
            } else if (IsNamed(wanted.element, kPatchAddElementName)) {
                // The first one adds the item; a later one of the key finds it there and is skipped
                PatchAdd(patches.front(), wanted, was, PatchesInto(patches.front(), wanted.path, place), place, normalFormOf);
            }
        }

        /// Moves the `patch-add` elements of @p target that a change from @p was to @p now leaves in another order than they have to apply in
        void OrderAdds(pugi::xml_node target, Span<const PatchEntry> now, Span<const PatchEntry> was, PatchPlace place) {
            /// The add of a list that applies after the one looked at
            struct Follower {
                StringView list;
                pugi::xml_node element;
                const PatchEntry* old = nullptr;
                bool changed = false;
            };
            Vector<Follower> followers;
            for (size_t i = now.size(); i-- > 0;) {
                if (!IsNamed(now[i].element, kPatchAddElementName)) {
                    continue;
                }
                const Vector<pugi::xml_node> patches = PatchesOfKey(target, now[i].key, place);
                if (patches.empty()) {
                    continue;
                }
                const PatchEntry* old = FindEntry(was, now[i].key);
                Follower add{now[i].list, patches.front(), old, !old || !SameText(old->element, now[i].element)};
                const auto next = eastl::find_if(followers.begin(), followers.end(), [&](const Follower& follower) { return follower.list == add.list; });
                if (next == followers.end()) {
                    followers.push_back(add);
                    continue;
                }
                // Two that did not change keep the order of the file, which its own anchors may rely on
                if ((add.changed || next->changed || add.old > next->old) && !Precedes(add.element, next->element)) {
                    MoveWithCommentsBefore(add.element, next->element);
                    add.changed = true;
                }
                *next = add;
            }
        }

        /// An item that is removed and added again under one key has to be removed first
        void OrderRemoves(pugi::xml_node target, Span<const PatchEntry> now, PatchPlace place) {
            for (const PatchEntry& entry : now) {
                if (!IsNamed(entry.element, kPatchAddElementName)) {
                    continue;
                }
                const Vector<pugi::xml_node> removes = PatchesOfKey(target, Format("{} {}", kPatchRemoveElementName, entry.path), place);
                const Vector<pugi::xml_node> adds = PatchesOfKey(target, entry.key, place);
                if (!removes.empty() && !adds.empty() && Precedes(adds.front(), removes.front())) {
                    MoveWithCommentsBefore(removes.front(), adds.front());
                }
            }
        }

        /**
         * @brief Edits the patch elements of @p target from those of the normal form @p base to those of @p current (PatchSceneElement)
         *
         * @param replaced The groups whose patches in the file go, those of @p current taking their place
         * @param normalFormOf The normal form of a node element of @p target, asked for those of nodes a patch adds
         */
        void PatchPatches(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, PatchPlace place, Vector<String> replaced, NodeNormalFormRef normalFormOf) {
            const Vector<PatchEntry> now = PatchEntries(current, place);
            const Vector<PatchEntry> was = PatchEntries(base, place);

            // A change of a patch that the file does not hold is one it spells another way
            for (const PatchEntry& old : was) {
                const PatchEntry* same = FindEntry(now, old.key);
                if (!(same && SameText(same->element, old.element)) && PatchesOfKey(target, old.key, place).empty()) {
                    AddOnce(replaced, old.group);
                }
            }
            for (const PatchEntry& entry : PatchEntries(target, place)) {
                if (Contains(replaced, entry.group)) {
                    RemoveWithComments(entry.element);
                }
            }

            for (const PatchEntry& old : was) {
                if (!Contains(replaced, old.group) && !FindEntry(now, old.key)) {
                    DropPatch(target, old, place);
                }
            }
            for (const PatchEntry& entry : now) {
                const PatchEntry* old = FindEntry(was, entry.key);
                if (Contains(replaced, entry.group)) {
                    target.append_copy(entry.element);
                } else if (!old || !SameText(old->element, entry.element)) {
                    EditPatch(target, entry, old ? old->element : pugi::xml_node{}, place, normalFormOf);
                }
            }
            OrderAdds(target, now, was, place);
            OrderRemoves(target, now, place);
        }

        /// True when the patches of @p left and of @p right into the field @p field are the same ones in the same order
        bool SamePatchesInto(pugi::xml_node left, pugi::xml_node right, StringView field) {
            const auto textOf = [&](pugi::xml_node component) {
                String text;
                for (const PatchEntry& entry : PatchEntries(component, PatchPlace::Component)) {
                    if (StringView{entry.group} == field) {
                        text += XmlFieldDiff::CompactText(entry.element);
                    }
                }
                return text;
            };
            return textOf(left) == textOf(right);
        }

        /// The normal forms of the nodes below a component, whose patches add none
        bool NoNodeNormalForm(pugi::xml_node /*fileNode*/, pugi::xml_node /*out*/) {
            return false;
        }

        /// Edits @p element, the override of a component in the file, from the normal form @p was to @p now
        void PatchComponentOverride(pugi::xml_node element, pugi::xml_node now, pugi::xml_node was) {
            pugi::xml_document nowCopy;
            pugi::xml_document wasCopy;
            const pugi::xml_node nowFields = FieldsOf(now, nowCopy);
            const pugi::xml_node wasFields = FieldsOf(was, wasCopy);
            const auto changesWhole = [&](const char* field) { return XmlFieldDiff::ReadField(nowFields, field) != XmlFieldDiff::ReadField(wasFields, field); };

            Vector<String> patched;  // the fields the normal forms patch
            for (const pugi::xml_node side : {now, was}) {
                for (const PatchEntry& entry : PatchEntries(side, PatchPlace::Component)) {
                    AddOnce(patched, entry.group);
                }
            }

            // A patch of the file into a field that changes as a whole would write over its new value
            for (const PatchEntry& entry : PatchEntries(element, PatchPlace::Component)) {
                if (!Contains(patched, entry.group) && changesWhole(entry.group.c_str())) {
                    RemoveWithComments(entry.element);
                }
            }

            Vector<String> replaced;
            for (const String& field : patched) {
                const char* name = field.c_str();
                const bool whole = HasField(element, name) || HasField(nowFields, name) || HasField(wasFields, name);
                if (whole && (changesWhole(name) || !SamePatchesInto(now, was, field))) {
                    RemoveField(element, name);
                    RemoveField(wasFields, name);
                    replaced.push_back(field);
                }
            }
            XmlFieldDiff::PatchChangedFields(nowFields, wasFields, element);
            PatchPatches(element, now, was, PatchPlace::Component, eastl::move(replaced), &NoNodeNormalForm);
        }

        /// Patches the `<components>` of a reference, whose entries are matched by type; true when an override was removed
        bool PatchOverrideList(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base) {
            Vector<pugi::xml_node> overrides = ElementsNamed(current, kComponentElementName);
            for (const pugi::xml_node was : ElementsNamed(base, kComponentElementName)) {
                if (!FindOverride(current, was.attribute(kComponentTypeAttribute.data()).value())) {
                    overrides.push_back(was);
                }
            }

            bool removed = false;
            for (const pugi::xml_node entry : overrides) {
                const char* type = entry.attribute(kComponentTypeAttribute.data()).value();
                // A side without the override reads as one that overrides nothing, so the type is never a field that differs
                pugi::xml_document none;
                none.append_child(kComponentElementName.data()).append_attribute(kComponentTypeAttribute.data()).set_value(type);
                const pugi::xml_node now = FindOverride(current, type) ? FindOverride(current, type) : none.first_child();
                const pugi::xml_node was = FindOverride(base, type) ? FindOverride(base, type) : none.first_child();
                if (SameText(now, was)) {
                    continue;
                }
                const pugi::xml_node element = FindOverride(target, type);
                if (!element) {
                    if (!OverridesNothing(now)) {
                        target.append_copy(now);
                    }
                    continue;
                }
                PatchComponentOverride(element, now, was);
                if (OverridesNothing(element)) {
                    target.remove_child(element);
                    removed = true;
                }
            }
            return removed;
        }

        /// False for a type this build does not have
        bool TypeAllowsSeveral(StringView type) {
            const ClassMeta* const meta = AbstractFactory<IComponent>::GetInstance().FindMeta(type);
            return meta && AllowsSeveral(*meta);
        }

        /// The groups of the patches of a reference that name a component of its node by its identity, each once
        Vector<String> IdentityGroups(Span<const PatchEntry> entries) {
            const String prefix = Format("{}{}{}{}", kComponentsElementName, kOverrideSelectorOpen, kSeveralIdentityAttribute, kOverrideSelectorAssign);
            Vector<String> groups;
            for (const PatchEntry& entry : entries) {
                if (StringView{entry.group}.starts_with(StringView{prefix})) {
                    AddOnce(groups, entry.group);
                }
            }
            return groups;
        }

        /// Whether @p set, a `patch-set`, writes the fields of @p override, a `<component>`, and no others
        bool SameFields(pugi::xml_node override, pugi::xml_node set) {
            const Vector<String> names = XmlFieldDiff::FieldNames(override, set);
            return eastl::all_of(names.begin(), names.end(), [&](const String& name) {
                return StringView{name} == kComponentTypeAttribute || StringView{name} == kPatchPathAttribute ||
                       XmlFieldDiff::ReadField(override, name.c_str()) == XmlFieldDiff::ReadField(set, name.c_str());
            });
        }

        /**
         * @brief Gives a `<component>` override of @p form the spelling of @p other where both say the same change: there it is a
         * `patch-set` that names the component by its identity
         *
         * A second component of the type that comes or goes changes how the change is spelled and not the change, so the element
         * of the file stays as it is.
         *
         * @param held Whether the file has the spelling to keep, for the override of the type and the `patch-set` that says the same
         */
        void RespellOverrides(pugi::xml_node form, pugi::xml_node other, FunctionRef<bool(const char* type, const PatchEntry& set)> held) {
            pugi::xml_node list = form.child(kComponentsElementName.data());
            if (!list || !IdentityGroups(PatchEntries(form, PatchPlace::Node)).empty()) {
                return;
            }
            const Vector<PatchEntry> others = PatchEntries(other, PatchPlace::Node);
            const Vector<String> groups = IdentityGroups(others);
            for (const pugi::xml_node override : ElementsNamed(list, kComponentElementName)) {
                const char* type = override.attribute(kComponentTypeAttribute.data()).value();
                if (FindOverride(other.child(kComponentsElementName.data()), type) || !TypeAllowsSeveral(type)) {
                    continue;
                }
                const auto said = eastl::find_if(others.begin(), others.end(), [&](const PatchEntry& entry) {
                    return IsNamed(entry.element, kPatchSetElementName) && entry.path == entry.group && Contains(groups, entry.group) && SameFields(override, entry.element) && held(type, entry);
                });
                if (said != others.end()) {
                    form.append_copy(said->element);
                    list.remove_child(override);
                }
            }
            if (!list.first_child()) {
                form.remove_child(list);
            }
        }

        /**
         * @brief Takes out of @p target, a reference, what says a change of a component of a type that allows several another way than the forms do
         *
         * A writer says such a change by a `<component>` override while the node and its file hold one of the type, and by patches that
         * name its identity while either holds several. The node file changes on its own, so the file of a scene can hold the other form,
         * which would write over the new value.
         *
         * @return The groups of the patches that are written whole in the place of a removed override
         */
        Vector<String> DropOtherSpelling(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base) {
            const Vector<PatchEntry> now = PatchEntries(current, PatchPlace::Node);
            const Vector<PatchEntry> was = PatchEntries(base, PatchPlace::Node);
            const Vector<PatchEntry> held = PatchEntries(target, PatchPlace::Node);
            const pugi::xml_node currentList = current.child(kComponentsElementName.data());
            const pugi::xml_node baseList = base.child(kComponentsElementName.data());
            pugi::xml_node targetList = target.child(kComponentsElementName.data());

            Vector<String> groups = IdentityGroups(now);
            for (const String& group : IdentityGroups(was)) {
                AddOnce(groups, group);
            }
            if (groups.empty()) {
                // An override changed that the file does not hold: patches by identity of the file may be what it spells it by
                const Vector<String> spelled = IdentityGroups(held);
                const auto saidElsewhere = [&](pugi::xml_node override) {
                    const char* type = override.attribute(kComponentTypeAttribute.data()).value();
                    const pugi::xml_node is = FindOverride(currentList, type);
                    const pugi::xml_node old = FindOverride(baseList, type);
                    return !FindOverride(targetList, type) && !(is && old && SameText(is, old)) && TypeAllowsSeveral(type);
                };
                const Vector<pugi::xml_node> ours = ElementsNamed(currentList, kComponentElementName);
                const Vector<pugi::xml_node> theirs = ElementsNamed(baseList, kComponentElementName);
                if (!spelled.empty() && (eastl::any_of(ours.begin(), ours.end(), saidElsewhere) || eastl::any_of(theirs.begin(), theirs.end(), saidElsewhere))) {
                    for (const PatchEntry& entry : held) {
                        if (Contains(spelled, entry.group)) {
                            RemoveWithComments(entry.element);
                        }
                    }
                }
                return {};
            }

            const bool spelledByOverride = eastl::any_of(was.begin(), was.end(), [&](const PatchEntry& old) {
                const PatchEntry* same = FindEntry(now, old.key);
                return Contains(groups, old.group) && !(same && SameText(same->element, old.element)) && !FindEntry(held, old.key);
            });
            bool dropped = false;
            for (const pugi::xml_node override : ElementsNamed(targetList, kComponentElementName)) {
                const char* type = override.attribute(kComponentTypeAttribute.data()).value();
                if (spelledByOverride && !FindOverride(currentList, type) && !FindOverride(baseList, type) && TypeAllowsSeveral(type)) {
                    targetList.remove_child(override);
                    dropped = true;
                }
            }
            if (!dropped) {
                return {};
            }
            if (!targetList.first_child()) {
                target.remove_child(targetList);
            }
            return groups;
        }

        /// The overrides of @p target, a reference, from the normal form @p base to @p current
        void PatchReference(pugi::xml_node target, pugi::xml_node currentForm, pugi::xml_node baseForm, NodeNormalFormRef normalFormOf) {
            pugi::xml_document copies;
            const pugi::xml_node current = copies.append_copy(currentForm);
            const pugi::xml_node base = copies.append_copy(baseForm);
            const Vector<PatchEntry> inFile = PatchEntries(target, PatchPlace::Node);
            const pugi::xml_node overrides = target.child(kComponentsElementName.data());
            RespellOverrides(base, currentForm, [&](const char* type, const PatchEntry& /*set*/) { return !FindOverride(overrides, type).empty(); });
            RespellOverrides(current, baseForm, [&](const char* /*type*/, const PatchEntry& set) { return FindEntry(inFile, set.key) != nullptr; });
            Vector<String> respelled = DropOtherSpelling(target, current, base);
            PatchListOf(target, current, base, kComponentsElementName, &PatchOverrideList);
            PatchPatches(target, current, base, PatchPlace::Node, eastl::move(respelled), normalFormOf);
        }

        /// Edits @p target, the element of a node paired with @p current, whose normal form was @p base
        void PatchNode(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, NodeNormalFormRef normalFormOf, bool keepUnloaded) {
            PatchFieldsBesides(target, current, base, kNodeLists);
            if (IsReference(current)) {
                PatchReference(target, current, base, normalFormOf);
                return;
            }
            PatchListOf(target, current, base, kComponentsElementName, &PatchComponentList);
            PatchListOf(target, current, base, kChildrenElementName,
                        [&](pugi::xml_node list, pugi::xml_node currentList, pugi::xml_node /*baseList*/) { return PatchNodeList(list, currentList, normalFormOf, keepUnloaded); });
        }

        /// The element of @p file, which another writer may have changed, that loaded[@p at] stands for: the one of its type when each holds
        /// one at most, else that of @p paired, its pair among @p loadsAs, the normal forms of the components of the file
        pugi::xml_node CounterpartIn(Span<const pugi::xml_node> file, Span<const pugi::xml_node> loadsAs, Span<const pugi::xml_node> loaded, size_t at, size_t paired) {
            const StringView type = TypeOf(loaded[at]);
            if (CountOfType(file, type) <= 1 && CountOfType(loaded, type) <= 1) {
                return NthOfType(file, type, 0);
            }
            return paired == kUnpaired ? pugi::xml_node{} : NthOfType(file, TypeOf(loadsAs[paired]), OrdinalOfType(loadsAs, paired));
        }

        /// Of the @p count elements of a file those that stand for nothing that was read, by @p inFile, the pairs of what was
        Vector<bool> UnreadInFile(Span<const size_t> inFile, size_t count) {
            Vector<bool> unread(count, true);
            for (const size_t j : inFile) {
                if (j != kUnpaired) {
                    unread[j] = false;
                }
            }
            return unread;
        }

        /// True when one of the @p unread elements, of the normal forms @p forms, is @p text: the file has this addition already. That
        /// element is taken, so it answers for one addition only
        bool TakeAddition(const NodeList& forms, Vector<bool>& unread, const String& text) {
            for (size_t j = 0; j < forms.texts.size(); ++j) {
                if (unread[j] && forms.texts[j] == text) {
                    unread[j] = false;
                    return true;
                }
            }
            return false;
        }

        /// PatchComponentList for a file that may differ from @p base: only a component that differs between the normal forms is touched,
        /// and none is removed. @p loadsAs is the `<components>` of what the file loads as
        bool MergeComponentList(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, pugi::xml_node loadsAs) {
            const Vector<pugi::xml_node> file = ElementsNamed(target, kComponentElementName);
            const NodeList forms = WithTexts(ElementsNamed(loadsAs, kComponentElementName));
            const NodeList loaded = WithTexts(ElementsNamed(base, kComponentElementName));
            const NodeList wanted = WithTexts(ElementsNamed(current, kComponentElementName));

            const Vector<size_t> inFile = PairForMerge(loaded, forms, kFileComponentMatches);
            const Vector<size_t> pairs = PairForMerge(wanted, loaded, kFormComponentMatches);
            Vector<bool> unread = UnreadInFile(inFile, forms.nodes.size());
            for (size_t i = 0; i < wanted.nodes.size(); ++i) {
                if (pairs[i] != kUnpaired && wanted.texts[i] == loaded.texts[pairs[i]]) {
                    continue;
                }
                const pugi::xml_node now = wanted.nodes[i];
                const StringView type = TypeOf(now);
                const bool several = TypeAllowsSeveral(type);
                pugi::xml_node was = pairs[i] == kUnpaired ? pugi::xml_node{} : loaded.nodes[pairs[i]];
                pugi::xml_node element = was ? CounterpartIn(file, forms.nodes, loaded.nodes, pairs[i], inFile[pairs[i]]) : pugi::xml_node{};
                // Another writer added the one component of this type: it takes the fields written here
                if (!element && !several) {
                    element = NthOfType(file, type, 0);
                }
                if (!element) {
                    if (!(several && TakeAddition(forms, unread, wanted.texts[i]))) {
                        target.append_copy(now);
                    }
                    continue;
                }
                pugi::xml_document blank;
                if (!was) {
                    was = blank.append_child(kComponentElementName.data());
                    was.append_attribute(kComponentTypeAttribute.data()).set_value(now.attribute(kComponentTypeAttribute.data()).value());
                }
                XmlFieldDiff::PatchChangedFields(now, was, element);
            }
            return false;
        }

        /// The same for a `<children>` element. A child that differs is followed to what it was in @p base and from there to the element of
        /// the file: its place in the list says nothing once a child was removed, inserted or moved
        bool MergeNodeList(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, NodeNormalFormRef normalFormOf) {
            const Vector<pugi::xml_node> file = ElementsNamed(target, kNodeElementName);
            const NodeList loaded = WithTexts(ElementsNamed(base, kNodeElementName));
            const NodeList wanted = WithTexts(ElementsNamed(current, kNodeElementName));

            pugi::xml_document normalForms;
            const NodeList forms = WithTexts(NormalForms(file, normalFormOf, normalForms));
            const Vector<size_t> inFile = PairForMerge(loaded, forms, kElementMatches);
            const Vector<size_t> pairs = PairForMerge(wanted, loaded, kFormMatches);
            Vector<bool> unread = UnreadInFile(inFile, forms.nodes.size());
            for (size_t i = 0; i < wanted.nodes.size(); ++i) {
                if (pairs[i] != kUnpaired && wanted.texts[i] == loaded.texts[pairs[i]]) {
                    continue;
                }
                const pugi::xml_node now = wanted.nodes[i];
                const pugi::xml_node was = pairs[i] == kUnpaired ? pugi::xml_node{} : loaded.nodes[pairs[i]];
                const pugi::xml_node element = was && inFile[pairs[i]] != kUnpaired ? file[inFile[pairs[i]]] : pugi::xml_node{};
                if (!element) {
                    if (!TakeAddition(forms, unread, wanted.texts[i])) {
                        target.append_copy(now);
                    }
                } else if (SameItemIdentity(now, was, kFileNodeIdentity)) {
                    PatchNodeElement(element, now, was, normalFormOf);
                } else {
                    // The node is written as another one now, such as an instance that no reference can say any more: it takes the place of its element
                    target.insert_copy_before(now, element);
                    target.remove_child(element);
                }
            }
            return false;
        }

    }  // namespace

    void PatchNodeElement(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, NodeNormalFormRef normalFormOf) {
        // What the file loads as is the base: a save, which takes exactly what the current form removed, moved or inserted
        pugi::xml_document loads;
        const pugi::xml_node holder = loads.append_child(kNodeElementName.data());
        if (normalFormOf(target, holder) && SameText(holder.first_child(), base)) {
            PatchNode(target, current, base, normalFormOf, /*keepUnloaded=*/true);
            return;
        }
        const pugi::xml_node fileComponents = holder.first_child().child(kComponentsElementName.data());
        PatchFieldsBesides(target, current, base, kNodeLists);
        if (IsReference(current)) {
            PatchReference(target, current, base, normalFormOf);
            return;
        }
        PatchListOf(target, current, base, kComponentsElementName,
                    [&](pugi::xml_node list, pugi::xml_node currentList, pugi::xml_node baseList) { return MergeComponentList(list, currentList, baseList, fileComponents); });
        PatchListOf(target, current, base, kChildrenElementName,
                    [&](pugi::xml_node list, pugi::xml_node currentList, pugi::xml_node baseList) { return MergeNodeList(list, currentList, baseList, normalFormOf); });
    }

    void PatchSceneElement(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, NodeNormalFormRef normalFormOf) {
        PatchFieldsBesides(target, current, base, kSceneLists);

        const pugi::xml_node currentNodes = current.child(kNodesElementName.data());
        pugi::xml_node nodes = target.child(kNodesElementName.data());
        if (!nodes) {
            if (!currentNodes.first_child()) {
                return;
            }
            nodes = target.append_child(kNodesElementName.data());
        }
        PatchNodeList(nodes, currentNodes, normalFormOf, /*keepUnloaded=*/false);
    }

}  // namespace BECore
