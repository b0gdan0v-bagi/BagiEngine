#include <BECore/ArtInboxPanelTestModel.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Common/AllocCheck.h>
#include <Common/ArtGenGpuAnswers.h>
#include <Common/ArtGenTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/EvictProbe.h>
#include <Common/FakeArtGenGpuServer.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/ArtInboxPanelTestModel.gen.hpp>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>
#include <Widgets/ArtGen/Inbox/ArtInboxServer.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Icons/IconsLucide.h>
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
        constexpr const char* kWindowName = "Art Inbox###ArtInbox";
        constexpr StringView kPanelConfigName = "ArtInboxPanel";
        constexpr StringView kShippedModel = "model=\"ArtInboxPanelModel\"";
        constexpr StringView kTestModel = "model=\"ArtInboxPanelTestModel\"";

        /// What the fake acceptors were handed, as `<kind> <name> <seed>`
        Vector<String> gAccepted;

        std::expected<ArtGenAcceptAnswer, ControlError> WriteImage(const ArtGenVariant& variant, StringView sprite, const ArtGenImagePlan& /*plan*/, SceneNode* /*node*/) {
            gAccepted.push_back(Format("image {} {}", sprite, variant.seed));
            ArtGenAcceptAnswer answer;
            answer.texturePath = Format("assets/artgen/{}.png", sprite);
            return answer;
        }

        std::expected<ArtGenAcceptAnswer, ControlError> WriteSound(const ArtGenVariant& variant, const ArtGenSoundTarget& target, const ArtGenSoundSettings& /*settings*/, SceneNode* /*node*/) {
            gAccepted.push_back(Format("sound {} {}", target.name, variant.seed));
            ArtGenAcceptAnswer answer;
            answer.clip = Format("assets/artgen/{}.wav", target.name);
            return answer;
        }

        std::expected<ArtGenAcceptAnswer, ControlError> WriteModel(const ArtGenVariant& variant, StringView name, SceneNode* /*node*/) {
            gAccepted.push_back(Format("model {} {}", name, variant.seed));
            return std::unexpected(ControlError{"artgen_accept_failed", "the engine refuses the file"});
        }

        Path ShippedAssetFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "ArtInboxPanel.xml";
        }

        /// The shipped `ArtInboxPanel.xml` hosted by a real `AssetPanelWidget` in an ImGui context with no backend, over a session of the test's own
        class ArtInboxPanelTest : public ::testing::Test {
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
                WriteFile(_dir.Root() / "config" / "ArtInboxPanel.xml", asset);
                ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir.Root() / "config"));
                _manager.Initialize();
                ArtInboxPanelTestModel::session = &_session;
                ArtInboxPanelTestModel::userDirectory = String(User().View());
                MakeDirectory(Game());
                gAccepted.clear();
                _session.SetAcceptor(&WriteImage);
                _session.SetSoundAcceptor(&WriteSound);
                _session.SetModelAcceptor(&WriteModel);
            }

            void TearDown() override {
                if (_widget) {
                    _widget.Reset();
                    _index.Disarm();
                    ImGui::DestroyContext();
                    SetActiveImGuiFonts({});
                }
                ArtInboxPanelTestModel::session = nullptr;
                ArtInboxPanelTestModel::transport.reset();
            }

            Path Game() const {
                return _dir.Root() / "game";
            }

            Path User() const {
                return _dir.Root() / "user";
            }

            /// A variant under `artgen/out/`; its bytes are no picture, so no texture loads
            void Put(StringView file, StringView record) {
                const Path path = Game() / kArtGenOutFolder / file;
                ASSERT_TRUE(WriteFileAtomically(path.View(), StringView("bytes")).has_value());
                const String stem(file.substr(0, file.rfind('.')));
                ASSERT_TRUE(WriteFileAtomically((Game() / kArtGenOutFolder / Format("{}.artgen.json", stem)).View(), record).has_value());
            }

            /// Replaces the bytes of a file that was put
            void SetBytes(StringView file, StringView bytes) {
                ASSERT_TRUE(WriteFileAtomically((Game() / kArtGenOutFolder / file).View(), bytes).has_value());
            }

            /// Frames until the picked sound has loaded
            void WaitForSound() {
                constexpr int kFrames = 2000;
                for (int frame = 0; frame < kFrames && !View().picked.canListen; ++frame) {
                    CoreManager::GetResourceManager().Update();
                    Frame();
                }
                ASSERT_TRUE(View().picked.canListen);
                Settle();
            }

            /// Opens the panel over what was put
            void Open() {
                _session.SetAppRoot(Game().View());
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
                ASSERT_NE(ArtInboxPanelTestModel::instance, nullptr);
                EditorCommandEvent::Emit(EditorCommandIds::kViewArtInbox);
                Settle();
            }

            static const ArtInboxPanelView& View() {
                return ArtInboxPanelTestModel::instance->GetView();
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

            /// A click on the centre of the first visible item whose label holds @p part
            void Click(StringView part) {
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label).find(part) != StringView::npos) {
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

            /// The panel, signed in, over one picture of the done order `o1` of the server
            const FakeArtGenGpuServer& OpenOverAServerOrder() {
                Put("gpu-o1/a.png", R"({"seed":1,"subject":"pawn","preset":"wood"})");
                _session.EnableGpu(MakeUnique<FakeArtGenGpuServer>(), User(), _dir.Root() / "engine");
                auto server = MakeUnique<FakeArtGenGpuServer>();
                FakeArtGenGpuServer& gpu = *server;
                gpu.Answer(ArtGenGpuMethod::Get, kArtGenGpuOrdersPath, 200, R"({"orders":[{"id":"o1","key":"k","app":"Another","state":"done"}]})");
                gpu.Answer(ArtGenGpuMethod::Get, ArtGenGpuOrderPath("o1"), 200, ArtGenGpuOrderAnswer("o1", "done", {{"a.png", "bytes", 1}}));
                ArtInboxPanelTestModel::transport = std::move(server);
                Open();
                EXPECT_TRUE(_session.SignInGpu("https://build.example.org", TodoSecret(String(kArtGenGpuTestToken))).has_value());
                TickFrames();
                return gpu;
            }

            /// Frames at one moment with the server's reader ticked
            void TickFrames() {
                const auto now = std::chrono::steady_clock::now();
                for (int i = 0; i < kSettleFrames; ++i) {
                    _session.TickArtInbox(now);
                    Frame();
                }
            }

            /// How often the order `o1` was looked at
            static size_t Looks(const FakeArtGenGpuServer& server) {
                const String path = ArtGenGpuOrderPath("o1");
                return static_cast<size_t>(std::count_if(server.GetSeen().begin(), server.GetSeen().end(), [&path](const auto& seen) { return seen.path == path; }));
            }

            /// What `inbox.json` holds now, read by another reader
            ArtInbox Stored() const {
                ArtInbox inbox;
                inbox.SetRoot(Game().View());
                return inbox;
            }

            TestTempFolder _dir{"art_inbox_panel"};
            ScopedContentMount _content{_dir.Root()};
            FileSystem _fileSystem;
            ConfigManager _manager{_fileSystem};
            ArtGenSession _session;
            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            ImGuiItemIndex _index;
            IntrusivePtr<AssetPanelWidget> _widget;
        };

    }  // namespace

    TEST_F(ArtInboxPanelTest, ListsNewestFirstAndAPickedOrderIsNoLongerNew) {
        Put("x/a.png", R"({"seed":1,"subject":"pawn","preset":"wood","date":"2026-01-01T10:00:00Z"})");
        Put("x/b.png", R"({"seed":2,"subject":"king","preset":"wood","app":"Another","date":"2026-02-01T10:00:00Z"})");
        Open();
        ASSERT_EQ(View().orders.size(), 2u);
        EXPECT_EQ(View().orders[0].subject, "king");
        EXPECT_EQ(View().orders[0].madeFor, "made for Another");
        EXPECT_EQ(View().orders[0].newMark, "new");
        EXPECT_EQ(View().orders[1].date, "2026-01-01 10:00");
        EXPECT_FALSE(View().picked.has);

        ASSERT_NO_FATAL_FAILURE(Click("pawn"));

        EXPECT_TRUE(View().picked.has);
        EXPECT_EQ(View().orders[1].newMark, "");
        EXPECT_EQ(View().orders[0].newMark, "new");
        EXPECT_EQ(ArtInboxPanelTestModel::instance->GetTiles().size(), 1u);
        EXPECT_TRUE(Stored().IsSeen(StringView(View().orders[1].id)));
    }

    TEST_F(ArtInboxPanelTest, AVariantThatComesForThePickedOrderIsSeenAtOnce) {
        Put("x/a.png", R"({"seed":1,"subject":"pawn","preset":"wood"})");
        Put("x/b.png", R"({"seed":2,"subject":"king","preset":"wood"})");
        Open();
        ASSERT_NO_FATAL_FAILURE(Click("king"));
        ASSERT_NO_FATAL_FAILURE(Click("pawn"));
        const auto rowOf = [](StringView subject) -> const ArtInboxOrderView& {
            return *std::find_if(View().orders.begin(), View().orders.end(), [subject](const ArtInboxOrderView& row) { return StringView(row.subject) == subject; });
        };

        Put("x/c.png", R"({"seed":3,"subject":"pawn","preset":"wood"})");
        Put("x/d.png", R"({"seed":4,"subject":"king","preset":"wood"})");
        _session.GetInbox().Rescan();
        Settle();

        EXPECT_EQ(rowOf("pawn").newMark, "");
        EXPECT_EQ(rowOf("king").newMark, "new");
        EXPECT_TRUE(Stored().IsSeen(StringView(rowOf("pawn").id)));
    }

    TEST_F(ArtInboxPanelTest, ChooseRejectAndUnmarkAreWritten) {
        Put("x/a.png", R"({"seed":1,"subject":"pawn","preset":"wood"})");
        Put("x/b.png", R"({"seed":2,"subject":"pawn","preset":"wood"})");
        Open();
        ASSERT_NO_FATAL_FAILURE(Click("pawn"));
        const String id = View().orders[0].id;
        const auto chosen = [this, &id] {
            const ArtInbox inbox = Stored();
            return inbox.ChosenOf(*inbox.Find(StringView(id)));
        };

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_CHECK " Choose"));
        EXPECT_EQ(chosen(), Optional<int64_t>(1));

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_X " Reject"));
        EXPECT_FALSE(chosen().has_value());
        EXPECT_TRUE(Stored().IsRejected(StringView(id), 1));

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_ROTATE_CCW " Unmark"));
        EXPECT_FALSE(Stored().IsRejected(StringView(id), 1));

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_TRASH_2 " Reject order"));
        EXPECT_TRUE(Stored().IsRejected(StringView(id), 1));
        EXPECT_TRUE(Stored().IsRejected(StringView(id), 2));
    }

    TEST_F(ArtInboxPanelTest, ChooseOnOneOfSeveralChosenLeavesItAlone) {
        Put("x/a.png", R"({"seed":1,"subject":"pawn","preset":"wood"})");
        Put("x/b.png", R"({"seed":2,"subject":"pawn","preset":"wood"})");
        Open();
        ASSERT_NO_FATAL_FAILURE(Click("pawn"));
        const String id = View().orders[0].id;
        ASSERT_TRUE(_session.GetInbox().ApplyServerChoices(StringView(id), {{1, ArtInboxChoice::Chosen}, {2, ArtInboxChoice::Chosen}}, {}).has_value());
        Settle();
        ASSERT_TRUE(View().picked.canChoose);

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_CHECK " Choose"));

        const ArtInbox inbox = Stored();
        const ArtInboxOrder& order = *inbox.Find(StringView(id));
        EXPECT_EQ(inbox.WordOf(order, 1), ArtInboxChoice::Chosen);
        EXPECT_EQ(inbox.WordOf(order, 2), ArtInboxChoice::None);
        EXPECT_FALSE(View().picked.canChoose);
    }

    TEST_F(ArtInboxPanelTest, AnUnwrittenManifestIsSaidUntilTheRetryWritesIt) {
        ArtGenSet set;
        set.name = "pieces";
        set.created = "2026-11-17T10:00:00Z";
        set.preset = "wood";
        ArtGenSetJob job;
        job.name = "knight";
        job.subject = "a knight";
        job.state = ArtGenSetJobState::Done;
        job.variants.push_back({100, "knight/knight_100.png", "knight/knight_100.artgen.json", "image"});
        set.jobs.push_back(std::move(job));
        ASSERT_TRUE(WriteManifest(Game(), set).has_value());
        Put("pieces/knight/knight_100.png", R"({"seed":100,"subject":"a knight","preset":"wood"})");
        Open();
        ASSERT_NO_FATAL_FAILURE(Click("a knight"));
        // What a save writes first: a folder of that name makes every save fail
        const Path blocker = Game() / kArtGenOutFolder / "pieces" / "manifest.json.tmp";
        MakeDirectory(blocker);

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_CHECK " Choose"));
        EXPECT_NE(StringView(View().picked.unsaved).find("manifest.json is not written"), StringView::npos);

        RemoveDirectory(blocker);
        const std::chrono::steady_clock::time_point now;
        _session.RetryUnsavedSets(now);
        _session.RetryUnsavedSets(now + std::chrono::minutes(1));
        Settle();

        EXPECT_TRUE(View().picked.unsaved.empty());
    }

    TEST_F(ArtInboxPanelTest, ARemoteOrderOfAnotherProjectIsTakenOnItsButton) {
        _session.EnableGpu(MakeUnique<FakeArtGenGpuServer>(), User(), _dir.Root() / "engine");
        auto server = MakeUnique<FakeArtGenGpuServer>();
        server->Answer(ArtGenGpuMethod::Get, kArtGenGpuOrdersPath, 200, R"({"orders":[{"id":"o1","key":"k","app":"Another","state":"done"}]})");
        ArtInboxPanelTestModel::transport = std::move(server);
        Open();
        ASSERT_TRUE(_session.SignInGpu("https://build.example.org", TodoSecret(String(kArtGenGpuTestToken))).has_value());
        const auto now = std::chrono::steady_clock::now();
        for (int i = 0; i < kSettleFrames; ++i) {
            _session.TickArtInbox(now);
            Frame();
        }
        ASSERT_EQ(View().remote.size(), 1u);
        EXPECT_TRUE(View().remote[0].canGet);
        EXPECT_EQ(View().remote[0].madeFor, "made for Another");

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_DOWNLOAD));

        ASSERT_EQ(View().remote.size(), 1u);
        EXPECT_FALSE(View().remote[0].canGet);
    }

    TEST_F(ArtInboxPanelTest, APictureIsAcceptedUnderTheNameItsSubjectSuggests) {
        Put("x/a.png", R"({"seed":1,"subject":"red pawn","preset":"wood","app":"Another"})");
        Open();
        ASSERT_NO_FATAL_FAILURE(Click("red pawn"));
        EXPECT_EQ(View().picked.name, "red_pawn");
        EXPECT_EQ(View().picked.madeFor, "made for Another");
        EXPECT_FALSE(View().picked.haveNode);

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_CHECK_CHECK " Accept"));

        ASSERT_EQ(gAccepted.size(), 1u);
        EXPECT_EQ(gAccepted[0], "image red_pawn 1");
        EXPECT_FALSE(View().picked.failed);
        EXPECT_EQ(View().picked.message, "Accepted as 'red_pawn' (assets/artgen/red_pawn.png)");
    }

    TEST_F(ArtInboxPanelTest, UseOnSelectedIsOffForANodeAnAcceptRefuses) {
        const IntrusivePtr<SceneManager> scenes = LoadTestScenes(StringView(SceneConfigText(R"(<node name="Hero"/>)")));
        scenes->Initialize();
        EngineEnvironment::UseSceneManager(scenes);
        _session.SetSelectedNode(IntrusivePtr<SceneNode>(&Require(scenes->GetActiveScene()).GetRootNode()));
        CoreManager::GetPlaySession().BeginEditing();
        Put("x/a.png", R"({"seed":1,"subject":"red pawn","preset":"wood","app":"Another"})");
        Open();
        ASSERT_NO_FATAL_FAILURE(Click("red pawn"));

        EXPECT_FALSE(View().picked.haveNode);
        EXPECT_NE(View().picked.useOnSelectedTip.find("root"), String::npos) << View().picked.useOnSelectedTip.c_str();

        CoreManager::GetPlaySession().Reset();
        Settle();
        EXPECT_TRUE(View().picked.haveNode);

        _session.SetSelectedNode({});
        EngineEnvironment::UseSceneManager({});
    }

    TEST_F(ArtInboxPanelTest, ASoundPlaysStopsAndIsAccepted) {
        Put("x/a.flac", R"({"seed":4,"subject":"knock","preset":"tune"})");
        SetBytes("x/a.flac", StringView(ReadFile(Path(__FILE__).Parent() / "AudioData" / "stereo-tone.flac")));
        Open();
        ASSERT_NO_FATAL_FAILURE(Click("knock"));
        ASSERT_NO_FATAL_FAILURE(WaitForSound());
        const uint64_t plays = CoreManager::GetAudio().GetRequestCount();

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_PLAY " Play"));
        EXPECT_GT(CoreManager::GetAudio().GetRequestCount(), plays);
        EXPECT_TRUE(View().picked.playing);
        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_SQUARE " Stop"));
        EXPECT_FALSE(View().picked.playing);

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_CHECK_CHECK " Accept"));
        ASSERT_EQ(gAccepted.size(), 1u);
        EXPECT_EQ(gAccepted[0], "sound knock 4");
        EXPECT_EQ(View().picked.message, "Accepted as assets/artgen/knock.wav");
    }

    TEST_F(ArtInboxPanelTest, ARefusedModelSaysWhy) {
        Put("x/a.glb", R"({"seed":7,"subject":"crate","preset":"mesh"})");
        SetBytes("x/a.glb", StringView(MakeTriangleModelBytes(1)));
        Open();
        ASSERT_NO_FATAL_FAILURE(Click("crate"));

        ASSERT_NO_FATAL_FAILURE(Click(ICON_LC_CHECK_CHECK " Accept"));

        ASSERT_EQ(gAccepted.size(), 1u);
        EXPECT_EQ(gAccepted[0], "model crate 7");
        EXPECT_TRUE(View().picked.failed);
        EXPECT_EQ(View().picked.message, "the engine refuses the file");
    }

    TEST_F(ArtInboxPanelTest, PickingAnOrderAsksForItsChoices) {
        const FakeArtGenGpuServer& server = OpenOverAServerOrder();
        const size_t before = Looks(server);

        ASSERT_NO_FATAL_FAILURE(Click("pawn"));
        TickFrames();

        EXPECT_EQ(Looks(server), before + 1);
    }

    TEST_F(ArtInboxPanelTest, APictureWrittenAgainUnderAShownPathIsLoadedAgain) {
        RegisterEvictProbeLoader();
        ArtGenSet set;
        set.name = "pieces";
        set.preset = "wood";
        ArtGenSetJob job;
        job.name = "pawn";
        job.subject = "pawn";
        job.state = ArtGenSetJobState::Done;
        job.variants.push_back(ArtGenSetVariant{1, String("pawn/pawn_1.evictprobe"), String(), String("image")});
        set.jobs.push_back(std::move(job));
        ASSERT_TRUE(WriteManifest(Game(), set).has_value());
        MakeDirectory(Game() / kArtGenOutFolder / "pieces/pawn");
        SetBytes("pieces/pawn/pawn_1.evictprobe", "bytes");
        Open();
        ASSERT_NO_FATAL_FAILURE(Click("pawn"));
        const auto shown = [this] {
            for (int frame = 0; frame < kSettleFrames; ++frame) {
                CoreManager::GetResourceManager().Update();
                Frame();
            }
            const Vector<ArtInboxTile>& tiles = ArtInboxPanelTestModel::instance->GetTiles();
            // Held by the caller, so a later load cannot take its address
            return tiles.size() == 1 ? IntrusivePtr<ITexture>(tiles[0].texture.Get()) : IntrusivePtr<ITexture>();
        };
        const IntrusivePtr<ITexture> first = shown();
        ASSERT_TRUE(first);

        _session.GetInbox().Rescan();
        EXPECT_EQ(shown().Get(), first.Get()) << "the same file keeps the texture";

        SetBytes("pieces/pawn/pawn_1.evictprobe", "other bytes");
        _session.GetInbox().Rescan();
        const IntrusivePtr<ITexture> second = shown();
        ASSERT_TRUE(second);
        EXPECT_NE(second.Get(), first.Get());
    }

    TEST_F(ArtInboxPanelTest, ASteadyFrameAllocatesNothing) {
        OpenOverAServerOrder();
        ASSERT_NO_FATAL_FAILURE(Click("pawn"));
        TickFrames();
        ArtInboxPanelModel& model = *ArtInboxPanelTestModel::instance;
        const auto now = std::chrono::steady_clock::now();
        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kSteadyFrames; ++frame) {
                _session.TickArtInbox(now);
                model.Update();
                model.EndUpdate();
            }
        });
    }

}  // namespace BECore::Tests
