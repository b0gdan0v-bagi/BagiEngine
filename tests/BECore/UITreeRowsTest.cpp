#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UITreeRows.h>
#include <BECore/UI/UITreeVariables.h>
#include <BECore/UI/UIVars.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        PoolString Key(StringView text) {
            return PoolString::Intern(text);
        }

        /// A tree written by hand, which counts what it is asked
        class MapSource : public UITreeSource {
        public:
            HashMap<PoolString, Vector<PoolString>> nodes;  ///< the children of a node; the empty key is the root
            mutable HashMap<PoolString, uint32_t> listed;   ///< how often the children of a node were asked for
            uint64_t version = 1;

            void Set(StringView node, std::initializer_list<const char*> children) {
                Vector<PoolString>& list = nodes[Key(node)];
                list.clear();
                for (const char* child : children) {
                    list.push_back(Key(StringView(child)));
                }
                ++version;
            }
            [[nodiscard]] uint32_t Listed(StringView node) const {
                const auto found = listed.find(Key(node));
                return found == listed.end() ? 0 : found->second;
            }

            [[nodiscard]] uint32_t GetChildCount(PoolString node) const override {
                ++listed[node];
                const auto found = nodes.find(node);
                return found == nodes.end() ? 0 : static_cast<uint32_t>(found->second.size());
            }
            [[nodiscard]] PoolString GetChild(PoolString node, uint32_t index) const override {
                return nodes.find(node)->second[index];
            }
            [[nodiscard]] bool HasChildren(PoolString node) const override {
                const auto found = nodes.find(node);
                return found != nodes.end() && !found->second.empty();
            }
            [[nodiscard]] PoolString GetParent(PoolString node) const override {
                for (const auto& [parent, children] : nodes) {
                    for (const PoolString child : children) {
                        if (child == node) {
                            return parent;
                        }
                    }
                }
                return {};
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return version;
            }
            void BindItem(PoolString /*node*/, UIElement& /*row*/) override {}
        };

        /// Every node has one child that was never seen before
        class EndlessSource : public UITreeSource {
        public:
            [[nodiscard]] uint32_t GetChildCount(PoolString /*node*/) const override {
                return 1;
            }
            [[nodiscard]] PoolString GetChild(PoolString node, uint32_t /*index*/) const override {
                const String key = Format("{}x", node.ToStringView());
                return PoolString::Intern(StringView(key));
            }
            [[nodiscard]] bool HasChildren(PoolString /*node*/) const override {
                return true;
            }
            [[nodiscard]] PoolString GetParent(PoolString /*node*/) const override {
                return "x"_intern;  // of itself too
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return 0;
            }
            void BindItem(PoolString /*node*/, UIElement& /*row*/) override {}
        };

        /// `+` expanded, `-` collapsed with children, none for a leaf; one `.` per level
        String Describe(const UITreeRows& rows) {
            String text;
            for (const UITreeRow& row : rows.GetRows()) {
                for (uint32_t i = 0; i < row.depth; ++i) {
                    text += '.';
                }
                if (row.hasChildren) {
                    text += row.expanded ? '+' : '-';
                }
                text.append(row.key.CStr());
                text += ' ';
            }
            return text;
        }

        IntrusivePtr<MapSource> MakeSample() {
            auto source = New<MapSource>();
            source->Set("", {"a", "b"});
            source->Set("a", {"a1", "a2"});
            source->Set("a1", {"a11"});
            source->Set("b", {"b1"});
            return source;
        }

    }  // namespace

    class UITreeRowsTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
        void SetUp() override {
            CoreManager::GetUIVars().Clear();
        }
        void TearDown() override {
            CoreManager::GetUIVars().Clear();
        }
    };

    TEST_F(UITreeRowsTest, ChildrenAreAskedWhenANodeIsFirstExpandedAndKept) {
        const auto source = MakeSample();
        UITreeRows rows;
        rows.SetSource(source);
        ASSERT_TRUE(rows.Update());
        EXPECT_EQ(Describe(rows), "-a -b ");
        EXPECT_EQ(source->Listed(""), 1u);
        EXPECT_EQ(source->Listed("a"), 0u);

        EXPECT_TRUE(rows.SetExpanded("a"_intern, true));
        EXPECT_FALSE(rows.SetExpanded("a"_intern, true));
        ASSERT_TRUE(rows.Update());
        EXPECT_EQ(Describe(rows), "+a .-a1 .a2 -b ");
        rows.SetExpanded("a1"_intern, true);
        rows.Update();
        EXPECT_EQ(Describe(rows), "+a .+a1 ..a11 .a2 -b ");
        EXPECT_FALSE(rows.Update());

        rows.SetExpanded("a"_intern, false);
        rows.Update();
        EXPECT_EQ(Describe(rows), "-a -b ");
        EXPECT_TRUE(rows.IsExpanded("a1"_intern));
        rows.SetExpanded("a"_intern, true);
        rows.Update();
        EXPECT_EQ(Describe(rows), "+a .+a1 ..a11 .a2 -b ");

        EXPECT_EQ(source->Listed(""), 1u);
        EXPECT_EQ(source->Listed("a"), 1u);
        EXPECT_EQ(source->Listed("a1"), 1u);
        EXPECT_EQ(source->Listed("b"), 0u);
        EXPECT_EQ(rows.FindRow("a2"_intern), Optional<uint32_t>(3u));
        rows.SetExpanded("a"_intern, false);
        rows.Update();
        EXPECT_FALSE(rows.FindRow("a2"_intern));
    }

    TEST_F(UITreeRowsTest, AnExpandedNodeStaysByItsKeyWhereverTheDataPutsIt) {
        const auto source = MakeSample();
        UITreeRows rows;
        rows.SetSource(source);
        rows.SetExpanded("a"_intern, true);
        rows.SetExpanded("a1"_intern, true);
        rows.Update();

        // a1 moves below b, a is left with a leaf
        source->Set("a", {"a2"});
        source->Set("b", {"b1", "a1"});
        rows.SetExpanded("b"_intern, true);
        ASSERT_TRUE(rows.Update());
        EXPECT_EQ(Describe(rows), "+a .a2 +b .b1 .+a1 ..a11 ");

        source->Set("", {"b"});
        ASSERT_TRUE(rows.Update());
        EXPECT_EQ(Describe(rows), "+b .b1 .+a1 ..a11 ");
        EXPECT_FALSE(rows.FindRow("a"_intern));

        source->Set("", {"a", "b"});
        ASSERT_TRUE(rows.Update());
        EXPECT_EQ(Describe(rows), "+a .a2 +b .b1 .+a1 ..a11 ") << "a comes back expanded";
    }

    TEST_F(UITreeRowsTest, ALevelThatChangedDeepBelowMakesTheRowsAgain) {
        const auto source = MakeSample();
        UITreeRows rows;
        rows.SetSource(source);
        rows.SetExpanded("a"_intern, true);
        rows.SetExpanded("a1"_intern, true);
        rows.Update();

        source->Set("a1", {"a11", "a12"});
        ASSERT_TRUE(rows.Update());
        EXPECT_EQ(Describe(rows), "+a .+a1 ..a11 ..a12 .a2 -b ");

        // A leaf that gets children is another level of its parent
        source->Set("a2", {"a21"});
        ASSERT_TRUE(rows.Update());
        EXPECT_EQ(Describe(rows), "+a .+a1 ..a11 ..a12 .-a2 -b ");

        // A collapsed node is asked when it is expanded again
        source->Set("b", {"b2"});
        EXPECT_FALSE(rows.Update());
        rows.SetExpanded("b"_intern, true);
        rows.Update();
        EXPECT_EQ(Describe(rows), "+a .+a1 ..a11 ..a12 .-a2 +b .b2 ");
    }

    TEST_F(UITreeRowsTest, AVersionThatChangesNothingAndANodeExpandedAgainAllocateNothing) {
        const auto source = MakeSample();
        UITreeRows rows;
        rows.SetSource(source);
        rows.SetExpanded("a"_intern, true);
        rows.SetExpanded("a1"_intern, true);
        rows.Update();
        rows.SetExpanded("a"_intern, false);
        rows.Update();
        rows.SetExpanded("a"_intern, true);
        rows.Update();
        ++source->version;
        rows.Update();  // the counter of the source has its entries now

        bool rebuilt = true;
        bool collapsed = false;
        bool expanded = false;
        ExpectNoAllocations([&] {
            ++source->version;
            rebuilt = rows.Update();
            rows.SetExpanded("a"_intern, false);
            collapsed = rows.Update();
            rows.SetExpanded("a"_intern, true);
            expanded = rows.Update();
        });
        EXPECT_FALSE(rebuilt);
        EXPECT_TRUE(collapsed);
        EXPECT_TRUE(expanded);
    }

    TEST_F(UITreeRowsTest, AnotherSourceIsAskedAgainAndTheFlagsStay) {
        UITreeRows rows;
        rows.SetExpanded("a"_intern, true);
        rows.SetSource(MakeSample());
        rows.Update();
        EXPECT_EQ(Describe(rows), "+a .-a1 .a2 -b ");

        auto other = New<MapSource>();
        other->Set("", {"a"});
        other->Set("a", {"z"});
        other->version = 1;
        rows.SetSource(other);
        ASSERT_TRUE(rows.Update());
        EXPECT_EQ(Describe(rows), "+a .z ");

        rows.SetSource({});
        ASSERT_TRUE(rows.Update());
        EXPECT_TRUE(rows.GetRows().empty());
        EXPECT_FALSE(rows.FindRow("a"_intern));
    }

    TEST_F(UITreeRowsTest, ANodeThatIsItsOwnDescendantAndAnEmptyOrRepeatedKeyAreLeftOut) {
        auto source = New<MapSource>();
        source->Set("", {"a", "", "a", "b"});
        source->Set("a", {"a", "c", "b"});
        source->Set("c", {"a"});
        UITreeRows rows;
        rows.SetSource(source);
        rows.SetExpanded("a"_intern, true);
        rows.SetExpanded("c"_intern, true);
        rows.Update();
        EXPECT_EQ(Describe(rows), "+a .+c .b ");
        ++source->version;
        EXPECT_FALSE(rows.Update());
    }

    TEST_F(UITreeRowsTest, AnEndlessTreeEndsAtTheDepthBoundAndSoDoesACycleOfParents) {
        UITreeRows rows;
        rows.SetSource(New<EndlessSource>());
        String key;
        for (uint32_t i = 0; i < UITreeRows::kMaxDepth + 4; ++i) {
            key += 'x';
            rows.SetExpanded(PoolString::Intern(StringView(key)), true);
        }
        rows.Update();

        ASSERT_EQ(rows.GetRows().size(), UITreeRows::kMaxDepth);
        EXPECT_EQ(rows.GetRows().back().depth, UITreeRows::kMaxDepth - 1);
        EXPECT_FALSE(rows.GetRows().back().hasChildren);
        rows.ExpandAncestors("xx"_intern);  // returns: the walk over the parents is bounded
        EXPECT_TRUE(rows.IsExpanded("x"_intern));
    }

    TEST_F(UITreeRowsTest, TheAncestorsOfADeepNodeAreExpanded) {
        const auto source = MakeSample();
        UITreeRows rows;
        rows.SetSource(source);
        rows.ExpandAncestors("a11"_intern);
        rows.Update();
        EXPECT_EQ(Describe(rows), "+a .+a1 ..a11 .a2 -b ");
        EXPECT_FALSE(rows.IsExpanded("a11"_intern));
    }

    TEST_F(UITreeRowsTest, TenThousandNodesAreTenThousandRowsAndNoMoreThanTheBound) {
        auto source = New<MapSource>();
        for (uint32_t group = 0; group < 100; ++group) {
            const String name = Format("g{}", group);
            const PoolString key = PoolString::Intern(StringView(name));
            source->nodes[{}].push_back(key);
            for (uint32_t i = 0; i < 99; ++i) {
                const String leaf = Format("g{}.{}", group, i);
                source->nodes[key].push_back(PoolString::Intern(StringView(leaf)));
            }
        }
        UITreeRows rows;
        rows.SetSource(source);
        for (const PoolString group : source->nodes[{}]) {
            rows.SetExpanded(group, true);
        }
        rows.Update();
        EXPECT_EQ(rows.GetRows().size(), 10000u);
        EXPECT_EQ(rows.FindRow("g99.98"_intern), Optional<uint32_t>(9999u));

        class Wide : public MapSource {
        public:
            [[nodiscard]] uint32_t GetChildCount(PoolString /*node*/) const override {
                return ~0u;
            }
            [[nodiscard]] PoolString GetChild(PoolString /*node*/, uint32_t index) const override {
                const String key = Format("wide{}", index);
                return PoolString::Intern(StringView(key));
            }
        };
        rows.SetSource(New<Wide>());
        rows.Update();
        EXPECT_EQ(rows.GetRows().size(), UITreeRows::kMaxRows);
    }

    TEST_F(UITreeRowsTest, VariablesGiveEveryNodeItsIndexPathForAKey) {
        UIVars& variables = CoreManager::GetUIVars();
        variables.Set("treeVars"_intern, 2);
        variables.Set("treeVars.1"_intern, 2);
        variables.Set("treeVars.1.0"_intern, 1);
        const auto source = New<UITreeVariables>("treeVars"_intern);
        UITreeRows rows;
        rows.SetSource(source);
        rows.SetExpanded("1"_intern, true);
        rows.SetExpanded("1.0"_intern, true);
        rows.Update();
        EXPECT_EQ(Describe(rows), "0 +1 .+1.0 ..1.0.0 .1.1 ");
        EXPECT_EQ(source->GetParent("1.0.0"_intern), "1.0"_intern);
        EXPECT_EQ(source->GetParent("1"_intern), PoolString{});

        variables.Set("unrelated"_intern, 1);
        EXPECT_FALSE(rows.Update());
        variables.Set("treeVars.1.0"_intern, 0);
        ASSERT_TRUE(rows.Update());
        EXPECT_EQ(Describe(rows), "0 +1 .1.0 .1.1 ");

        EXPECT_FALSE(PoolString::Find(StringView{"treeVars.1.1"})) << "a count nobody set is looked up, not interned";
    }

    TEST_F(UITreeRowsTest, VariablesFindTheKeyOfANodeNobodyListedAndInternNothingElse) {
        CoreManager::GetUIVars().Set("treeKeys"_intern, 3);
        CoreManager::GetUIVars().Set("treeKeys.2"_intern, 9000);
        const auto source = New<UITreeVariables>("treeKeys"_intern);

        const Optional<PoolString> deep = source->FindKey("2.8765");
        ASSERT_TRUE(deep.has_value());
        EXPECT_EQ(deep->ToStringView(), "2.8765");

        for (const char* text : {"", "3", "2.", ".2", "2..1", "02", "2.x", "2.0.0", "0.0"}) {
            EXPECT_FALSE(source->FindKey(text).has_value()) << text;
        }
        EXPECT_FALSE(source->FindKey("2.9876543").has_value());
        EXPECT_FALSE(PoolString::Find(StringView("2.9876543")).has_value());
    }

    TEST_F(UITreeRowsTest, ACountThatIsNoWholeNumberOfOneOrMoreIsNoChildren) {
        UIVars& variables = CoreManager::GetUIVars();
        const auto source = New<UITreeVariables>("treeHostile"_intern);
        for (const char* text : {"", "-3", "0.5", "2.5", "nan", "inf", "three", "1e400"}) {
            variables.Set("treeHostile"_intern, StringView(text));
            EXPECT_EQ(source->GetChildCount({}), 0u) << text;
        }
        variables.Set("treeHostile"_intern, StringView("1e12"));
        EXPECT_EQ(source->GetChildCount({}), UITreeRows::kMaxRows);
        EXPECT_EQ(New<UITreeVariables>(PoolString{})->GetChildCount({}), 0u);
    }

}  // namespace BECore::Tests
