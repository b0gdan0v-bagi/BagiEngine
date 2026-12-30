#include <BECore/ArtSourcesPanelTestModel.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/FakeArtGenGpuServer.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/ArtSourcesPanelTestModel.gen.hpp>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuClient.h>
#include <Widgets/ArtGen/Inbox/ArtInboxServer.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 1200.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr int kSteadyFrames = 8;
        constexpr const char* kWindowName = "Art Sources###ArtSources";
        constexpr StringView kPanelConfigName = "ArtSourcesPanel";
        constexpr StringView kShippedModel = "model=\"ArtSourcesPanelModel\"";
        constexpr StringView kTestModel = "model=\"ArtSourcesPanelTestModel\"";

        Path ShippedAssetFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "ArtSourcesPanel.xml";
        }

        /// The shipped `ArtSourcesPanel.xml` hosted by a real `AssetPanelWidget` in an ImGui context with no backend, over a session of the test's own
        class ArtSourcesPanelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                MakeDirectory(_dir.Root() / "config");
                String asset = ReadFile(ShippedAssetFile());
                const size_t at = asset.find(kShippedModel.data(), 0, kShippedModel.size());
                ASSERT_NE(at, String::npos);
                asset.replace(at, kShippedModel.size(), kTestModel.data(), kTestModel.size());
                WriteFile(_dir.Root() / "config" / "ArtSourcesPanel.xml", asset);
                ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir.Root() / "config"));
                _manager.Initialize();
                ArtSourcesPanelTestModel::session = &_session;
                MakeDirectory(_dir.Root() / "game");
                _session.SetAppRoot((_dir.Root() / "game").View());
                _session.SetLocalServiceAvailable(false);
                auto machine = MakeUnique<FakeArtGenGpuServer>();
                machine->Answer(ArtGenGpuMethod::Get, kArtGenGpuStatusPath, 200, R"({"machine": {"state": "online"}, "presets": []})");
                _session.EnableGpu(std::move(machine), _dir.Root() / "user", _dir.Root() / "engine");
                auto list = MakeUnique<FakeArtGenGpuServer>();
                _list = list.get();
                _session.EnableArtInboxServer(std::move(list), _dir.Root() / "user");
            }

            void TearDown() override {
                if (_widget) {
                    _widget.Reset();
                    _index.Disarm();
                    ImGui::DestroyContext();
                    SetActiveImGuiFonts({});
                }
                ArtSourcesPanelTestModel::session = nullptr;
            }

            /// Opens the panel over what was put
            void Open() {
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                _fonts = LoadImGuiFonts(io, _buffers);
                SetActiveImGuiFonts(_fonts);
                ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
                _index.Arm(*ImGui::GetCurrentContext());

                _widget = New<AssetPanelWidget>();
                _widget->SetConfigManager(_manager);
                _widget->SetAsset(kPanelConfigName);
                const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kPanelConfigName));
                ASSERT_TRUE(deserializer);
                ASSERT_TRUE(_widget->Initialize(*deserializer));
                ASSERT_NE(ArtSourcesPanelTestModel::instance, nullptr);
                EditorCommandEvent::Emit(EditorCommandIds::kViewArtSources);
                Settle();
            }

            static const ArtSourcesPanelView& View() {
                return ArtSourcesPanelTestModel::instance->GetView();
            }

            void Frame() {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                ImGui::SetWindowPos(kWindowName, ImVec2(0.0f, 0.0f));
                ImGui::SetWindowSize(kWindowName, kDisplaySize);
                _widget->Update();
                ImGui::Render();
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    Frame();
                }
            }

            /// A click on the centre of the visible item number @p skip (from 0) whose label holds @p part
            void Click(StringView part, int skip = 0) {
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label).find(part) != StringView::npos && skip-- == 0) {
                        const ImVec2 point(item.CenterX(), item.CenterY());
                        ImGuiIO& io = ImGui::GetIO();
                        io.AddMousePosEvent(point.x, point.y);
                        Frame();
                        io.AddMouseButtonEvent(0, true);
                        Frame();
                        io.AddMouseButtonEvent(0, false);
                        Frame();
                        Settle();
                        return;
                    }
                }
                FAIL() << "no item " << String(part).c_str();
            }

            static const ArtSourceRowView& Row(StringView id) {
                for (const ArtSourceRowView& row : View().rows) {
                    if (StringView(row.id) == id) {
                        return row;
                    }
                }
                static const ArtSourceRowView missing;
                ADD_FAILURE() << "no row " << String(id).c_str();
                return missing;
            }

            /// Signs in and serves a list of one order in work; frames until the replies are in
            void SignIn() {
                _list->Answer(ArtGenGpuMethod::Get, kArtGenGpuOrdersPath, 200, R"({"orders": [{"id": "a", "state": "queued"}]})");
                ASSERT_TRUE(_session.SignInGpu("https://build.example.org", TodoSecret(String(kArtGenGpuTestToken))).has_value());
                Pump();
            }

            /// Frames at one moment with the client and the inbox's reader ticked
            void Pump() {
                const auto now = std::chrono::steady_clock::now();
                for (int i = 0; i < kSettleFrames * 2; ++i) {
                    _session.TickGpu(now);
                    _session.TickArtInbox(now);
                    Frame();
                }
            }

            TestTempFolder _dir{"art_sources_panel"};
            FileSystem _fileSystem;
            ConfigManager _manager{_fileSystem};
            ArtGenSession _session;
            FakeArtGenGpuServer* _list = nullptr;
            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            ImGuiItemIndex _index;
            IntrusivePtr<AssetPanelWidget> _widget;
        };

    }  // namespace

    TEST_F(ArtSourcesPanelTest, ListsTheFourSourcesAndWarnsOfADefaultThatIsNotReady) {
        ASSERT_NO_FATAL_FAILURE(Open());

        ASSERT_EQ(View().rows.size(), 4u);
        EXPECT_EQ(Row("comfyui").name, "This computer");
        EXPECT_EQ(Row("comfyui").state, "unavailable");
        EXPECT_EQ(Row("comfyui").queue, "0");
        EXPECT_EQ(Row("gpu").state, "not signed in");
        EXPECT_EQ(Row("gpu").queue, "-");
        EXPECT_EQ(Row("ci").kinds, "pictures, sounds, models");
        EXPECT_EQ(Row("gpu").mark, "default");
        EXPECT_FALSE(Row("gpu").canUse);
        EXPECT_NE(View().warning.find("not signed in"), String::npos) << View().warning.c_str();
    }

    TEST_F(ArtSourcesPanelTest, UseKeepsTheDefaultAndOffersTheOther) {
        _session.SetLocalServiceAvailable(true);
        ASSERT_NO_FATAL_FAILURE(Open());
        EXPECT_EQ(Row("comfyui").mark, "default");
        EXPECT_FALSE(Row("comfyui").canUse);

        // The row of this computer is first and its button is off
        ASSERT_NO_FATAL_FAILURE(Click("Use##use", 1));

        EXPECT_EQ(Row("gpu").mark, "default");
        EXPECT_TRUE(Row("comfyui").canUse);
        ArtGenSession next;
        next.EnableGpu(MakeUnique<FakeArtGenGpuServer>(), _dir.Root() / "user", _dir.Root() / "engine");
        EXPECT_EQ(next.GetTarget(), ArtGenTarget::Gpu);
    }

    TEST_F(ArtSourcesPanelTest, ANewListMovesTheQueue) {
        ASSERT_NO_FATAL_FAILURE(Open());
        ASSERT_NO_FATAL_FAILURE(SignIn());
        EXPECT_EQ(Row("gpu").state, "ready");
        EXPECT_EQ(Row("gpu").queue, "1");

        _list->Answer(ArtGenGpuMethod::Get, kArtGenGpuOrdersPath, 200, R"({"orders": [{"id": "a", "state": "queued"}, {"id": "b", "state": "running"}]})");
        ASSERT_NO_FATAL_FAILURE(Click("Refresh"));
        Pump();

        EXPECT_EQ(Row("gpu").queue, "2");
    }

    TEST_F(ArtSourcesPanelTest, ASteadyFrameAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Open());
        ASSERT_NO_FATAL_FAILURE(SignIn());
        ArtSourcesPanelModel& model = *ArtSourcesPanelTestModel::instance;
        const auto now = std::chrono::steady_clock::now();
        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kSteadyFrames; ++frame) {
                _session.TickGpu(now);
                _session.TickArtInbox(now);
                model.Update();
                model.EndUpdate();
            }
        });
    }

}  // namespace BECore::Tests
