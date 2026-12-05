#include "SceneElementPatch.h"

#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/Overrides/NodeOverridePatch.h>
#include <BECore/Scene/Overrides/NodeOverridePath.h>
#include <BECore/Scene/SceneNodeFiles.h>

namespace BECore {

    namespace {

        constexpr const char* kNameAttribute = "name";
        constexpr const char* kTypeAttribute = "type";

        // The child elements that are not fields: each is a list with rules of its own
        constexpr Array<StringView, 1> kSceneLists{kNodesElementName};
        constexpr Array<StringView, 2> kNodeLists{kComponentsElementName, kChildrenElementName};

        constexpr size_t kUnpaired = static_cast<size_t>(-1);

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

        bool SameAttribute(pugi::xml_node left, pugi::xml_node right, const char* name) {
            return StringView{left.attribute(name).value()} == right.attribute(name).value();
        }

        void PatchFieldsBesides(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, Span<const StringView> lists) {
            pugi::xml_document currentCopy;
            pugi::xml_document baseCopy;
            pugi::xml_node currentFields = currentCopy.append_copy(current);
            pugi::xml_node baseFields = baseCopy.append_copy(base);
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
            return SameAttribute(current, file, kNodeRefAttribute.data()) && SameAttribute(current, file, kTypeAttribute) && SameAttribute(current, file, kNameAttribute);
        }

        /// True when @p current may be @p file under another name: a reference of the same file, or an inline node of the same type and component types
        bool SameShape(pugi::xml_node current, pugi::xml_node file) {
            if (!SameAttribute(current, file, kNodeRefAttribute.data()) || !SameAttribute(current, file, kTypeAttribute)) {
                return false;
            }
            if (IsReference(current)) {
                return true;
            }
            const Vector<pugi::xml_node> ours = ElementsNamed(current.child(kComponentsElementName.data()), kComponentElementName);
            const Vector<pugi::xml_node> theirs = ElementsNamed(file.child(kComponentsElementName.data()), kComponentElementName);
            return ours.size() == theirs.size() &&
                   eastl::equal(ours.begin(), ours.end(), theirs.begin(), [](pugi::xml_node left, pugi::xml_node right) { return SameAttribute(left, right, kTypeAttribute); });
        }

