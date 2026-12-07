#pragma once

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneValidate.h>
#include <BECore/Time/Time.h>
#include <BECore/Widgets/ContentFindings.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/PhysicsWorld2D.h>
#include <box2d/box2d.h>
#include <gtest/gtest.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    inline constexpr double kStep = 1.0 / 64.0;
    inline constexpr int kStepsPerSecond = 64;
    inline constexpr int kSettleSteps = 5 * kStepsPerSecond;
    /// How far a resting shape may sit from where its sides touch, in scene units: Box2D lets shapes overlap by its slop
    inline constexpr float kRestTolerance = 1.0f;

    inline constexpr StringView kWorld = R"(<node name="World"><components><component type="PhysicsWorld2DComponent"/></components></node>)";

    /// A floor whose top is at y = 400
    inline constexpr StringView kFloor = R"(<node name="Floor"><components><component type="TransformComponent" x="0" y="400"/><component type="RectComponent" width="800" height="40"/>
        <component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent"/></components></node>)";

    /// A ball of radius 20 above the floor: at rest on it the corner of its box is at y = 360
    inline constexpr StringView kBall = R"(<node name="Ball"><components><component type="TransformComponent" x="380" y="100"/><component type="RectComponent" width="40" height="40"/>
        <component type="RigidBodyComponent"/><component type="SphereColliderComponent"/></components></node>)";

    inline constexpr StringView kRound = R"(<component type="SphereColliderComponent"/>)";

    /// A ball like kBall at (@p x, @p y), with the attributes @p body of its body and @p collider as the element of its shape
    inline String BallNode(StringView name, float x, float y, StringView body = {}, StringView collider = kRound) {
        return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"/><component type="RectComponent" width="40" height="40"/>
            <component type="RigidBodyComponent" {}/>{}</components></node>)",
                      name, x, y, body, collider);
    }

    class PhysicsSceneTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetTime().Reset();
            CoreManager::GetTime().SetFixedDeltaTime(kStep);
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetTime().SetFixedDeltaTime(Time::kDefaultFixedDeltaTime);
            CoreManager::GetTime().Reset();
        }

        void LoadXml(StringView xml) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml));
            _manager = BECore::New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        void Load(StringView nodes) {
            ASSERT_NO_FATAL_FAILURE(LoadXml(SceneConfigText(nodes)));
        }

        Scene& Main() const {
            return Require(_manager->GetSceneByName("Main"_intern));
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow<SceneNode>(Main().GetRootNode(), name));
        }

        template <typename T>
        T& Component(StringView node) const {
            return Require(Node(node).GetComponent<T>());
        }

        Vec2 PositionOf(StringView node) const {
            return Require(Node(node).FindTransform()).GetPosition2D();
        }

        PhysicsWorld2D& Physics() const {
            return Main().GetOrMakeSystem<PhysicsWorld2D>();
        }

        /// The Box2D world, null while there is none
        b2WorldId World() const {
            return Physics().GetState().world;
        }

        b2Counters Counters() const {
            return b2World_GetCounters(World());
        }

        void Step(int steps = 1) {
            for (int i = 0; i < steps; ++i) {
                CoreManager::GetTime().Advance(kStep);
                _manager->UpdateAll();
            }
        }

        /// A node read from @p xml, put under the root of the scene
        SceneNode& Insert(StringView xml) {
            pugi::xml_document document;
            EXPECT_TRUE(document.load_buffer(xml.data(), xml.size()));
            IntrusivePtr<SceneNode> node = DeserializeNode(document.document_element(), "test");
            SceneNode& inserted = Require(node);
            EXPECT_TRUE(Main().InsertNode(eastl::move(node)));
            return inserted;
        }

        ContentFindings Validate() const {
            ContentFindings findings;
            ValidateSceneContent(Main(), {}, findings);
            return findings;
        }

        static size_t CountFindings(const ContentFindings& findings, ContentSeverity severity, StringView node, StringView field, StringView part) {
            size_t count = 0;
            for (const ContentFinding& finding : findings.GetKept()) {
                const bool matches = finding.kind == ContentFindingKind::Component && finding.severity == severity && finding.node == node && finding.field == field;
                count += matches && StringView(finding.message).find(part) != StringView::npos ? 1 : 0;
            }
            return count;
        }

        IntrusivePtr<SceneManager> _manager;
    };

}  // namespace BECore::Tests
