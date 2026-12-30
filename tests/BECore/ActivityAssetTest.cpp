#include <BECore/ActivityTestModel.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/FileSystem/MountPoints.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EditorCommandRecorder.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/ActivityTestModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr int kSteadyFrames = 8;
        constexpr StringView kPanelConfigName = "ActivityPanel";
        constexpr StringView kShippedModel = "model=\"ActivityPanelModel\"";
        constexpr StringView kTestModel = "model=\"ActivityTestModel\"";
        constexpr const char* kWindowName = "Activity###Activity";
        /// The label of the button holds its icon, a blank and its text
        constexpr StringView kClearButton = " Clear";

        Path ShippedAssetFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "ActivityPanel.xml";
        }

    }  // namespace

    /// The shipped `ActivityPanel.xml` hosted by a real `AssetPanelWidget` in an ImGui context with no backend, over a control service of its own. The
    /// cells of its table are no items, so what is drawn is read through ImGui's text log
    class ActivityAssetTest : public ::testing::Test, public ImGuiHarness {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("activity_asset_panel");
            MakeEmptyDirectory(_dir);
            String asset = ReadFile(ShippedAssetFile());
            const size_t at = asset.find(kShippedModel.data(), 0, kShippedModel.size());
            ASSERT_NE(at, String::npos);
            asset.replace(at, kShippedModel.size(), kTestModel.data(), kTestModel.size());
            WriteFile(_dir / "ActivityPanel.xml", asset);
            ASSERT_TRUE(_configFiles.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _service.RegisterHandler("scene_spawn", [](ControlCall& call) { call.ReplyEmpty(); });
            ActivityTestModel::service = &_service;

            StartImGui({.displaySize = kDisplaySize});

            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kPanelConfigName);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kPanelConfigName));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            ASSERT_TRUE(_widget->GetHolder().Issues().empty());
            Settle();
        }

        void TearDown() override {
            _widget.Reset();
            StopImGui();
            ActivityTestModel::service = nullptr;
            RemoveDirectory(_dir);
        }

        void OnDraw() override {
            _widget->Update();
        }

        /// The text one frame draws
        String DrawnText() {
            String text;
            Frame(&text);
            return text;
        }

        void Open() {
            EditorCommandEvent::Emit(EditorCommandIds::kViewActivity);
            Settle();
        }

        void Call(StringView params) {
            _service.Post(MakeRequestText(1, "scene_spawn", params), [](const String&) {});
            _service.Drain();
        }

        Path _dir;
        FileSystem _configFiles;
        ConfigManager _manager{_configFiles};
        ControlService _service;
        IntrusivePtr<AssetPanelWidget> _widget;
    };

    TEST_F(ActivityAssetTest, ItIsHiddenUntilItsCommandAndSaysThatNothingHappened) {
        EXPECT_FALSE(Shows(kClearButton));

        Open();

        EXPECT_TRUE(Shows(kClearButton));
        EXPECT_NE(DrawnText().find("No control API client"), String::npos);
    }

    TEST_F(ActivityAssetTest, ACallIsListedWithItsTextAsItIsAndClearEmptiesTheList) {
        Open();
        Call(R"({"name":"100%s ##x"})");
        Settle();

        const String listed = DrawnText();
        EXPECT_NE(listed.find("scene_spawn"), String::npos) << listed.c_str();
        EXPECT_NE(listed.find("100%s ##x"), String::npos) << "client text is neither a format string nor an ImGui label: " << listed.c_str();
        EXPECT_EQ(listed.find("No control API client"), String::npos);

        ASSERT_NO_FATAL_FAILURE(Click(kClearButton));

        EXPECT_EQ(_service.Activity().Size(), 0u);
        EXPECT_EQ(DrawnText().find("scene_spawn"), String::npos);
    }

    namespace {

        struct SelectNodeRecorder : EditorCommandRecorder {
            /// Of the panel's `activity.selectNode` buttons
            [[nodiscard]] Vector<String> Arguments() const {
                Vector<String> arguments;
                for (const EditorCommandEvent& command : recorded) {
                    if (command.commandId == EditorCommandIds::kActivitySelectNode) {
                        arguments.push_back(command.argument);
                    }
                }
                return arguments;
            }
        };

    }  // namespace

    TEST_F(ActivityAssetTest, OnlyTheButtonOfARowWithANodeAsksToSelectIt) {
        Open();
        constexpr uint64_t kNode = 42;
        _service.RegisterHandler("scene_touch", [this](ControlCall& call) {
            _service.ReportTouch(kNode);
            call.ReplyEmpty();
        });
        _service.Post(MakeRequestText(1, "scene_touch"), [](const String&) {}, _service.OpenLocalClient("agent"));
        Call(R"({})");  // the newer row, with no node
        Settle();
        Vector<ImGuiItemRecord> buttons;
        for (const ImGuiItemRecord& item : _index.Items()) {
            if (item.visible && StringView(item.label).find("##select") != StringView::npos) {
                buttons.push_back(item);
            }
        }
        ASSERT_EQ(buttons.size(), 2u);
        const SelectNodeRecorder recorder;

        ClickItem(buttons[0]);
        EXPECT_TRUE(recorder.Arguments().empty());
        ClickItem(buttons[1]);

        ASSERT_EQ(recorder.Arguments().size(), 1u);
        EXPECT_EQ(recorder.Arguments().front(), "42");
    }

    TEST_F(ActivityAssetTest, AFrameOverAStandingJournalAllocatesNothing) {
        Open();
        Call(R"({"name":"hero"})");
        Settle();
        _index.Disarm();
        for (int i = 0; i < kSteadyFrames; ++i) {
            Frame();
        }

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
