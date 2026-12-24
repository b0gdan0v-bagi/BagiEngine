// `example` of `describe_type`: what it answers is taken back by `scene_put`.

#include <BECore/Control/ControlService.h>
#include <BECore/Control/ReflectionControl.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneControlPut.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneEntryExample.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIElement.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class DescribeTypeExampleTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                const String xml = SceneConfigText(R"(<node name="Target"/>)");
                ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                RegisterReflectionControl(_service);
                RegisterScenePutControl(_service, [this] { return _scene; }, [] { return true; }, _history);
            }

            ControlReply Call(StringView method, StringView params) {
                return CallControlText(_service, 1, method, params);
            }

            /// The `example` of @p type, empty when the answer has none
            String ExampleOf(StringView type) {
                const ControlReply reply = Call("describe_type", Format(R"({{"name":"{}","fields":["example"]}})", type));
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                return RawOf(reply.Result(), "example");
            }

            /// `scene_put` of the component entry @p component as the only one of the node
            ControlReply PutComponent(StringView component) {
                return Call("scene_put", Format(R"({{"node":"Target","snapshot":{{"components":[{}]}}}})", component));
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            SceneEditHistory _history;
        };

    }  // namespace

    TEST_F(DescribeTypeExampleTest, TheExampleOfAComponentIsTakenBackByScenePut) {
        const String example = ExampleOf("MeshRendererComponent");

        const ControlReply put = PutComponent(example);

        ASSERT_TRUE(put.IsOk()) << put.ErrorMessage().c_str() << " " << example.c_str();
        EXPECT_EQ(BoolOf(put.Result(), "changed"), true);
    }

    TEST_F(DescribeTypeExampleTest, TheExamplesOfAnElementAndOfAUiComponentStandInACanvas) {
        const String element = ExampleOf("UIElement");
        const String part = ExampleOf("UITextComponent");
        ASSERT_FALSE(element.empty());
        ASSERT_FALSE(part.empty());
        const String holder = Format(R"({{"type":"UIElement","name":"Holder","components":[{}]}})", part);

        const ControlReply put = PutComponent(Format(R"({{"type":"UICanvasComponent","elements":[{},{}]}})", element, holder));

        ASSERT_TRUE(put.IsOk()) << put.ErrorMessage().c_str() << " " << element.c_str() << " " << part.c_str();
    }

    TEST_F(DescribeTypeExampleTest, EveryComponentElementAndUiComponentHasAnExample) {
        const auto expectExamples = [this](const Vector<ClassMeta>& classes) {
            EXPECT_FALSE(classes.empty());
            for (const ClassMeta& meta : classes) {
                EXPECT_NE(ExampleOf(meta.typeName).find(Format(R"("type":"{}")", meta.typeName)), String::npos) << String(meta.typeName).c_str();
            }
        };

        expectExamples(AbstractFactory<IComponent>::GetInstance().GetRegisteredTypes());
        expectExamples(AbstractFactory<UIElement>::GetInstance().GetRegisteredTypes());
        expectExamples(AbstractFactory<UIComponent>::GetInstance().GetRegisteredTypes());
    }

    TEST_F(DescribeTypeExampleTest, ATypeThatIsNotMadeFromDataAndACallThatDoesNotAskHaveNoExample) {
        EXPECT_TRUE(ExampleOf("IComponent").empty());
        EXPECT_TRUE(ExampleOf("SceneNode").empty());
        EXPECT_TRUE(RawOf(Call("describe_type", R"({"name":"MeshRendererComponent"})").Result(), "example").empty());
    }

}  // namespace BECore::Tests
