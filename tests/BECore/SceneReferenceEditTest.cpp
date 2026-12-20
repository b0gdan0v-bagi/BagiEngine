// A reference made through the scene history (SceneEditHistory::MakeReference): the ids it gives and the field change are one step.

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/Scene.h>
#include <BECore/SceneReferencesTest.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class SceneReferenceEditTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _scene = New<Scene>();
                _scene->Initialize();
                _owner = &Make("Owner");
                _owner->AddComponent(New<SrLinkComponent>());
                _history.Bind(*_scene);
            }

            SceneNode& Make(StringView name, SceneNode* parent = nullptr) {
                const IntrusivePtr<SceneNode> node = _scene->CreateNode(PoolString::Intern(name), parent);
                node->SetGenerated(false);
                return *node;
            }

            /// A node as the expansion of a `<node ref>` leaves it: a scope of its own
            SceneNode& MakeInstance(StringView name) {
                SceneNode& node = Make(name);
                node.SetSourceRef("nodes/SrThing"_intern);
                return node;
            }

            SrLinkComponent& Link() {
                return Require(_owner->GetComponent<SrLinkComponent>());
            }

            /// Points `target` of the owner at @p target as an editor does; false when the history refused the pick or recorded nothing
            bool Pick(SceneNode& target) {
                IComponent* const components[] = {&Link()};
                _history.BeginEdit(*_scene, _capture, components);
                const Optional<PoolString> text = _history.MakeReference(*_scene, _capture, *_owner, target);
                if (text) {
                    Link().target.SetText(*text);
                }
                const bool recorded = _history.CommitEdit(*_scene, _capture, "Pick");
                return text && recorded;
            }

            SceneNode* Target() {
                return Link().target.Get(*_owner);
            }

            IntrusivePtr<Scene> _scene;
            SceneNode* _owner = nullptr;
            SceneEditHistory _history;
            SceneEditCapture _capture;
        };

        TEST_F(SceneReferenceEditTest, TheIdATargetLacksAndTheFieldAreOneStep) {
            SceneNode& target = Make("Target");

            ASSERT_TRUE(Pick(target));
            const PoolString id = target.GetRefId();
            EXPECT_FALSE(id.Empty());
            EXPECT_EQ(Link().target.GetText(), id);
            EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);

            ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
            EXPECT_TRUE(Link().target.IsEmpty());
            EXPECT_TRUE(target.GetRefId().Empty());
            EXPECT_FALSE(_history.IsDirty());

            ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
            EXPECT_EQ(target.GetRefId(), id);
            EXPECT_EQ(Target(), &target);
        }

        TEST_F(SceneReferenceEditTest, ATargetThatHasAnIdKeepsItOverAnUndo) {
            SceneNode& target = Make("Target");
            target.SetRefId("t"_intern);

            ASSERT_TRUE(Pick(target));
            EXPECT_EQ(Link().target.GetText(), "t"_intern);
            ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
            EXPECT_TRUE(Link().target.IsEmpty());
            EXPECT_EQ(target.GetRefId(), "t"_intern);
        }

        TEST_F(SceneReferenceEditTest, TheIdsOnTheWayIntoAnInstanceAreInTheStep) {
            SceneNode& instance = MakeInstance("Instance");
            SceneNode& inner = Make("Inner", &instance);

            ASSERT_TRUE(Pick(inner));
            EXPECT_FALSE(instance.GetInstanceId().Empty());
            EXPECT_EQ(Target(), &inner);
            EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);

            ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
            EXPECT_TRUE(instance.GetInstanceId().Empty());
            EXPECT_TRUE(inner.GetRefId().Empty());
            ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
            EXPECT_EQ(Target(), &inner);
        }

        TEST_F(SceneReferenceEditTest, ARemovedTargetIsFoundAgainAfterTheUndoOfItsRemoval) {
            SceneNode& target = Make("Target");
            ASSERT_TRUE(Pick(target));

            ASSERT_TRUE(_history.RemoveNode(*_scene, target));
            EXPECT_EQ(Target(), nullptr);
            ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
            ASSERT_NE(Target(), nullptr);
            EXPECT_EQ(Target()->GetName(), "Target"_intern);
        }

        TEST_F(SceneReferenceEditTest, ALockedOrUnsavedTargetIsRefusedWithNothingChanged) {
            SceneNode& locked = Make("Locked");
            locked.SetEditorFlags(EditorFlags::Locked);
            SceneNode& lockedInstance = MakeInstance("LockedInstance");
            lockedInstance.SetEditorFlags(EditorFlags::Locked);
            SceneNode& behindLock = Make("Behind", &lockedInstance);
            SceneNode& generated = Make("Generated");
            generated.SetGenerated(true);
            SceneNode& belowGenerated = Make("Below", &generated);

            EXPECT_FALSE(Pick(locked));
            EXPECT_FALSE(Pick(behindLock)) << "its instance would take an id";
            EXPECT_FALSE(Pick(generated));
            EXPECT_FALSE(Pick(belowGenerated));
            EXPECT_FALSE(_history.MakeReference(*_scene, _capture, *_owner, Make("Free"))) << "no edit is open";

            for (const SceneNode* node : {&locked, &lockedInstance, &behindLock, &generated, &belowGenerated}) {
                EXPECT_TRUE(node->GetRefId().Empty()) << node->GetName().CStr();
                EXPECT_TRUE(node->GetInstanceId().Empty()) << node->GetName().CStr();
            }
            EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        }

    }  // namespace

}  // namespace BECore::Tests
