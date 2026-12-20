// What a load and an insert do with references (Scene/CLAUDE.md, "Object references"): findable in the first OnAttached(), checked before it, hard assets taken in.

#include "SceneReferenceCheckTest.h"

#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneReferences.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Generated/SceneReferenceCheckTest.gen.hpp>
#include <gtest/gtest.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    void SrProbeComponent::OnAttached() {
        const SceneNode* const found = target.Get(GetNode());
        attachedTarget = found != nullptr ? found->GetName() : PoolString{};
        rootChildren = GetScene().GetRootNode().GetChildren().size();
    }

    namespace {

        constexpr const char* kAsset = "config/ApplicationConfig.xml";
        constexpr const char* kMissingAsset = "config/SrNoSuchFile.xml";

        class SceneReferenceCheckTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                CoreManager::GetResourceManager().ClearCache();
            }

            Scene& Load(StringView nodes) {
                const String text = SceneConfigText(nodes);
                EXPECT_TRUE(_doc.load_string(text.c_str()));
                _manager = LoadSceneManager(XmlNode{_doc.document_element()}, _loader);
                _manager->Initialize();
                return Require(_manager->GetSceneByName("Main"_intern));
            }

            static SceneNode& Child(Scene& scene, size_t index) {
                return Require(scene.GetRootNode().GetChildren()[index].Get());
            }

            static SrProbeComponent& Probe(const SceneNode& node) {
                return Require(node.GetComponent<SrProbeComponent>().Get());
            }

            /// A node outside every scene with a probe, as a load holds one before it is inserted
            static IntrusivePtr<SceneNode> MakeDetached(StringView name, StringView target) {
                auto node = New<SceneNode>();
                node->SetName(PoolString::Intern(name));
                auto probe = New<SrProbeComponent>();
                probe->target.SetText(PoolString::Intern(target));
                EXPECT_TRUE(node->AppendLoadedComponent(probe));
                return node;
            }

            pugi::xml_document _doc;
            NodeFileLoader _loader = MakeDirectoryNodeLoader("");
            IntrusivePtr<SceneManager> _manager;
        };

        TEST_F(SceneReferenceCheckTest, AFirstOnAttachedSeesALaterNodeAndTheRootAsItStandsThen) {
            LogRecorder log;
            Scene& scene = Load(R"(<node name="A" refId="a"><components><component type="SrProbeComponent" target="b"/></components></node>
<node name="B" refId="b"><components><component type="SrProbeComponent" target="a"/></components></node>)");

            EXPECT_EQ(Probe(Child(scene, 0)).attachedTarget, "B"_intern);
            EXPECT_EQ(Probe(Child(scene, 1)).attachedTarget, "A"_intern);
            EXPECT_EQ(Probe(Child(scene, 0)).rootChildren, 0u);
            EXPECT_EQ(Probe(Child(scene, 1)).rootChildren, 1u);
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Error, {"node '"}), 0u);
        }

        TEST_F(SceneReferenceCheckTest, AHardReferenceThatNamesNothingIsOneErrorWithItsPathAndId) {
            LogRecorder log;
            Load(R"(<node name="Board"><children><node name="Cell"><components>
  <component type="SrProbeComponent" target="gone" soft="alsoGone" link="here"><targets><item value="here"/><item value="nowhere"/></targets></component>
</components></node></children></node><node name="Here" refId="here"/>)");
            LogEvent::Flush();

            EXPECT_EQ(log.Count(LogLevel::Error, {"Scene 'Main'", "Board/Cell"}), 3u);
            EXPECT_EQ(log.Count(LogLevel::Error, {"SrProbeComponent.target:", "'gone'"}), 1u);
            EXPECT_EQ(log.Count(LogLevel::Error, {"SrProbeComponent.targets[1]:", "'nowhere'"}), 1u);
            EXPECT_EQ(log.Count(LogLevel::Error, {"SrProbeComponent.link:", "SrLinkComponent"}), 1u);
            EXPECT_EQ(log.Count(LogLevel::Error, {"alsoGone"}), 0u);
        }

        TEST_F(SceneReferenceCheckTest, AnIdWrittenTwiceInOneScopeIsAnError) {
            LogRecorder log;
            Load(R"(<node name="First" refId="x"/><node name="Group"><children><node name="Second" refId="x"/></children></node>)");
            LogEvent::Flush();

            EXPECT_EQ(log.Count(LogLevel::Error, {"Group/Second", "'x'", "'First'"}), 1u);
        }

        TEST_F(SceneReferenceCheckTest, AHardAssetIsLoadedByTheLoadAndASoftOneWaits) {
            LogRecorder log;
            Scene& scene = Load(Format(R"(<node name="A"><components><component type="SrProbeComponent" asset="{}" softAsset="{}"/></components></node>)", kAsset, kMissingAsset).c_str());
            LogEvent::Flush();

            SrProbeComponent& probe = Probe(Child(scene, 0));
            EXPECT_TRUE(CoreManager::GetResourceManager().GetCache().Contains(PoolString::Intern(kAsset)));
            ASSERT_NE(probe.asset.Get(), nullptr);
            EXPECT_FALSE(probe.asset.Get()->GetRoot().IsEmpty());
            EXPECT_EQ(log.Count(LogLevel::Error, {kMissingAsset}), 0u);

            probe.asset.SetText({});
            EXPECT_EQ(probe.asset.Get(), nullptr);
        }

        TEST_F(SceneReferenceCheckTest, AHardAssetThatCannotBeLoadedIsReportedWithTheField) {
            LogRecorder log;
            Scene& scene = Load(Format(R"(<node name="A"><components><component type="SrProbeComponent" asset="{}"/></components></node>)", kMissingAsset).c_str());
            LogEvent::Flush();

            EXPECT_EQ(log.Count(LogLevel::Error, {"node 'A'", "SrProbeComponent.asset:", kMissingAsset}), 1u);
            EXPECT_EQ(Probe(Child(scene, 0)).asset.Get(), nullptr);
        }

        TEST_F(SceneReferenceCheckTest, AnInsertedSubtreeIsCheckedAndFindsBothItsOwnNodesAndTheScene) {
            Scene& scene = Load(R"(<node name="There" refId="there"/>)");
            LogRecorder log;
            const IntrusivePtr<SceneNode> node = MakeDetached("Added", "there");
            node->SetRefId("added"_intern);
            Probe(*node).targets = {NodeRef("added"_intern), NodeRef("lost"_intern)};

            ASSERT_TRUE(scene.InsertNode(node));
            LogEvent::Flush();

            EXPECT_EQ(Probe(*node).attachedTarget, "There"_intern);
            EXPECT_EQ(Probe(*node).rootChildren, 1u);
            EXPECT_EQ(FindReferencedNode(Child(scene, 0), "added"), node.Get());
            EXPECT_EQ(log.Count(LogLevel::Error, {"node 'Added'"}), 1u);
            EXPECT_EQ(log.Count(LogLevel::Error, {"SrProbeComponent.targets[1]:", "'lost'"}), 1u);
        }

        TEST_F(SceneReferenceCheckTest, ARestoreThatPutsTheNamedNodeBackLaterReportsNothing) {
            Scene& scene = Load(R"(<node name="A"><components><component type="SrProbeComponent" target="b"/></components></node>
<node name="B" refId="b"/>)");
            const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);
            LogRecorder log;

            ASSERT_TRUE(snapshot.Restore(*_manager));
            LogEvent::Flush();

            EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
            EXPECT_EQ(Probe(Child(scene, 0)).target.Get(Child(scene, 0)), &Child(scene, 1));
        }

        TEST_F(SceneReferenceCheckTest, InsertsUnderAHoldAreCheckedWhenItEnds) {
            Scene& scene = Load("");
            const IntrusivePtr<SceneNode> first = MakeDetached("First", "second");
            const IntrusivePtr<SceneNode> second = MakeDetached("Second", "lost");
            second->SetRefId("second"_intern);
            LogRecorder log;
            {
                const Scene::ReferenceCheckHold hold(scene);
                ASSERT_TRUE(scene.InsertNode(first));
                ASSERT_TRUE(scene.InsertNode(second));
                LogEvent::Flush();
                EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
            }
            LogEvent::Flush();

            EXPECT_EQ(log.Count(LogLevel::Error, {}), 1u);
            EXPECT_EQ(log.Count(LogLevel::Error, {"node 'Second'", "'lost'"}), 1u);
        }

        TEST_F(SceneReferenceCheckTest, ASubtreeWithNoReferenceAndNoIdCostsNoAllocation) {
            const IntrusivePtr<SceneNode> node = MakeDetached("Plain", "");
            ASSERT_TRUE(node->AppendLoadedComponent(New<TransformComponent>()));
            ASSERT_TRUE(node->AppendLoadedComponent(New<RectComponent>()));
            Vector<ReferenceProblem> problems;

            ExpectNoAllocations([&] { FindReferenceProblems(*node, ReferenceCheck::Load, problems); });
            EXPECT_TRUE(problems.empty());
        }

    }  // namespace

}  // namespace BECore::Tests
