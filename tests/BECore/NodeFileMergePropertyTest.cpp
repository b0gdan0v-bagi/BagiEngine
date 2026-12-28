// The three-way merge of a node file (PatchNodeElement) over random trees: edits of two writers that touch different nodes merge into both of them.

#include <BECore/Format/Format.h>
#include <BECore/Scene/SceneElementPatch.h>
#include <BECore/Types/Types.h>
#include <Common/Printers.h>
#include <Common/SceneTestSupport.h>
#include <Common/SeededSequence.h>
#include <EASTL/sort.h>
#include <gtest/gtest.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    namespace {

        constexpr uint64_t kSeeds = 300;
        constexpr size_t kMaxDepth = 3;
        constexpr size_t kMaxChildren = 4;
        constexpr size_t kMineEdits = 4;
        constexpr size_t kTheirEdits = 8;

        // Every node has a marker of its own, which no edit changes: what says which node of the result is which
        constexpr const char* kMarker = "marker";

        pugi::xml_node ListOf(pugi::xml_node node, const char* list) {
            const pugi::xml_node found = node.child(list);
            if (found) {
                return found;
            }
            // `<components>` stands before `<children>`, as a save writes them
            return StringView(list) == "components" && node.child("children") ? node.insert_child_before(list, node.child("children")) : node.append_child(list);
        }

        void CollectNodes(pugi::xml_node node, Vector<pugi::xml_node>& out) {
            out.push_back(node);
            for (const pugi::xml_node child : node.child("children").children("node")) {
                CollectNodes(child, out);
            }
        }

        Vector<pugi::xml_node> Nodes(pugi::xml_node root) {
            Vector<pugi::xml_node> nodes;
            CollectNodes(root, nodes);
            return nodes;
        }

        pugi::xml_node Find(pugi::xml_node root, uint32_t marker) {
            for (const pugi::xml_node node : Nodes(root)) {
                if (node.attribute(kMarker).as_uint() == marker) {
                    return node;
                }
            }
            return {};
        }

        uint32_t MarkerOf(pugi::xml_node node) {
            return node.attribute(kMarker).as_uint();
        }

        size_t DepthOf(pugi::xml_node node, pugi::xml_node root) {
            size_t depth = 0;
            for (; node != root; node = node.parent().parent()) {
                ++depth;
            }
            return depth;
        }

        void SetAttribute(pugi::xml_node node, const char* name, uint32_t value) {
            pugi::xml_attribute attribute = node.attribute(name);
            if (!attribute) {
                attribute = node.append_attribute(name);
            }
            attribute.set_value(value);
        }

        void AddNodeContent(pugi::xml_node node, uint32_t marker, SeededSequence& random) {
            node.append_attribute("name").set_value(Format("n{}", marker).c_str());
            node.append_attribute(kMarker).set_value(marker);
            const size_t components = 1 + random.Below(2);
            for (size_t i = 0; i < components; ++i) {
                pugi::xml_node component = ListOf(node, "components").append_child("component");
                component.append_attribute("type").set_value(Format("Base{}", i).c_str());
                component.append_attribute("value").set_value(marker);
            }
        }

        void Grow(pugi::xml_node node, size_t depth, uint32_t& marker, SeededSequence& random) {
            const size_t children = depth == kMaxDepth ? 0 : (depth == 0 ? 2 : 0) + random.Below(kMaxChildren - 1);
            for (size_t i = 0; i < children; ++i) {
                pugi::xml_node child = ListOf(node, "children").append_child("node");
                AddNodeContent(child, ++marker, random);
                Grow(child, depth + 1, marker, random);
            }
        }

        CORE_ENUM(EditKind, uint8_t, NodeField, ComponentField, AddComponent, Rename, Insert, Remove, Move, Comment)

        /// One edit, by markers, so that it can be made again on another copy of the tree
        struct Edit {
            EditKind kind = EditKind::NodeField;
            uint32_t node = 0;
            uint32_t parent = 0;  ///< Insert and Move: the node whose children it goes to
            uint32_t before = 0;  ///< Insert and Move: the sibling it goes ahead of; 0 for the end
            uint32_t value = 0;   ///< the new value, the marker of an inserted node, the number of an added component
        };

        void Make(pugi::xml_node root, const Edit& edit) {
            pugi::xml_node node = Find(root, edit.node);
            const auto place = [&](pugi::xml_node moved) {
                pugi::xml_node list = ListOf(Find(root, edit.parent), "children");
                const pugi::xml_node before = edit.before != 0 ? Find(root, edit.before) : pugi::xml_node{};
                return moved ? (before ? list.insert_move_before(moved, before) : list.append_move(moved)) : (before ? list.insert_child_before("node", before) : list.append_child("node"));
            };
            switch (edit.kind) {
                case EditKind::NodeField:
                    SetAttribute(node, "layer", edit.value);
                    break;
                case EditKind::ComponentField:
                    SetAttribute(node.child("components").child("component"), "value", edit.value);
                    break;
                case EditKind::AddComponent: {
                    pugi::xml_node component = ListOf(node, "components").append_child("component");
                    component.append_attribute("type").set_value(Format("Added{}", edit.value).c_str());
                    component.append_attribute("value").set_value(edit.value);
                    break;
                }
                case EditKind::Rename:
                    node.attribute("name").set_value(Format("renamed{}", edit.value).c_str());
                    break;
                case EditKind::Insert: {
                    SeededSequence random(edit.value);
                    AddNodeContent(place({}), edit.value, random);
                    break;
                }
                case EditKind::Remove: {
                    pugi::xml_node list = node.parent();
                    list.remove_child(node);
                    if (!list.first_child()) {
                        list.parent().remove_child(list);
                    }
                    break;
                }
                case EditKind::Move: {
                    pugi::xml_node list = node.parent();
                    place(node);
                    if (!list.first_child()) {
                        list.parent().remove_child(list);
                    }
                    break;
                }
                case EditKind::Comment:
                    node.parent().insert_child_before(pugi::node_comment, node).set_value(" theirs ");
                    break;
            }
        }

        bool Holds(pugi::xml_node subtree, const Vector<uint32_t>& markers) {
            const Vector<pugi::xml_node> nodes = Nodes(subtree);
            return eastl::any_of(nodes.begin(), nodes.end(), [&markers](pugi::xml_node node) { return eastl::find(markers.begin(), markers.end(), MarkerOf(node)) != markers.end(); });
        }

        /// One edit of the other writer that keeps off the nodes of @p mine; an empty one when the drawn kind has no node to take
        Optional<Edit> DrawTheirs(pugi::xml_node root, const Vector<uint32_t>& mine, uint32_t& marker, SeededSequence& random) {
            const Vector<pugi::xml_node> nodes = Nodes(root);
            Edit edit;
            edit.kind = static_cast<EditKind>(random.Below(EnumUtils<EditKind>::Count()));
            const pugi::xml_node node = nodes[random.Below(nodes.size())];
            edit.node = MarkerOf(node);
            const bool isMine = eastl::find(mine.begin(), mine.end(), edit.node) != mine.end();
            edit.value = ++marker;
            const auto drawBefore = [&](pugi::xml_node parent) {
                Vector<uint32_t> siblings{0};
                for (const pugi::xml_node child : parent.child("children").children("node")) {
                    if (MarkerOf(child) != edit.node) {
                        siblings.push_back(MarkerOf(child));
                    }
                }
                edit.parent = MarkerOf(parent);
                edit.before = random.Pick(siblings);
            };
            switch (edit.kind) {
                case EditKind::NodeField:
                case EditKind::ComponentField:
                case EditKind::AddComponent:
                    return isMine ? Optional<Edit>{} : Optional<Edit>{edit};
                case EditKind::Rename:
                    return Holds(node, mine) ? Optional<Edit>{} : Optional<Edit>{edit};
                case EditKind::Insert:
                    drawBefore(node);
                    return edit;
                case EditKind::Remove:
                    return node == root || Holds(node, mine) ? Optional<Edit>{} : Optional<Edit>{edit};
                case EditKind::Move: {
                    if (node == root) {
                        return {};
                    }
                    // A node on the way to one of the other side changes its place in its list only
                    pugi::xml_node parent = Holds(node, mine) ? node.parent().parent() : nodes[random.Below(nodes.size())];
                    for (pugi::xml_node up = parent; up && up != root; up = up.parent().parent()) {
                        if (up == node) {
                            return {};
                        }
                    }
                    drawBefore(parent);
                    return edit;
                }
                case EditKind::Comment:
                    return node == root ? Optional<Edit>{} : Optional<Edit>{edit};
            }
            return {};
        }

        /// @p node as text with its attributes by name and without comments and empty lists
        void Canonical(pugi::xml_node node, String& out) {
            Vector<String> attributes;
            for (const pugi::xml_attribute attribute : node.attributes()) {
                attributes.push_back(Format(" {}=\"{}\"", attribute.name(), attribute.value()));
            }
            eastl::sort(attributes.begin(), attributes.end());
            out += Format("<{}", node.name());
            for (const String& attribute : attributes) {
                out += attribute;
            }
            out += ">";
            for (const pugi::xml_node child : node.children()) {
                const bool emptyList = child.first_child().empty() && (StringView(child.name()) == "children" || StringView(child.name()) == "components");
                if (child.type() == pugi::node_element && !emptyList) {
                    Canonical(child, out);
                }
            }
            out += "</>";
        }

        String Canonical(pugi::xml_node node) {
            String out;
            Canonical(node, out);
            return out;
        }

        void StripComments(pugi::xml_node node) {
            for (pugi::xml_node child = node.first_child(); child;) {
                const pugi::xml_node next = child.next_sibling();
                if (child.type() == pugi::node_comment) {
                    node.remove_child(child);
                } else {
                    StripComments(child);
                }
                child = next;
            }
        }

        /// The cases of the property that the seeds reached
        struct Tally {
            size_t removedBeforeEdited = 0;   ///< theirs removes a sibling ahead of a child that mine edits
            size_t insertedBeforeEdited = 0;  ///< and inserts one there
            size_t deepUnderChanged = 0;      ///< an edit of mine two levels or more below a node theirs changed
            size_t merges = 0;                ///< both sides changed something, so the merge was three-way
        };

        bool IsAheadOfAny(pugi::xml_node node, const Vector<pugi::xml_node>& edited) {
            return eastl::any_of(edited.begin(), edited.end(), [node](pugi::xml_node later) {
                for (pugi::xml_node next = node.next_sibling("node"); next; next = next.next_sibling("node")) {
                    if (next == later) {
                        return true;
                    }
                }
                return false;
            });
        }

        void RunSeed(uint64_t seed, Tally& tally) {
            SeededSequence random(seed);
            pugi::xml_document base;
            uint32_t marker = 1;
            const pugi::xml_node baseRoot = base.append_child("node");
            AddNodeContent(baseRoot, marker, random);
            Grow(baseRoot, 0, marker, random);

            // The form: what one writer has loaded and edited. Its added, removed and moved children are left out: the merge pairs them by place (node-file-merge-pairs)
            pugi::xml_document form;
            form.reset(base);
            Vector<uint32_t> mine;
            const size_t mineEdits = 1 + random.Below(kMineEdits);
            for (size_t i = 0; i < mineEdits; ++i) {
                const Vector<pugi::xml_node> nodes = Nodes(form.document_element());
                Edit edit;
                edit.kind = static_cast<EditKind>(random.Below(static_cast<size_t>(EditKind::Rename)));
                edit.node = MarkerOf(nodes[random.Below(nodes.size())]);
                edit.value = ++marker;
                Make(form.document_element(), edit);
                mine.push_back(edit.node);
            }

            // The file: what another writer has made of the same base
            pugi::xml_document file;
            file.reset(base);
            pugi::xml_document expected;
            expected.reset(form);
            Vector<uint32_t> changed;
            const size_t theirEdits = 1 + random.Below(kTheirEdits);
            for (size_t i = 0; i < theirEdits; ++i) {
                const Optional<Edit> edit = DrawTheirs(file.document_element(), mine, marker, random);
                if (!edit) {
                    continue;
                }
                SCOPED_TRACE(Format("theirs {}: {} of n{} under n{} before n{}", i, EnumUtils<EditKind>::ToString(edit->kind), edit->node, edit->parent, edit->before).c_str());
                Vector<pugi::xml_node> edited;
                for (const uint32_t each : mine) {
                    edited.push_back(Find(file.document_element(), each));
                }
                if (edit->kind == EditKind::Remove && IsAheadOfAny(Find(file.document_element(), edit->node), edited)) {
                    ++tally.removedBeforeEdited;
                }
                Make(file.document_element(), *edit);
                Make(expected.document_element(), *edit);
                if (edit->kind == EditKind::Insert && IsAheadOfAny(Find(file.document_element(), edit->value), edited)) {
                    ++tally.insertedBeforeEdited;
                }
                if (edit->kind == EditKind::NodeField || edit->kind == EditKind::ComponentField || edit->kind == EditKind::AddComponent) {
                    changed.push_back(edit->node);
                }
            }
            for (const uint32_t each : mine) {
                pugi::xml_node up = Find(file.document_element(), each);
                for (size_t depth = DepthOf(up, file.document_element()); depth >= 2; --depth) {
                    if (eastl::find(changed.begin(), changed.end(), MarkerOf(up.parent().parent().parent().parent())) != changed.end()) {
                        ++tally.deepUnderChanged;
                        break;
                    }
                    up = up.parent().parent();
                }
            }
            tally.merges += Canonical(file.document_element()) != Canonical(base.document_element()) ? 1 : 0;

            SCOPED_TRACE(Format("base {}\nform {}\nfile {}", XmlText(base.document_element()), XmlText(form.document_element()), XmlText(file.document_element())).c_str());
            PatchNodeElement(file.document_element(), form.document_element(), base.document_element(), [](pugi::xml_node fileNode, pugi::xml_node out) {
                StripComments(out.append_copy(fileNode));
                return true;
            });

            EXPECT_EQ(Canonical(file.document_element()), Canonical(expected.document_element()));
            Vector<uint32_t> markers;
            for (const pugi::xml_node node : Nodes(file.document_element())) {
                markers.push_back(MarkerOf(node));
            }
            eastl::sort(markers.begin(), markers.end());
            EXPECT_EQ(eastl::adjacent_find(markers.begin(), markers.end()), markers.end()) << "a node is there twice";
            EXPECT_EQ(markers.size(), Nodes(expected.document_element()).size());
        }

    }  // namespace

    TEST(NodeFileMergePropertyTest, EditsOfDifferentNodesAreBothInTheMergedFile) {
        Tally tally;
        for (uint64_t seed = 1; seed <= kSeeds && !::testing::Test::HasFailure(); ++seed) {
            SCOPED_TRACE(Format("seed {}", seed).c_str());
            RunSeed(seed, tally);
        }
        EXPECT_GT(tally.removedBeforeEdited, 0u);
        EXPECT_GT(tally.insertedBeforeEdited, 0u);
        EXPECT_GT(tally.deepUnderChanged, 0u);
        EXPECT_GT(tally.merges, kSeeds / 2);
    }

}  // namespace BECore::Tests
