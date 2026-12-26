// Node references (Scene/CLAUDE.md, "Object references"): the scopes of an id, the lookup after a change of the tree, and the text made for a target.

#include "SceneReferencesTest.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneReferences.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Generated/SceneReferencesTest.gen.hpp>
#include <gtest/gtest.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    namespace {

        class SceneReferencesTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _scene = New<Scene>();
                _scene->Initialize();
            }

            SceneNode& Make(StringView name, SceneNode* parent = nullptr, StringView refId = {}) {
                const IntrusivePtr<SceneNode> node = _scene->CreateNode(PoolString::Intern(name), parent);
                node->SetRefId(PoolString::Intern(refId));
                return *node;
            }

            /// A node as the expansion of a `<node ref>` leaves it: a scope of its own
            SceneNode& MakeInstance(StringView name, SceneNode* parent = nullptr, StringView instanceId = {}, StringView refId = {}) {
                SceneNode& node = Make(name, parent, refId);
                node.SetSourceRef("nodes/SrThing"_intern);
                node.SetInstanceId(PoolString::Intern(instanceId));
                return node;
            }

            static SceneNode* Find(const SceneNode& from, StringView text) {
                return FindReferencedNode(from, text);
            }

            static SrLinkComponent& AddLink(SceneNode& node) {
                node.AddComponent(New<SrLinkComponent>());
                return *node.GetComponent<SrLinkComponent>();
            }

            IntrusivePtr<Scene> _scene;
        };

        TEST_F(SceneReferencesTest, ANodeIsFoundWhetherItStandsBeforeOrAfterTheOwner) {
            SceneNode& before = Make("Before", nullptr, "a");
            SceneNode& owner = Make("Owner");
            SceneNode& after = Make("After", &Make("Group"), "c");

            EXPECT_EQ(Find(owner, "a"), &before);
            EXPECT_EQ(Find(owner, "c"), &after);
            EXPECT_EQ(Find(owner, "none"), nullptr);
            EXPECT_EQ(Find(owner, ""), nullptr);
            EXPECT_EQ(Find(owner, "a/"), nullptr);
        }

        TEST_F(SceneReferencesTest, AnIdInsideAnInstanceShadowsTheSameIdOutside) {
            SceneNode& outer = Make("Outer", nullptr, "x");
            SceneNode& instance = MakeInstance("Instance", nullptr, "i");
            SceneNode& inner = Make("Inner", &instance, "x");
            SceneNode& owner = Make("Owner", &instance);

            EXPECT_EQ(Find(owner, "x"), &inner);
            EXPECT_EQ(Find(Make("Outside"), "x"), &outer);
        }

        TEST_F(SceneReferencesTest, AnInstanceIsNamedByItsInstanceIdOutsideAndByItsRefIdInside) {
            SceneNode& instance = MakeInstance("Instance", nullptr, "i", "root");
            SceneNode& inner = Make("Inner", &instance, "n");
            SceneNode& insider = Make("Insider", &instance);
            const SceneNode& outsider = Make("Outside");

            EXPECT_EQ(Find(outsider, "i"), &instance);
            EXPECT_EQ(Find(outsider, "i/n"), &inner);
            EXPECT_EQ(Find(outsider, "n"), nullptr);
            EXPECT_EQ(Find(outsider, "root"), nullptr);
            EXPECT_EQ(Find(insider, "root"), &instance);
            EXPECT_EQ(Find(insider, "n"), &inner);
            EXPECT_EQ(Find(instance, "n"), &inner);
            EXPECT_EQ(Find(insider, "i"), &instance) << "an id the node file lacks is looked up outward";
        }

        TEST_F(SceneReferencesTest, TwoInstancesOfOneFileKeepTheirOwnNodes) {
            SceneNode& first = MakeInstance("First", nullptr, "p");
            SceneNode& second = MakeInstance("Second", nullptr, "q");
            SceneNode& inFirst = Make("N", &first, "n");
            SceneNode& inSecond = Make("N", &second, "n");
            const SceneNode& outsider = Make("Outside");

            EXPECT_EQ(Find(outsider, "p/n"), &inFirst);
            EXPECT_EQ(Find(outsider, "q/n"), &inSecond);
            EXPECT_EQ(Find(inSecond, "n"), &inSecond);
            EXPECT_EQ(Find(inFirst, "q/n"), &inSecond);
        }

        TEST_F(SceneReferencesTest, APathStopsAtAPlainNodeAndTheNearestScopeIsNotLeftForAnOuterOne) {
            SceneNode& plain = Make("Plain", nullptr, "p");
            Make("Below", &plain, "b");
            SceneNode& outerInstance = MakeInstance("Outer", nullptr, "i");
            Make("Deep", &outerInstance, "n");
            SceneNode& nested = MakeInstance("Nested", &outerInstance);
            SceneNode& shadow = MakeInstance("Shadow", &nested, "i");

            EXPECT_EQ(Find(shadow, "p/b"), nullptr);
            EXPECT_EQ(Find(nested, "i"), &shadow);
            EXPECT_EQ(Find(nested, "i/n"), nullptr) << "the outer `i` has `n`, but the nearer one won";
        }

        TEST_F(SceneReferencesTest, AComponentReferenceAnswersTheComponentOfTheNamedNode) {
            SceneNode& target = Make("Target", nullptr, "t");
            SrLinkComponent& wanted = AddLink(target);
            SceneNode& bare = Make("Bare", nullptr, "bare");
            SceneNode& owner = Make("Owner", nullptr, "me");
            SrLinkComponent& link = AddLink(owner);
            link.target.SetText("t"_intern);

            EXPECT_EQ(link.target.Get(owner), &target);
            link.link.SetText("t"_intern);
            EXPECT_EQ(link.link.Get(owner), &wanted);
            link.link.SetText("bare"_intern);
            EXPECT_EQ(link.link.Get(owner), nullptr);
            EXPECT_EQ(Find(owner, "bare"), &bare);
            link.link.SetText("me"_intern);
            EXPECT_EQ(link.link.Get(owner), &link);
        }

        TEST_F(SceneReferencesTest, ALookupSeesTheTreeAsItChanges) {
            SceneNode& owner = Make("Owner");
            SceneNode& group = Make("Group");
            SceneNode& target = Make("Target", &group, "t");
            ASSERT_EQ(Find(owner, "t"), &target);

            SceneNode& instance = MakeInstance("Instance", nullptr, "i");
            ASSERT_TRUE(_scene->MoveNode(group, &instance));
            EXPECT_EQ(Find(owner, "t"), nullptr);
            EXPECT_EQ(Find(owner, "i/t"), &target);

            instance.SetInstanceId("j"_intern);
            EXPECT_EQ(Find(owner, "j/t"), &target);

            const IntrusivePtr<SceneNode> spawned = New<SceneNode>();
            spawned->SetRefId("s"_intern);
            EXPECT_EQ(Find(owner, "s"), nullptr);
            ASSERT_TRUE(_scene->InsertNode(spawned));
            EXPECT_EQ(Find(owner, "s"), spawned.Get());

            _scene->GetRootNode().RemoveChild(spawned.Get());
            EXPECT_EQ(Find(owner, "s"), nullptr);
        }

        TEST_F(SceneReferencesTest, AnAttachedNodeThatTakesAnIdAheadOfItsOwnerIsTheOneFound) {
            const SceneNode& owner = Make("Owner");
            Make("First", nullptr, "x");
            ASSERT_NE(Find(owner, "x"), nullptr);

            const IntrusivePtr<SceneNode> ahead = New<SceneNode>();
            ahead->SetRefId("x"_intern);
            ASSERT_TRUE(_scene->InsertNode(ahead, nullptr, 0));
            EXPECT_EQ(Find(owner, "x"), ahead.Get());
        }

        TEST_F(SceneReferencesTest, CopiesTakeFreeNumbersInOrderAndAFreedOneAgain) {
            const SceneNode& owner = Make("Owner");
            const SceneNode& source = Make("Source", nullptr, "enemy");
            Vector<IntrusivePtr<SceneNode>> copies;
            const auto copy = [&] {
                copies.push_back(_scene->CopyNode(source, _scene->GetRootNode()));
                return Require(copies.back()).GetRefId();
            };
            for (int number = 2; number <= 5; ++number) {
                const PoolString id = copy();
                EXPECT_EQ(id, PoolString::Intern(Format("enemy-{}", number)));
                EXPECT_EQ(Find(owner, id.ToStringView()), copies.back().Get());
            }

            _scene->GetRootNode().RemoveChild(copies[1].Get());
            EXPECT_EQ(copy(), "enemy-3"_intern);
            EXPECT_EQ(copy(), "enemy-6"_intern);
        }

        TEST_F(SceneReferencesTest, ARemovedTargetIsNullAndItsOwnSubtreeStillResolves) {
            const SceneNode& owner = Make("Owner");
            SceneNode& group = Make("Group");
            SceneNode& target = Make("Target", &group, "t");
            SceneNode& neighbour = Make("Neighbour", &group);
            ASSERT_EQ(Find(owner, "t"), &target);

            const IntrusivePtr<SceneNode> held(&group);
            _scene->GetRootNode().RemoveChild(&group);
            EXPECT_EQ(Find(owner, "t"), nullptr);
            EXPECT_EQ(Find(neighbour, "t"), &target);
        }

        TEST_F(SceneReferencesTest, ATreeInNoSceneIsWalkedFromItsTop) {
            pugi::xml_document document;
            ASSERT_TRUE(document.load_string(R"(<node name="Top" refId="top"><components><component type="SrLinkComponent" target="deep" link="top"/></components>
                <children><node name="Group"><children><node name="Deep" refId="deep"/></children></node></children></node>)"));
            const IntrusivePtr<SceneNode> top = DeserializeNode(document.document_element(), "detached");
            top->LinkParents();
            const SrLinkComponent& link = *top->GetComponent<SrLinkComponent>();

            SceneNode* const deep = link.target.Get(*top);
            ASSERT_NE(deep, nullptr);
            EXPECT_EQ(deep->GetName(), "Deep"_intern);
            EXPECT_EQ(link.link.Get(*deep), &link);
        }

        TEST_F(SceneReferencesTest, TheTextMadeForATargetResolvesBackToIt) {
            SceneNode& owner = Make("Owner");
            SceneNode& plain = Make("Plain");
            SceneNode& instance = MakeInstance("Instance");
            SceneNode& inner = Make("Inner", &instance);

            const Optional<PoolString> toPlain = MakeReferenceText(owner, plain);
            ASSERT_TRUE(toPlain);
            EXPECT_EQ(*toPlain, plain.GetRefId());
            EXPECT_EQ(plain.GetRefId().ToStringView().size(), 8u);
            EXPECT_EQ(MakeReferenceText(owner, plain), toPlain) << "a node keeps the id it has";

            const Optional<PoolString> toInner = MakeReferenceText(owner, inner);
            ASSERT_TRUE(toInner);
            EXPECT_EQ(Find(owner, toInner->ToStringView()), &inner);
            EXPECT_FALSE(instance.GetInstanceId().Empty());
            EXPECT_TRUE(instance.GetRefId().Empty()) << "from outside an instance is named by its instanceId alone";

            const Optional<PoolString> toSelf = MakeReferenceText(inner, instance);
            ASSERT_TRUE(toSelf);
            EXPECT_EQ(*toSelf, instance.GetInstanceId()) << "a root with no refId is given none";
            EXPECT_TRUE(instance.GetRefId().Empty());
            EXPECT_EQ(Find(inner, toSelf->ToStringView()), &instance);

            instance.SetRefId("root"_intern);
            EXPECT_EQ(MakeReferenceText(inner, instance), "root"_intern) << "from inside, the id its node file knows";
        }

        TEST_F(SceneReferencesTest, NoTextIsMadeForATargetThatNoneReaches) {
            SceneNode& instance = MakeInstance("Instance");
            SceneNode& insider = Make("Insider", &instance);
            SceneNode& outer = Make("Outer", nullptr, "x");
            Make("Shadow", &instance, "x");

            EXPECT_FALSE(MakeReferenceText(insider, outer)) << "the id inside the instance wins";
            EXPECT_FALSE(MakeReferenceText(outer, _scene->GetRootNode()));
            const IntrusivePtr<SceneNode> detached = New<SceneNode>();
            EXPECT_FALSE(MakeReferenceText(outer, *detached));
            EXPECT_TRUE(detached->GetRefId().Empty());
            EXPECT_TRUE(_scene->GetRootNode().GetRefId().Empty());
        }

        TEST_F(SceneReferencesTest, ALookupInATreeThatDoesNotChangeAllocatesNothing) {
            SceneNode& instance = MakeInstance("Instance", nullptr, "i");
            SceneNode& target = Make("Target", &instance, "t");
            const SceneNode& owner = Make("Owner");
            ASSERT_EQ(Find(owner, "i/t"), &target);

            ExpectNoAllocations([&] { EXPECT_EQ(Find(owner, "i/t"), &target); });
            Make("Spawned");
            ExpectNoAllocations([&] { EXPECT_EQ(Find(owner, "i/t"), &target); });
        }

    }  // namespace

}  // namespace BECore::Tests
