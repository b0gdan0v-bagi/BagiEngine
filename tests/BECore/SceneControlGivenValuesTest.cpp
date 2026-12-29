// How the control methods read what a client gave: a member spelled with a JSON escape or left `null`, over a scene and a `.ui.xml` document.

#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlLists.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UIFileDocument.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kNodes = R"(
<node name="Hud"><components>
  <component type="UICanvasComponent"><elements>
    <element type="UIElement" name="Panel" />
  </elements></component>
</components></node>
<node name="Last" />)";

        constexpr const char* kScreen = R"(<?xml version="1.0" encoding="UTF-8"?>
<ui>
  <elements>
    <element type="UIElement" name="Hud" />
  </elements>
</ui>
)";

    }  // namespace

    class SceneControlGivenValuesTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer deserializer;
            const String xml = SceneConfigText(kNodes);
            ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
            RegisterSceneControl(_service, [this] { return _scene; }, [] { return true; }, &_history);
            RegisterSceneStructureControl(_service, [this] { return _scene; }, [] { return true; }, _history);
            RegisterSceneListsControl(_service, [this] { return _scene; }, _history, [] { return true; });
        }

        ControlReply Call(StringView method, StringView params) {
            return CallControlText(_service, 1, method, params);
        }

        ControlReply InsertIntoCanvas(StringView members) {
            return Call("scene_list_insert", Format(R"({{"node":"Hud","component":"UICanvasComponent","path":"elements",{}}})", members));
        }

        ControlService _service;
        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
        SceneEditHistory _history;
    };

    TEST_F(SceneControlGivenValuesTest, AnEscapedSpellingOfTheClassOfAnElementIsThatClass) {
        const ControlReply reply = InsertIntoCanvas(R"("type":"UIElement","value":{"type":"UI\u0045lement"})");

        EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
    }

    TEST_F(SceneControlGivenValuesTest, AClassOfAValueThatIsNoStringDoesNotAgreeWithAGivenType) {
        const ControlReply reply = InsertIntoCanvas(R"("type":"UIElement","value":{"type":7})");

        EXPECT_EQ(reply.ErrorCode(), "invalid_params");
        EXPECT_NE(reply.ErrorMessage().find("value.type"), String::npos) << reply.ErrorMessage().c_str();
    }

    TEST_F(SceneControlGivenValuesTest, ANewNodeWithANullIndexAndLayerGoesToTheEndOnLayerZero) {
        const ControlReply reply = Call("scene_add_node", R"({"name":"Hud","index":null,"layer":null})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const auto& nodes = _scene->GetRootNode().GetChildren();
        ASSERT_EQ(nodes.size(), 3u);
        EXPECT_EQ(Back(nodes)->GetRuntimeId(), static_cast<uint64_t>(IntOf(reply.Result(), "id").value_or(0)));
        EXPECT_EQ(Back(nodes)->GetLayer(), 0);
    }

    TEST_F(SceneControlGivenValuesTest, AMoveWithANullIndexAppends) {
        const ControlReply reply = Call("scene_move_node", R"({"node":"Hud","parent":null,"index":null})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const auto& nodes = _scene->GetRootNode().GetChildren();
        ASSERT_EQ(nodes.size(), 2u);
        EXPECT_EQ(Back(nodes)->GetName().ToStringView(), "Hud");
    }

    TEST(SceneControlGivenValuesDocumentTest, AnEscapedSpellingOfTheClassOfAnElementIsThatClass) {
        EngineEnvironment::EnsureCoreServices();
        const Path folder = TestTempDirectory("BagiEngineSceneControlGivenValuesTest");
        RemoveDirectory(folder);
        WriteFile(folder / "root" / "assets" / "ui" / "hud.ui.xml", kScreen);
        {
            FileSystem fileSystem;
            fileSystem.AddContentRoot(folder / "root");
            // The loader of a screen reads through the program's FileSystem, where this root has to be content too
            const ScopedContentMount mount(folder / "root");
            fileSystem.Initialize();
            UIFileDocument document(fileSystem, "assets/ui/hud.ui.xml"_intern);
            ContentAddress address;
            address.path = "elements";
            JsonTape tape;
            ASSERT_TRUE(tape.Parse(R"({"type":"UI\u0045lement"})").has_value());

            const std::expected<ListEditResult, ControlError> inserted = document.ListInsert(address, {}, "UIElement", JsonView(tape, 0));

            EXPECT_TRUE(inserted.has_value()) << inserted.error().message.c_str();
        }
        RemoveDirectory(folder);
    }

}  // namespace BECore::Tests
