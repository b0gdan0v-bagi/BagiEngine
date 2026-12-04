// The numbers the component inspector shows in place of the stored fields of a rect and of a planar transform: which view a component gets and what
// its numbers read and write.

#include <BECore/Audio/AudioSourceComponent.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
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
                names.emplace_back(number.field);
            }
            return names;
        }

        const InspectorNumber& NumberOf(const IComponent& component, StringView field) {
            for (const InspectorNumber& number : InspectorNumbersOf(component)) {
                if (number.field == field) {
                    return number;
                }
            }
            ADD_FAILURE() << "no number " << String(field).c_str();
            return InspectorNumbersOf(component).front();
        }

        void Write(IComponent& component, StringView field, float value) {
            NumberOf(component, field).set(component, value);
        }

        [[nodiscard]] float Read(const IComponent& component, StringView field) {
            return NumberOf(component, field).get(component);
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

    TEST_F(InspectorNumbersTest, ATransformThatLeavesThePlaneIsDrawnFieldByField) {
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
            EXPECT_TRUE(InspectorNumbersOf(*transform).empty());
        }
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
