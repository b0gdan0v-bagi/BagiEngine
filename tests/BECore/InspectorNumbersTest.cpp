// The numbers the component inspector shows in place of the stored fields of a rect and of a transform: which view a component gets and what its
// numbers read and write.

#include <BECore/Audio/AudioSourceComponent.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Widgets/SceneEditor/InspectorNumbers.h>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-4f;

        Vector<String> NamesOf(const IComponent& component) {
            Vector<String> names;
            for (const InspectorNumber& number : InspectorNumbersOf(component)) {
                names.emplace_back(number.Label());
            }
            return names;
        }

        const InspectorNumber& NumberOf(const IComponent& component, StringView label) {
            for (const InspectorNumber& number : InspectorNumbersOf(component)) {
                if (number.Label() == label) {
                    return number;
                }
            }
            ADD_FAILURE() << "no number " << String(label).c_str();
            return InspectorNumbersOf(component).front();
        }

        void Write(IComponent& component, StringView label, float value) {
            NumberOf(component, label).set(component, value);
        }

        [[nodiscard]] float Read(const IComponent& component, StringView label) {
            return NumberOf(component, label).get(component);
        }

        const Vector<String> kNamesOf3D{"x", "y", "z", "rotationX", "rotationY", "rotationZ", "scaleX", "scaleY", "scaleZ"};

        Vec3 ReadAngles(const IComponent& component) {
            return {Read(component, "rotationX"), Read(component, "rotationY"), Read(component, "rotationZ")};
        }

        class InspectorNumbersTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }
        };

    }  // namespace

    TEST_F(InspectorNumbersTest, APlanarTransformIsSaidWholeByItsNumbersOf2D) {
        const IntrusivePtr<TransformComponent> transform = New<TransformComponent>();

        EXPECT_EQ(NamesOf(*transform), (Vector<String>{"x", "y", "rotation", "scaleX", "scaleY"}));

        // A turn about Z is planar however it was written
        const float half = std::numbers::sqrt2_v<float> / 2.0f;
        transform->SetRotation({0.0f, 0.0f, half, half});
        transform->SetScale2D({-2.0f, 0.5f});
        ASSERT_TRUE(IsPlanarTransform(*transform));
        EXPECT_NEAR(Read(*transform, "rotation"), 90.0f, kTolerance);
        EXPECT_EQ(Read(*transform, "scaleX"), -2.0f);
        EXPECT_EQ(Read(*transform, "scaleY"), 0.5f);
    }

    TEST_F(InspectorNumbersTest, ATransformThatLeavesThePlaneShowsThreeDimensions) {
        const IntrusivePtr<TransformComponent> deep = New<TransformComponent>();
        deep->SetPosition({0.0f, 0.0f, 1.0f});
        const IntrusivePtr<TransformComponent> thick = New<TransformComponent>();
        thick->SetScale({1.0f, 1.0f, 2.0f});
        const IntrusivePtr<TransformComponent> tiltedX = New<TransformComponent>();
        tiltedX->SetRotation({0.5f, 0.0f, 0.0f, 0.5f});
        const IntrusivePtr<TransformComponent> tiltedY = New<TransformComponent>();
        tiltedY->SetRotation({0.0f, 0.5f, 0.0f, 0.5f});

        for (const IntrusivePtr<TransformComponent>& transform : {deep, thick, tiltedX, tiltedY}) {
            EXPECT_FALSE(IsPlanarTransform(*transform));
            EXPECT_EQ(NamesOf(*transform), kNamesOf3D);
        }
    }

    TEST_F(InspectorNumbersTest, ATransformOfASpatialNodeShowsThreeDimensionsAtTheOriginToo) {
        const IntrusivePtr<Scene> scene = New<Scene>();
        scene->Initialize();
        const auto node = scene->CreateNode("Eye"_intern, nullptr);
        const IntrusivePtr<TransformComponent> transform = New<TransformComponent>();
        node->AddComponent(transform);
        ASSERT_FALSE(IsSpatialTransform(*transform));

        node->AddComponent(New<Camera3DComponent>());

        EXPECT_EQ(NamesOf(*transform), kNamesOf3D);
        // The three angles are one field of the file, so its marks and its reset stay one
        EXPECT_EQ(NumberOf(*transform, "rotationY").field, "rotation");

        Write(*transform, "z", 5.0f);
        Write(*transform, "scaleZ", 2.0f);
        EXPECT_EQ(transform->GetPosition(), (Vec3{0.0f, 0.0f, 5.0f}));
        EXPECT_EQ(transform->GetScale(), (Vec3{1.0f, 1.0f, 2.0f}));
    }

    TEST_F(InspectorNumbersTest, AnAnglePastThePoleStaysAsWrittenUntilTheRotationChanges) {
        const IntrusivePtr<TransformComponent> transform = New<TransformComponent>();
        transform->SetPosition({0.0f, 0.0f, 1.0f});

        Write(*transform, "rotationY", 30.0f);
        Write(*transform, "rotationX", 100.0f);
        EXPECT_EQ(ReadAngles(*transform), (Vec3{100.0f, 30.0f, 0.0f}));
        const Vec3 forward = transform->GetRotation().Rotate({0.0f, 0.0f, 1.0f});
        // Turned past straight down, so +Z points back from where the yaw alone takes it
        EXPECT_LT(forward.z, 0.0f);
        EXPECT_LT(forward.y, 0.0f);

        // Written past the numbers (undo, a client): the angles are read from the quaternion again
        transform->SetRotation(Quat::FromAxisAngle({0.0f, 1.0f, 0.0f}, std::numbers::pi_v<float> / 4.0f));
        EXPECT_NEAR(Read(*transform, "rotationY"), 45.0f, kTolerance);
        EXPECT_NEAR(Read(*transform, "rotationX"), 0.0f, kTolerance);
    }

    TEST_F(InspectorNumbersTest, AnAngleWrittenAsItIsShownLeavesTheStoredRotationAlone) {
        const IntrusivePtr<TransformComponent> transform = New<TransformComponent>();
        // Not a unit quaternion, as a file may hold: rebuilding it from its angles would not give it back
        const Quat stored{0.5f, 0.0f, 0.0f, 0.5f};
        transform->SetRotation(stored);

        for (const StringView label : {StringView("rotationX"), StringView("rotationY"), StringView("rotationZ")}) {
            Write(*transform, label, Read(*transform, label));
        }

        EXPECT_EQ(transform->GetRotation(), stored);
    }

    TEST_F(InspectorNumbersTest, OtherComponentsHaveNoNumbers) {
        const IntrusivePtr<AudioSourceComponent> audio = New<AudioSourceComponent>();

        EXPECT_TRUE(InspectorNumbersOf(*audio).empty());
    }

    TEST_F(InspectorNumbersTest, AWriteOfANumberKeepsTheOthersAndShowsInTheNodesBelow) {
        const IntrusivePtr<Scene> scene = New<Scene>();
        scene->Initialize();
        const auto parent = scene->CreateNode("Parent"_intern, nullptr);
        const IntrusivePtr<TransformComponent> transform = AddNodeBox(*parent, {0.0f, 0.0f, 10.0f, 10.0f});
        const IntrusivePtr<TransformComponent> below = AddNodeBox(*scene->CreateNode("Child"_intern, parent.Get()), {10.0f, 0.0f, 0.0f, 0.0f});
        ASSERT_EQ(below->GetWorldPlacement().corner.x, 10.0f);

        Write(*transform, "x", 3.0f);
        Write(*transform, "y", 4.0f);
        EXPECT_EQ(transform->GetPosition2D(), (Vec2{3.0f, 4.0f}));
        EXPECT_EQ(below->GetWorldPlacement().corner.x, 13.0f);

        Write(*transform, "scaleX", 2.0f);
        Write(*transform, "scaleY", 3.0f);
        EXPECT_EQ(transform->GetScale(), (Vec3{2.0f, 3.0f, 1.0f}));
        // About the middle of the parent's box, which stands at (8, 9)
        EXPECT_NEAR(below->GetWorldPlacement().corner.x, 18.0f, kTolerance);

        Write(*transform, "rotation", 90.0f);
        EXPECT_NEAR(transform->GetRotation().z, std::numbers::sqrt2_v<float> / 2.0f, kTolerance);
        EXPECT_NEAR(transform->GetRotation().w, std::numbers::sqrt2_v<float> / 2.0f, kTolerance);
        EXPECT_EQ(Read(*transform, "rotation"), 90.0f);
        EXPECT_NEAR(below->GetWorldPlacement().rotationDegrees, 90.0f, kTolerance);
    }

    TEST_F(InspectorNumbersTest, AWriteOfARectsNumberShowsInTheNodesBelow) {
        const IntrusivePtr<Scene> scene = New<Scene>();
        scene->Initialize();
        const auto parent = scene->CreateNode("Parent"_intern, nullptr);
        const IntrusivePtr<TransformComponent> transform = AddNodeBox(*parent, {0.0f, 0.0f, 10.0f, 10.0f});
        RectComponent& rect = Require(parent->FindRect());
        const IntrusivePtr<TransformComponent> below = AddNodeBox(*scene->CreateNode("Child"_intern, parent.Get()), {0.0f, 0.0f, 0.0f, 0.0f});
        transform->SetRotationDegrees(180.0f);
        ASSERT_NEAR(below->GetWorldPlacement().corner.x, 10.0f, kTolerance);

        EXPECT_EQ(NamesOf(rect), (Vector<String>{"width", "height", "pivotX", "pivotY"}));
        Write(rect, "width", 30.0f);
        Write(rect, "height", 20.0f);
        EXPECT_EQ(rect.GetSize(), (Vec2{30.0f, 20.0f}));
        EXPECT_NEAR(below->GetWorldPlacement().corner.x, 30.0f, kTolerance);

        Write(rect, "pivotX", 1.0f);
        Write(rect, "pivotY", 0.0f);
        EXPECT_EQ(rect.GetPivot(), (Vec2{1.0f, 0.0f}));
        EXPECT_NEAR(below->GetWorldPlacement().corner.x, 60.0f, kTolerance);
    }

}  // namespace BECore::Tests