        /// For each node of @p current the index in @p normals of the node of the file it stands for, kUnpaired for a new one. An empty normal form pairs with nothing
        Vector<size_t> PairNodes(Span<const pugi::xml_node> current, Span<const pugi::xml_node> normals) {
            Vector<size_t> pairs(current.size(), kUnpaired);
            Vector<bool> taken(normals.size(), false);
            // The surest match first, over the whole list: a weaker one must not take a node that a later one matches better
            for (const auto matches : {&SameText, &SameIdentity, &SameShape}) {
                for (size_t i = 0; i < current.size(); ++i) {
                    for (size_t j = 0; pairs[i] == kUnpaired && j < normals.size(); ++j) {
                        if (!taken[j] && normals[j] && matches(current[i], normals[j])) {
                            pairs[i] = j;
                            taken[j] = true;
                        }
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

        void PatchNode(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, NodeNormalFormRef normalFormOf);

        /// Patches a `<nodes>` or `<children>` element; true when a node of it was removed
        bool PatchNodeList(pugi::xml_node target, pugi::xml_node current, NodeNormalFormRef normalFormOf) {
            const Vector<pugi::xml_node> file = ElementsNamed(target, kNodeElementName);
            const Vector<pugi::xml_node> wanted = ElementsNamed(current, kNodeElementName);

            pugi::xml_document normalForms;
            const Vector<pugi::xml_node> normals = NormalForms(file, normalFormOf, normalForms);
            // Taken before the list changes
            Vector<Block> blocks(file.size());
            for (size_t i = 0; i < file.size(); ++i) {
                blocks[i] = WithCommentsAbove(file[i]);
            }

            const Vector<size_t> pairs = PairNodes(wanted, normals);
            Vector<bool> kept(file.size(), false);
            Vector<Slot> slots(wanted.size());
            for (size_t i = 0; i < wanted.size(); ++i) {
                if (pairs[i] == kUnpaired) {
                    slots[i].added = wanted[i];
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
                } else {
                    RemoveBlock(target, blocks[i]);
                    removed = true;
                }
            }
            ArrangeList(target, eastl::move(waiting), slots);

            for (size_t i = 0; i < wanted.size(); ++i) {
                if (pairs[i] != kUnpaired && !SameText(wanted[i], normals[pairs[i]])) {
                    PatchNode(file[pairs[i]], wanted[i], normals[pairs[i]], normalFormOf);
                }
            }
            return removed;
        }

        /// The `<component>` number @p index (from 0) of type @p type among @p components, empty when there are not that many
        pugi::xml_node NthOfType(Span<const pugi::xml_node> components, StringView type, size_t index) {
            for (const pugi::xml_node component : components) {
                if (StringView{component.attribute(kTypeAttribute).value()} == type && index-- == 0) {
                    return component;
                }
            }
            return {};
        }

        /// How many components of the type of components[@p index] stand before it
        size_t OrdinalOfType(Span<const pugi::xml_node> components, size_t index) {
            return static_cast<size_t>(
                eastl::count_if(components.begin(), components.begin() + index, [&](pugi::xml_node earlier) { return SameAttribute(earlier, components[index], kTypeAttribute); }));
        }

        /// Patches the `<components>` of an inline node; true when a component was removed
        bool PatchComponentList(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base) {
            const Vector<pugi::xml_node> file = ElementsNamed(target, kComponentElementName);
            const Vector<pugi::xml_node> loaded = ElementsNamed(base, kComponentElementName);
            const Vector<pugi::xml_node> wanted = ElementsNamed(current, kComponentElementName);

            Vector<Slot> slots(wanted.size());
            for (size_t i = 0; i < wanted.size(); ++i) {
                const StringView type = wanted[i].attribute(kTypeAttribute).value();
                const size_t ordinal = OrdinalOfType(wanted, i);
                const pugi::xml_node was = NthOfType(loaded, type, ordinal);
                const pugi::xml_node element = NthOfType(file, type, ordinal);
                if (was && element) {
                    XmlFieldDiff::PatchChangedFields(wanted[i], was, element);
                    slots[i].kept = element;
                } else {
                    slots[i].added = wanted[i];
                }
            }

            bool removed = false;
            Vector<Block> waiting;
            for (size_t i = 0; i < file.size(); ++i) {
                if (eastl::any_of(slots.begin(), slots.end(), [&](const Slot& slot) { return slot.kept == file[i]; })) {
                    waiting.push_back({file[i], file[i]});
                    continue;
                }
                // One that does not load is not in the base: it is nothing the current scene could have removed
                if (NthOfType(loaded, file[i].attribute(kTypeAttribute).value(), OrdinalOfType(file, i))) {
                    target.remove_child(file[i]);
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
                const pugi::xml_node children = node.child(kChildrenElementName.data());
                const bool beforeChildren = name == kComponentsElementName && children;
                list = beforeChildren ? node.insert_child_before(name.data(), children) : node.append_child(name.data());
            }
            if (patch(list, currentList, baseList) && !list.first_child()) {
                node.remove_child(list);
            }
        }

        /// The `<component type="@p type">` of @p list, empty when there is none
        pugi::xml_node FindOverride(pugi::xml_node list, const char* type) {
            return list.find_child_by_attribute(kComponentElementName.data(), kTypeAttribute, type);
        }

        bool OverridesNothing(pugi::xml_node component) {
            const pugi::xml_attribute first = component.first_attribute();
            return StringView{first.name()} == kTypeAttribute && !first.next_attribute() && !component.first_child();
        }

        /// The field of its element that the path of the patch element @p patch leads into; empty for a path that does not parse
        String PatchedField(pugi::xml_node patch) {
            const auto path = ParseNodeOverridePath(patch.attribute(kPatchPathAttribute.data()).value());
            return path ? String(path->front().field) : String{};
        }

        Vector<pugi::xml_node> PatchElements(pugi::xml_node component) {
            Vector<pugi::xml_node> patches;
            for (pugi::xml_node child = component.first_child(); child; child = child.next_sibling()) {
                if (IsNodePatchElement(child)) {
                    patches.push_back(child);
                }
            }
            return patches;
        }

        bool SamePatches(pugi::xml_node left, pugi::xml_node right) {
            const Vector<pugi::xml_node> ours = PatchElements(left);
            const Vector<pugi::xml_node> theirs = PatchElements(right);
            return ours.size() == theirs.size() && eastl::equal(ours.begin(), ours.end(), theirs.begin(), &SameText);
        }

        /// @p component without its patch elements, copied into @p holder
        pugi::xml_node FieldsOf(pugi::xml_node component, pugi::xml_document& holder) {
            pugi::xml_node fields = holder.append_copy(component);
            for (const pugi::xml_node patch : PatchElements(fields)) {
                fields.remove_child(patch);
            }
            return fields;
        }

        bool Contains(Span<const String> names, StringView name) {
            return eastl::any_of(names.begin(), names.end(), [&](const String& known) { return StringView{known} == name; });
        }

        /**
         * @brief Edits @p element, the override of a component in the file, from the normal form @p was to @p now
         *
         * Fields are edited one by one. The patch elements into a field that changes go as a block and those of @p now are appended in
         * their order; a field the file writes whole and the normal forms change by patches goes with them.
         */
        void PatchComponentOverride(pugi::xml_node element, pugi::xml_node now, pugi::xml_node was) {
            pugi::xml_document nowCopy;
            pugi::xml_document wasCopy;
            const pugi::xml_node nowFields = FieldsOf(now, nowCopy);
            const pugi::xml_node wasFields = FieldsOf(was, wasCopy);

            const bool repatch = !SamePatches(now, was);
            Vector<String> patched;  // the fields the patches of the normal forms lead into, when those differ
            if (repatch) {
                for (const pugi::xml_node side : {now, was}) {
                    for (const pugi::xml_node patch : PatchElements(side)) {
                        patched.push_back(PatchedField(patch));
                    }
                }
            }

            for (const pugi::xml_node patch : PatchElements(element)) {
                const String field = PatchedField(patch);
                if (Contains(patched, field) || XmlFieldDiff::ReadField(nowFields, field.c_str()) != XmlFieldDiff::ReadField(wasFields, field.c_str())) {
                    element.remove_child(patch);
                }
            }
            for (const String& field : patched) {
                if (XmlFieldDiff::ReadField(nowFields, field.c_str()) == XmlFieldDiff::Field{}) {
                    element.remove_attribute(field.c_str());
                    while (element.remove_child(field.c_str())) {
                    }
                }
            }
            XmlFieldDiff::PatchChangedFields(nowFields, wasFields, element);
            for (const pugi::xml_node patch : PatchElements(now)) {
                if (repatch && Contains(patched, PatchedField(patch))) {
                    element.append_copy(patch);
                }
            }
        }

        /// Patches the `<components>` of a reference, whose entries are matched by type; true when an override was removed
        bool PatchOverrideList(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base) {
            Vector<pugi::xml_node> overrides = ElementsNamed(current, kComponentElementName);
            for (const pugi::xml_node was : ElementsNamed(base, kComponentElementName)) {
                if (!FindOverride(current, was.attribute(kTypeAttribute).value())) {
                    overrides.push_back(was);
                }
            }

            bool removed = false;
            for (const pugi::xml_node entry : overrides) {
                const char* type = entry.attribute(kTypeAttribute).value();
                // A side without the override reads as one that overrides nothing, so the type is never a field that differs
                pugi::xml_document none;
                none.append_child(kComponentElementName.data()).append_attribute(kTypeAttribute).set_value(type);
                const pugi::xml_node now = FindOverride(current, type) ? FindOverride(current, type) : none.first_child();
                const pugi::xml_node was = FindOverride(base, type) ? FindOverride(base, type) : none.first_child();
                if (SameText(now, was)) {
                    continue;
                }
                const pugi::xml_node element = FindOverride(target, type);
                if (!element) {
                    target.append_copy(now);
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

        /// Edits @p target, the element of a node paired with @p current, whose normal form was @p base
        void PatchNode(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, NodeNormalFormRef normalFormOf) {
            PatchFieldsBesides(target, current, base, kNodeLists);
            if (IsReference(current)) {
                PatchListOf(target, current, base, kComponentsElementName, &PatchOverrideList);
                return;
            }
            PatchListOf(target, current, base, kComponentsElementName, &PatchComponentList);
            PatchListOf(target, current, base, kChildrenElementName,
                        [&](pugi::xml_node list, pugi::xml_node currentList, pugi::xml_node /*baseList*/) { return PatchNodeList(list, currentList, normalFormOf); });
        }

        /// PatchComponentList for a file that may differ from @p base: only a component that differs between the normal forms is touched, and none is removed
        bool MergeComponentList(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base) {
            const Vector<pugi::xml_node> file = ElementsNamed(target, kComponentElementName);
            const Vector<pugi::xml_node> loaded = ElementsNamed(base, kComponentElementName);
            const Vector<pugi::xml_node> wanted = ElementsNamed(current, kComponentElementName);

            for (size_t i = 0; i < wanted.size(); ++i) {
                const StringView type = wanted[i].attribute(kTypeAttribute).value();
                const size_t ordinal = OrdinalOfType(wanted, i);
                const pugi::xml_node was = NthOfType(loaded, type, ordinal);
                if (was && SameText(wanted[i], was)) {
                    continue;
                }
                const pugi::xml_node element = NthOfType(file, type, ordinal);
                if (was && element) {
                    XmlFieldDiff::PatchChangedFields(wanted[i], was, element);
                } else {
                    target.append_copy(wanted[i]);
                }
            }
            return false;
        }

        /// The same for a `<children>` element: a child that differs is merged into the element of the file that pairs with what it was
        bool MergeNodeList(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, NodeNormalFormRef normalFormOf) {
            const Vector<pugi::xml_node> file = ElementsNamed(target, kNodeElementName);
            const Vector<pugi::xml_node> loaded = ElementsNamed(base, kNodeElementName);
            const Vector<pugi::xml_node> wanted = ElementsNamed(current, kNodeElementName);

            pugi::xml_document normalForms;
            const Vector<size_t> pairs = PairNodes(loaded, NormalForms(file, normalFormOf, normalForms));
            for (size_t i = 0; i < wanted.size(); ++i) {
                const bool known = i < loaded.size();
                if (known && SameText(wanted[i], loaded[i])) {
                    continue;
                }
                if (known && pairs[i] != kUnpaired) {
                    PatchNodeElement(file[pairs[i]], wanted[i], loaded[i], normalFormOf);
                } else {
                    target.append_copy(wanted[i]);
                }
            }
            return false;
        }

    }  // namespace

    void PatchNodeElement(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, NodeNormalFormRef normalFormOf) {
        PatchFieldsBesides(target, current, base, kNodeLists);
        PatchListOf(target, current, base, kComponentsElementName, &MergeComponentList);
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
        PatchNodeList(nodes, currentNodes, normalFormOf);
    }

}  // namespace BECore
