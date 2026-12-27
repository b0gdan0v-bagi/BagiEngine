// An action name written into a clickable that is already attached: the actions library has to hold it, or input_action refuses it.

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/Clickable3DComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    class ClickableActionNameTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(R"(<SceneManager><scenes><scene type="Scene" name="S"><nodes><node name="Target"><components>
  <component type="TransformComponent"/><component type="ClickableComponent"/><component type="Clickable3DComponent"/>
</components></node></nodes></scene></scenes></SceneManager>)"));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        template <typename TComponent>
        TComponent& Get() const {
            SceneNode& node = Require(FindNodeBelow(Require(_manager->GetActiveScene()).GetRootNode(), "Target"));
            return Require(node.GetComponent<TComponent>().Get());
        }

        static void Write(IComponent& component, const char* action) {
            ASSERT_TRUE(SetProperty(TypedRef::Of(component), "actionName", PropertyValue(String(action)), {.allowInterning = true}).has_value());
        }

        IntrusivePtr<SceneManager> _manager;
    };

    // The library lives for the process, so every name here is one no other case adds

    TEST_F(ClickableActionNameTest, ANameWrittenByFieldNameIsInTheLibrary) {
        ASSERT_NO_FATAL_FAILURE(Write(Get<ClickableComponent>(), "clickname.written2d"));
        Get<ClickableComponent>().OnPropertyWritten("actionName");
        ASSERT_NO_FATAL_FAILURE(Write(Get<Clickable3DComponent>(), "clickname.written3d"));
        Get<Clickable3DComponent>().OnPropertyWritten("actionName");

        EXPECT_TRUE(CoreManager::GetActionsLibrary().Contains("clickname.written2d"_intern));
        EXPECT_TRUE(CoreManager::GetActionsLibrary().Contains("clickname.written3d"_intern));
    }

    TEST_F(ClickableActionNameTest, ANameTheInspectorWritesIntoA3DClickableIsInTheLibrary) {
        Clickable3DComponent& clickable = Get<Clickable3DComponent>();

        ASSERT_NO_FATAL_FAILURE(Write(clickable, "clickname.inspected3d"));
        if (clickable.WantsInspectorWrites()) {
            clickable.OnPropertyWritten({});
        }

        EXPECT_TRUE(CoreManager::GetActionsLibrary().Contains("clickname.inspected3d"_intern));
    }

}  // namespace BECore::Tests
