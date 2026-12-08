#include <BECore/Config/XmlDocument.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/ImGuiPropertyVisitor.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        /// Longer than ImGui waits before a tooltip
        constexpr int kTooltipFrames = 60;

        constexpr StringView kScene = R"(<SceneManager><scenes><scene type="Scene" name="NodePickerScene"><nodes>
            <node name="Board"><children><node name="Spark"/></children></node>
            <node name=""><children><node name="Nested"/></children></node>
            <node name="Twin"/>
            <node name="Twin"/>
        </nodes></scene></scenes></SceneManager>)";

        constexpr StringView kPickButton = "##target_pick";
        constexpr StringView kSearchBox = "##picker_search";
        constexpr StringView kNoneRow = "##picker_none";
        constexpr StringView kRow = "##picker_node";
        constexpr StringView kBoardRow = "Board##picker_node";
        constexpr StringView kSparkRow = "Spark##picker_node";
        constexpr StringView kNestedRow = "Nested##picker_node";
        constexpr StringView kTextField = "target##";
        constexpr StringView kMissing = "No node of the scene has this name";
        constexpr StringView kAmbiguous = "2 nodes have this name";

    }  // namespace

    /// One field marked `drawer(node)` of the inspector in an ImGui context with no backend, over a scene of its own
    class NodePickerTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDocument document;
            ASSERT_TRUE(document.LoadFromString(String(kScene).c_str()));
            _manager = LoadSceneManager(document.GetRoot(), MakeDirectoryNodeLoader({}));
            _manager->Initialize();
            ASSERT_NE(_manager->GetActiveScene(), nullptr);
            EngineEnvironment::UseSceneManager(_manager);

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());
            _attributes.drawer = "node";
        }

        void TearDown() override {
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            RemoveScene();
        }

        void RemoveScene() {
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
        }

        SceneNode& Root() {
            return _manager->GetActiveScene()->GetRootNode();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(ImVec2(500.0f, 200.0f));
            ImGui::Begin("Inspector");
            if (_captureText) {
                ImGui::LogBegin(ImGuiLogFlags_OutputBuffer, 0);
            }
            ImGuiPropertyVisitor visitor;
            visitor.BeginField(_attributes);
            _changed |= _useString ? visitor.Visit("target", _text) : visitor.Visit("target", _name);
            visitor.EndField();
            if (_captureText) {
                _shown = ImGui::GetCurrentContext()->LogBuffer.c_str();
                ImGui::LogFinish();
            }
            ImGui::End();
            ImGui::Render();
        }

        void Settle(int frames = kSettleFrames) {
            for (int i = 0; i < frames; ++i) {
                Frame();
            }
        }

        /// Everything one frame writes, the tooltip and the open list included
        const String& ShownText() {
            _captureText = true;
            Frame();
            _captureText = false;
            return _shown;
        }

        bool Shows(StringView text) {
            return StringView(ShownText()).find(text) != StringView::npos;
        }

        /// The first visible item whose label holds @p part
        const ImGuiItemRecord* Find(StringView part) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label).find(part) != StringView::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        void Click(StringView part) {
            const ImGuiItemRecord* item = Find(part);
            ASSERT_NE(item, nullptr) << "no item " << String(part).c_str();
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item->CenterX(), item->CenterY());
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        bool IsOpen() {
            return Find(kSearchBox) != nullptr;
        }

        Vector<String> Rows() {
            Vector<String> rows;
            for (const ImGuiItemRecord& item : _index.Items()) {
                const StringView label(item.label);
                if (item.visible && label.find(kRow) != StringView::npos) {
                    rows.push_back(String(label.substr(0, label.find(kRow))));
                }
            }
            return rows;
        }

        IntrusivePtr<SceneManager> _manager;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        FieldAttributes _attributes;
        PoolString _name;
        String _text;
        String _shown;
        bool _useString = false;
        bool _captureText = false;
        bool _changed = false;
    };

    TEST_F(NodePickerTest, AClickWritesTheNodesNameAndNoneEmptiesTheField) {
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        ASSERT_NO_FATAL_FAILURE(Click(kSparkRow));
        EXPECT_EQ(_name.ToStringView(), "Spark");
        EXPECT_TRUE(_changed);
        EXPECT_FALSE(IsOpen());

        _changed = false;
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        ASSERT_NO_FATAL_FAILURE(Click(kSparkRow));
        EXPECT_FALSE(_changed) << "the name it already has";
        EXPECT_FALSE(IsOpen());

        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        ASSERT_NO_FATAL_FAILURE(Click(kNoneRow));
        EXPECT_TRUE(_name.Empty());
        EXPECT_TRUE(_changed);
    }

    TEST_F(NodePickerTest, AStringFieldPicksTheSameWay) {
        _useString = true;
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        ASSERT_NO_FATAL_FAILURE(Click(kNestedRow));
        EXPECT_EQ(_text, "Nested");
        EXPECT_TRUE(_changed);
    }

    TEST_F(NodePickerTest, TheListIsTheTreeOfTheNamedNodes) {
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));

        const Vector<String> expected{"Board", "Spark", "Nested", "Twin", "Twin"};
        EXPECT_EQ(Rows(), expected) << "an unnamed node is not offered, its child is";
        const ImGuiItemRecord* board = Find(kBoardRow);
        const ImGuiItemRecord* spark = Find(kSparkRow);
        ASSERT_NE(board, nullptr);
        ASSERT_NE(spark, nullptr);
        EXPECT_GT(spark->minX, board->minX) << "a child is indented";
    }

    TEST_F(NodePickerTest, TheSearchNarrowsTheListAndANewListStartsWithoutIt) {
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        ImGui::GetIO().AddInputCharactersUTF8("SPA");
        Settle();

        EXPECT_EQ(Rows(), Vector<String>{"Spark"});
        EXPECT_NE(Find(kNoneRow), nullptr);

        ASSERT_NO_FATAL_FAILURE(Click(kSparkRow));
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        EXPECT_NE(Find(kBoardRow), nullptr);
    }

    TEST_F(NodePickerTest, AMissingAndAnAmbiguousNameAreFlaggedInTheList) {
        _name = "Gone"_intern;
        Settle();
        EXPECT_FALSE(Shows(kMissing)) << "a closed picker says nothing";
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        EXPECT_TRUE(Shows(kMissing));

        _name = "Twin"_intern;
        Settle();
        EXPECT_TRUE(Shows(kAmbiguous));
        EXPECT_FALSE(Shows(kMissing));

        _name = "Spark"_intern;
        Settle();
        EXPECT_FALSE(Shows(kAmbiguous));
        EXPECT_FALSE(Shows(kMissing));
    }

    TEST_F(NodePickerTest, TheButtonsTooltipFlagsTheNameBesideTheTooltipOfTheField) {
        _name = "Twin"_intern;
        _attributes.tooltip = "What the field is for";
        Settle();
        const ImGuiItemRecord* button = Find(kPickButton);
        ASSERT_NE(button, nullptr);
        ImGui::GetIO().AddMousePosEvent(button->CenterX(), button->CenterY());
        Settle(kTooltipFrames);

        const String& shown = ShownText();
        EXPECT_NE(shown.find(String(kAmbiguous)), String::npos) << shown.c_str();
        EXPECT_NE(shown.find("What the field is for"), String::npos) << shown.c_str();
        EXPECT_FALSE(_changed);
    }

    TEST_F(NodePickerTest, ARemovedNodeLeavesTheOpenListAndARemovedSceneThePlainField) {
        _name = "Spark"_intern;
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        ASSERT_NE(Find(kSparkRow), nullptr);

        ASSERT_FALSE(Root().GetChildren().empty());
        Root().RemoveChild(Root().GetChildren().front().Get());
        Settle();
        EXPECT_EQ(Find(kSparkRow), nullptr);
        EXPECT_TRUE(Shows(kMissing));

        RemoveScene();
        Settle();
        EXPECT_FALSE(IsOpen());
        EXPECT_EQ(Find(kPickButton), nullptr);
        EXPECT_NE(Find(kTextField), nullptr);
        EXPECT_EQ(_name.ToStringView(), "Spark");
        EXPECT_FALSE(_changed);
    }

    TEST_F(NodePickerTest, WithNoActiveSceneTheNameIsTypedAsTextAndAppliedByEnter) {
        RemoveScene();
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kTextField));
        ImGui::GetIO().AddInputCharactersUTF8("Later");
        Settle();
        EXPECT_TRUE(_name.Empty()) << "a typed name is applied before it is committed";
        EXPECT_FALSE(_changed);
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
        Settle();

        EXPECT_EQ(_name.ToStringView(), "Later");
        EXPECT_TRUE(_changed);
    }

    TEST_F(NodePickerTest, AReadOnlyFieldHasNoPicker) {
        _attributes.readOnly = true;
        Settle();
        EXPECT_EQ(Find(kPickButton), nullptr);
        EXPECT_NE(Find(kTextField), nullptr);
    }

    TEST_F(NodePickerTest, ASettledFrameWithAClosedPickerAllocatesNothing) {
        _name = "Twin"_intern;
        Settle();
        _index.Disarm();  // the index copies the labels
        Settle();

        ExpectNoAllocations([this] { Settle(); });
    }

}  // namespace BECore::Tests
