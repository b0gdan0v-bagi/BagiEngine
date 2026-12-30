#include <BECore/Audio/AudioClip.h>
#include <BECore/Audio/AudioDecode.h>
#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/AllocCheck.h>
#include <Common/ArtGenTestSupport.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/EvictProbe.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ArtGen/ArtGenDrag.h>
#include <Widgets/ArtGen/ArtGenPanelModel.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/AssetInspector/ModelPreview.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/PageLeaveGuard.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr int kFrameGuard = 100;
        constexpr int kSteadyFrames = 8;
        constexpr uint16_t kPort = 4567;

        constexpr StringView kReadyPoll = R"({"generator":"fake","state":"ready"})";
        constexpr StringView kNotInstalledPoll = R"({"generator":"fake","reason":"no ComfyUI under D:/ComfyUI","state":"not_installed"})";
        constexpr StringView kStartedHerePoll = R"({"generator":"fake","startedHere":true,"state":"ready"})";

        /// Four presets (the game's `wood` and `odd`, whose reference cannot be read, the engine's `sprite`, a broken one) and three workflows (a reference
        /// variant of the first and a broken one)
        constexpr StringView kCatalogPoll =
            R"({"generator":"fake","presets":[{"name":"wood","preset":{"preset":1,"prompt":"carved {subject}","title":"Wood","workflow":"sdxl_basic"},"source":"app","title":"wood"},)"
            R"({"name":"sprite","preset":{"preset":1,"prompt":"{subject}","title":"Sprite","workflow":"sdxl_basic"},"source":"engine","title":"sprite"},)"
            R"({"error":"no workflow 'x'","name":"broken","title":"broken"},)"
            R"({"name":"odd","preset":{"preset":1,"prompt":"x","reference":5,"workflow":"sdxl_basic"},"source":"app","title":"odd"}],"state":"ready",)"
            R"("workflows":[{"inputs":{"height":{"default":768},"sampler":{"choices":["euler","ddim"],"default":"euler"},"steps":{"default":25},"width":{"default":1024}},)"
            R"("name":"sdxl_basic","source":"engine"},)"
            R"({"inputs":{"height":{"default":768},"reference_image":{"default":""},"width":{"default":1024}},"name":"sdxl_basic_ref","source":"engine"},)"
            R"({"error":"no inputs","name":"broken","source":"app"}]})";

        /// Two providers: the default one with workflows, and a cloud one with its own form (two sizes, one input, no negative, no reference weight,
        /// no `structure` mode, three pictures at most) and a starter of it
        constexpr StringView kProvidersPoll =
            R"({"generator":"fake","presets":[{"name":"wood","preset":{"negative":"blurry","params":{"steps":30},"preset":1,"prompt":"carved {subject}","size":[640,640],"title":"Wood","workflow":"sdxl_basic"},"source":"app","title":"wood"},)"
            R"({"name":"cloud","preset":{"preset":1,"prompt":"{subject}","provider":"gemini","title":"Cloud"},"provider":"gemini","source":"engine","title":"cloud"}],)"
            R"("providers":[{"name":"comfyui","title":"ComfyUI","state":"ready","workflows":true,"capabilities":{"kinds":["image","audio"],"referenceModes":["init","style","structure"],)"
            R"("referenceWeight":true,"maxReferences":1,"negative":true,"localSetup":true}},)"
            R"({"name":"gemini","title":"Gemini","state":"ready","workflows":false,"capabilities":{"kinds":["image"],"referenceModes":["init","style"],"referenceWeight":false,)"
            R"("maxReferences":3,"negative":false,"localSetup":false,"sizes":[[1024,1024],[2048,2048]]},)"
            R"("inputs":{"height":{"default":1024},"thinking":{"choices":["minimal","high"],"default":"minimal"},"width":{"default":1024}}}],"state":"ready",)"
            R"("workflows":[{"inputs":{"height":{"default":768},"steps":{"default":25},"width":{"default":1024}},"name":"sdxl_basic","source":"engine"}]})";

        /// ComfyUI that is not installed beside a paid cloud provider that is ready: a free starter, a paid one with its row's price and extra
        /// files, and one of a provider the list lacks
        constexpr StringView kPaidPoll =
            R"({"generator":"fake","presets":[{"name":"wood","preset":{"preset":1,"prompt":"carved {subject}","title":"Wood","workflow":"sdxl_basic"},"source":"app","title":"wood"},)"
            R"({"name":"cloud","preset":{"preset":1,"prompt":"{subject}","provider":"gemini","regenerate":{"extra":2},"title":"Cloud"},"price":{"perImage":0.04},"provider":"gemini","source":"engine","title":"cloud"},)"
            R"({"name":"alien","preset":{"preset":1,"prompt":"{subject}","provider":"elsewhere"},"provider":"elsewhere","source":"app","title":"alien"}],)"
            R"("providers":[{"name":"comfyui","title":"ComfyUI","state":"not_installed","reason":"no ComfyUI","workflows":true,"capabilities":{"kinds":["image","audio"],"localSetup":true}},)"
            R"({"name":"gemini","title":"Gemini","state":"ready","reason":"","workflows":false,"capabilities":{"kinds":["image"],"referenceModes":["init"],"maxReferences":1},)"
            R"("price":{"perImage":0.05},"spend":{"today":0.25,"perRun":0.5,"perDay":2.0}}],"reason":"no ComfyUI","state":"not_installed",)"
            R"("workflows":[{"inputs":{},"name":"sdxl_basic","source":"engine"}]})";

        /// `kPaidPoll` with @p from replaced by @p to
        String PaidPollWith(StringView from, StringView to) {
            String poll(kPaidPoll);
            const size_t at = poll.find(from.data(), 0, from.size());
            EXPECT_NE(at, String::npos) << String(from).c_str();
            if (at != String::npos) {
                poll.replace(at, from.size(), to.data(), to.size());
            }
            return poll;
        }

        String GeminiWithoutKey() {
            return PaidPollWith(R"("state":"ready","reason":"")", R"("state":"no_key","reason":"set GEMINI_API_KEY")");
        }

        /// The game's preset `crate` of a workflow that makes models
        constexpr StringView kModelPoll =
            R"({"generator":"fake","presets":[{"kind":"model","name":"crate","preset":{"preset":1,"prompt":"a {subject}","title":"Crate","workflow":"mesh_basic"},"source":"app","title":"crate"}],)"
            R"("state":"ready","workflows":[{"inputs":{},"kind":"model","name":"mesh_basic","source":"engine"}]})";

        /// A report of the service about the setup or run @p id with the members @p members
        String Report(uint32_t id, StringView members) {
            return Format(R"({{"id":{},{}}})", id, members);
        }

        /// What the fake acceptor was called with (a function pointer cannot capture, so the test reads it here)
        struct AcceptCall {
            int64_t seed = -1;
            String path;
            String sprite;
            ArtGenImageSettings settings;
            int calls = 0;
        };
        AcceptCall gAccepted;

        std::expected<ArtGenAcceptAnswer, ControlError> FakeAcceptor(const ArtGenVariant& variant, StringView sprite, const ArtGenImagePlan& plan, SceneNode* /*node*/) {
            gAccepted.seed = variant.seed;
            gAccepted.path = variant.path;
            gAccepted.sprite = String(sprite);
            gAccepted.settings = plan.settings;
            ++gAccepted.calls;
            ArtGenAcceptAnswer reply;
            reply.sprite = String(sprite);
            reply.texturePath = Format("assets/artgen/{}.png", sprite);
            reply.reloadedSprites = 1;
            return reply;
        }

        /// What the fake sound acceptor was called with
        struct SoundAcceptCall {
            int64_t seed = -1;
            String path;
            ArtGenSoundTarget target;
            ArtGenSoundSettings settings;
            int calls = 0;
        };
        SoundAcceptCall gSoundAccepted;

        std::expected<ArtGenAcceptAnswer, ControlError> FakeSoundAcceptor(const ArtGenVariant& variant, const ArtGenSoundTarget& target, const ArtGenSoundSettings& settings, SceneNode* /*node*/) {
            gSoundAccepted.seed = variant.seed;
            gSoundAccepted.path = variant.path;
            gSoundAccepted.target = target;
            gSoundAccepted.settings = settings;
            ++gSoundAccepted.calls;
            ArtGenAcceptAnswer reply;
            reply.clip = target.clip.empty() ? Format("assets/artgen/{}.wav", target.name) : target.clip;
            reply.reloadedSources = 0;
            return reply;
        }

        /// What the fake model acceptor was called with
        struct ModelAcceptCall {
            int64_t seed = -1;
            String path;
            String name;
            int calls = 0;
        };
        ModelAcceptCall gModelAccepted;

        std::expected<ArtGenAcceptAnswer, ControlError> FakeModelAcceptor(const ArtGenVariant& variant, StringView name, SceneNode* /*node*/) {
            gModelAccepted.seed = variant.seed;
            gModelAccepted.path = variant.path;
            gModelAccepted.name = String(name);
            ++gModelAccepted.calls;
            ArtGenAcceptAnswer reply;
            reply.model = Format("assets/artgen/{}.glb", name);
            reply.reloadedModels = 1;
            return reply;
        }

        constexpr uint32_t kSoundRate = 22050;
        constexpr size_t kSoundFrames = 2205;
        constexpr float kSoundLevel = 0.5f;

        /// A folder the session takes as the game root, removed with the object
        class TempGame {
        public:
            TempGame() : _root(TestTempDirectory("ArtGenPanelModelTest")) {
                MakeEmptyDirectory(_root);
            }
            ~TempGame() {
                RemoveDirectory(_root);
            }
            TempGame(const TempGame&) = delete;
            TempGame& operator=(const TempGame&) = delete;

            [[nodiscard]] const Path& Root() const {
                return _root;
            }

            /// A `kSide` square PNG at @p name, opaque or with nothing drawn; its real path
            String SavePng(StringView name, bool drawn) const {
                return SavePngAt(_root / name, drawn);
            }

            /// SavePng() at a path of the caller's
            static String SavePngAt(const Path& file, bool drawn) {
                RgbaImage image = MakeSolid(kSide, kSide, kHigh, kLow, kLow);
                if (!drawn) {
                    std::fill(image.pixels.begin(), image.pixels.end(), uint8_t{0});
                }
                EXPECT_TRUE(SaveRgbaPng(file, image).has_value());
                return String(file.View());
            }

            /// A short mono tone as a WAV at @p name; its real path
            String SaveSound(StringView name, size_t frames = kSoundFrames) const {
                Vector<float> samples(frames, kSoundLevel);
                for (size_t i = 1; i < samples.size(); i += 2) {
                    samples[i] = -kSoundLevel;
                }
                const AudioFormat format{kSoundRate, 1};
                auto bytes = EncodeWav(Span<const float>(samples.data(), samples.size()), format, WavSampleFormat::Pcm16);
                EXPECT_TRUE(bytes.has_value());
                const Path file = _root / name;
                if (bytes) {
                    EXPECT_TRUE(WriteFileAtomically(file.View(), Span<const uint8_t>(bytes->data(), bytes->size())).has_value());
                }
                return String(file.View());
            }

            static constexpr uint32_t kSide = 8;

        private:
            Path _root;
        };

        /// A folder as the app's `assets` layer, where an accept would write; the layers before come back with the object
        class AppAssets {
        public:
            explicit AppAssets(const Path& folder) : _layers(CoreManager::GetFileSystem().GetMountLayers(MountPoints::assets)) {
                EXPECT_TRUE(CoreManager::GetFileSystem().Mount(MountPoints::assets, folder));
            }
            ~AppAssets() {
                CoreManager::GetFileSystem().Unmount(MountPoints::assets);
                for (const Path& layer : _layers) {
                    EXPECT_TRUE(CoreManager::GetFileSystem().Mount(MountPoints::assets, layer));
                }
            }
            AppAssets(const AppAssets&) = delete;
            AppAssets& operator=(const AppAssets&) = delete;

        private:
            Vector<Path> _layers;
        };

        /// A game folder mounted under a virtual path, so the resource manager loads the sound variants from it as the editor does from the service's
        /// folder
        class SoundFolder {
        public:
            SoundFolder() {
                EXPECT_TRUE(CoreManager::GetFileSystem().Mount(kMount, _game.Root()));
            }
            ~SoundFolder() {
                CoreManager::GetResourceManager().ClearCache();
                CoreManager::GetFileSystem().Unmount(kMount);
            }
            SoundFolder(const SoundFolder&) = delete;
            SoundFolder& operator=(const SoundFolder&) = delete;

            /// A tone at @p name; its virtual path
            String Save(StringView name, size_t frames = kSoundFrames) const {
                _game.SaveSound(name, frames);
                return Format("{}/{}", kMount.ToStringView(), name);
            }

        private:
            static inline const PoolString kMount = "artgen_panel_sounds"_intern;
            TempGame _game;
        };

    }  // namespace

    /// The Generate panel's model over a session, a control service and a clock of its own; the bridge and the control API's start are fakes
    class ArtGenPanelModelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        ArtGenPanelModelTest() : session([this] { return now; }) {}

        void SetUp() override {
            ArtGenPanelServices services;
            services.session = &session;
            services.control = &service;
            services.controlStatus = [this] { return control; };
            services.clock = [this] { return now; };
            services.launchBridge = [this](uint16_t port, String& error) {
                launchedPorts.push_back(port);
                error = launchError;
                return launchError.empty();
            };
            services.startControl = [this] { ++controlStarts; };
            model.SetServices(std::move(services));
            model.Initialize();
            session.SetAppRoot(appRoot.Root().View());
        }

        /// One control call through the service, as the bridge makes it
        ControlReply Call(StringView method, StringView params = "{}") {
            ControlReply response;
            bool answered = false;
            service.Post(MakeRequestText(++_nextId, method, params), [&](const String& reply) {
                response = ControlReply(StringView(reply.c_str(), reply.size()));
                answered = true;
            });
            for (int frame = 0; !answered && frame < kFrameGuard; ++frame) {
                service.Drain();
                service.EndFrame();
            }
            return response;
        }

        ControlReply Call(StringView method, const char* params) {
            return Call(method, StringView(params));
        }

        ControlReply Call(StringView method, const String& params) {
            return Call(method, StringView(params.c_str(), params.size()));
        }

        bool Run(PoolString command, StringView argument) {
            return model.RunCommand(command.ToStringView(), argument);
        }

        const ArtGenServiceView& Service() {
            model.Update();
            return model.GetView().service;
        }

        const ArtGenSetupView& SetupView() {
            model.Update();
            return model.GetView().setup;
        }

        const ArtGenPresetView& Preset() {
            model.Update();
            return model.GetView().preset;
        }

        const ArtGenPresetRefView& PresetRef() {
            model.Update();
            return model.GetView().presetRef;
        }

        /// The view's preset section, written as the panel's controls write it; the next `Update` applies it
        ArtGenPresetView& Edit() {
            return model.GetMutableView().preset;
        }

        const ArtGenRunView& RunView() {
            model.Update();
            return model.GetView().run;
        }

        const ArtGenRefView& Ref() {
            model.Update();
            return model.GetView().ref;
        }

        const ArtGenAcceptView& Accept() {
            model.Update();
            return model.GetView().accept;
        }

        /// A run of the preset `wood` to its end with images at the paths @p files, seeds 1, 2, ...; its id
        uint32_t RunWithImages(const Vector<String>& files) {
            const uint32_t id = Require(session.Request("wood", "White Knight", static_cast<int32_t>(files.size()), Optional<int64_t>(1)));
            Call("artgen_poll", kCatalogPoll);
            for (size_t i = 0; i < files.size(); ++i) {
                Call("artgen_image", Report(id, Format(R"("path":"{}","seed":{})", files[i], i + 1)));
            }
            Call("artgen_done", Report(id, R"("status":"ok")"));
            return id;
        }

        static int32_t ModeRow(StringView mode) {
            for (size_t i = 0; i < kArtGenReferenceModes.size(); ++i) {
                if (kArtGenReferenceModes[i].mode == mode) {
                    return static_cast<int32_t>(i);
                }
            }
            return -1;
        }

        /// A run of the preset `wood` to its end with the sound variants at @p files, seeds 1, 2, ...
        void RunWithSounds(const Vector<String>& files) {
            const uint32_t id = Require(session.Request("wood", "Knight Move", static_cast<int32_t>(files.size()), Optional<int64_t>(1)));
            Call("artgen_poll", kCatalogPoll);
            for (size_t i = 0; i < files.size(); ++i) {
                Call("artgen_image", Report(id, Format(R"("kind":"audio","path":"{}","seed":{})", files[i], i + 1)));
            }
            Call("artgen_done", Report(id, R"("status":"ok")"));
        }

        /// A run of @p preset to its end with one variant of @p seed at @p file; @p keep: beside the variants of the run before
        void RunOne(StringView subject, StringView file, int64_t seed, bool keep, StringView kind = "image", StringView preset = "wood", StringView poll = kCatalogPoll) {
            const uint32_t id = Require(session.Request(preset, subject, 1, Optional<int64_t>(seed), keep));
            Call("artgen_poll", poll);
            Call("artgen_image", Report(id, Format(R"("kind":"{}","path":"{}","seed":{})", kind, file, seed)));
            Call("artgen_done", Report(id, R"("status":"ok")"));
        }

        const ArtGenSoundAcceptView& SoundAccept() {
            model.Update();
            return model.GetView().soundAccept;
        }

        /// A click of the variants slot on the tile of @p seed, applied at the end of the frame
        void Pick(int64_t seed) {
            model.Update();
            model.NotePick(seed);
            model.EndUpdate();
        }

        /// The service listed the catalog and the model loaded its first preset
        void Catalog() {
            Call("artgen_poll", kCatalogPoll);
            model.Update();
        }

        void Listen() {
            control.listening = true;
            control.port = kPort;
        }

        double now = 100.0;
        ControlServerStatus control;
        Vector<uint16_t> launchedPorts;
        String launchError;
        int controlStarts = 0;
        ControlService service;
        // Not TempGame's prefix: that is the same folder, which TempGame clears. Declared before the session, so removed after it
        TestTempFolder appRoot{"artgen_panel_root"};
        ArtGenSession session;
        ArtGenPanelModel model;

    private:
        int64_t _nextId = 0;
    };

    TEST_F(ArtGenPanelModelTest, StartWithTheControlApiOffTurnsItOnAndStartsTheBridgeOnceItListens) {
        EXPECT_EQ(Service().line, ArtGenServiceLine::ControlOff);
        EXPECT_TRUE(Service().canStart);
        EXPECT_FALSE(Service().controlFailed);

        EXPECT_TRUE(Run(EditorCommandIds::kArtGenService, ArtGenPanelArgs::kStart));
        EXPECT_EQ(controlStarts, 1);
        EXPECT_TRUE(launchedPorts.empty());
        EXPECT_TRUE(Service().controlFailed) << "the control API is still off: the line says it did not start";

        Listen();
        EXPECT_EQ(Service().line, ArtGenServiceLine::Starting);
        ASSERT_EQ(launchedPorts.size(), 1u);
        EXPECT_EQ(launchedPorts[0], kPort);
        EXPECT_FALSE(Service().canStart);
        model.Update();
        EXPECT_EQ(launchedPorts.size(), 1u) << "the bridge starts once";
    }

    TEST_F(ArtGenPanelModelTest, ABridgeThatDoesNotPollInTimeSaysSoWithThePort) {
        Listen();
        EXPECT_EQ(Service().line, ArtGenServiceLine::NotConnected);
        EXPECT_EQ(Service().byHandText, Format("Or by hand: python engine/tools/artgen/artgen_bridge.py --port {}", kPort));

        Run(EditorCommandIds::kArtGenService, ArtGenPanelArgs::kStart);
        EXPECT_EQ(Service().line, ArtGenServiceLine::Starting);
        now += ArtGenPanelModel::kBridgeStartSeconds;
        EXPECT_EQ(Service().line, ArtGenServiceLine::NotConnected);
        EXPECT_TRUE(Service().canStart);
        EXPECT_NE(Service().byHandText.find("It did not connect"), String::npos);
        EXPECT_NE(Service().byHandText.find(Format("--port {}", kPort)), String::npos);
    }

    TEST_F(ArtGenPanelModelTest, ABridgeThatCannotStartShowsWhy) {
        Listen();
        launchError = "no python";
        Run(EditorCommandIds::kArtGenService, ArtGenPanelArgs::kStart);
        EXPECT_EQ(Service().line, ArtGenServiceLine::NotConnected);
        EXPECT_FALSE(Service().bridgeError.empty());
        EXPECT_EQ(Service().bridgeError, "no python");
        EXPECT_EQ(Service().byHandText.find("It did not connect"), String::npos);
    }

    TEST_F(ArtGenPanelModelTest, APollingServiceShowsItsGeneratorReadyOrWhyNot) {
        Listen();
        Run(EditorCommandIds::kArtGenService, ArtGenPanelArgs::kStart);
        Call("artgen_poll", kReadyPoll);
        EXPECT_EQ(Service().line, ArtGenServiceLine::Ready);
        EXPECT_EQ(Service().statusText, "Service ready (fake)");
        EXPECT_EQ(Service().statusStyle, PanelTextStyle::Success);
        EXPECT_TRUE(Service().reason.empty());
        EXPECT_FALSE(Service().startedHere);

        Call("artgen_poll", kNotInstalledPoll);
        EXPECT_EQ(Service().line, ArtGenServiceLine::NotReady);
        EXPECT_EQ(Service().statusText, "Generator not_installed");
        EXPECT_EQ(Service().statusStyle, PanelTextStyle::Warning);
        EXPECT_FALSE(Service().reason.empty());
        EXPECT_EQ(Service().reason, "no ComfyUI under D:/ComfyUI");

        Call("artgen_poll", kStartedHerePoll);
        EXPECT_TRUE(Service().startedHere);

        now += ArtGenSession::kServiceTimeoutSeconds + 1.0;
        EXPECT_EQ(Service().line, ArtGenServiceLine::NotConnected) << "a service that stopped polling is gone, and the start window is over";
    }

    TEST_F(ArtGenPanelModelTest, DisconnectAsksTheServiceToStop) {
        Listen();
        Call("artgen_poll", kReadyPoll);
        EXPECT_TRUE(Run(EditorCommandIds::kArtGenService, ArtGenPanelArgs::kDisconnect));
        EXPECT_TRUE(BoolOf(Call("artgen_poll", kReadyPoll).Result(), "shutdown").value_or(false));
    }

    TEST_F(ArtGenPanelModelTest, ThePlanListsItsStepsWithTheirLicencesAndInstallShowsProgress) {
        Listen();
        Call("artgen_poll", kNotInstalledPoll);
        EXPECT_TRUE(SetupView().notInstalled);
        EXPECT_TRUE(SetupView().canAct);

        EXPECT_TRUE(Run(EditorCommandIds::kArtGenSetup, ArtGenPanelArgs::kPlan));
        EXPECT_TRUE(SetupView().busy);
        EXPECT_EQ(SetupView().doing, "Looking at this machine...");
        EXPECT_FALSE(SetupView().cancelShown);
        const uint32_t plan = session.GetSetup().id;
        Call("artgen_poll", kNotInstalledPoll);
        Call("artgen_setup_report", Report(plan, R"("downloadBytes":6500000000,"event":"plan","platform":"windows-nvidia","root":"D:/ComfyUI","steps":[)"
                                                 R"({"dest":"D:/ComfyUI/models","licence":"OpenRAIL++-M","size":6500000000,"state":"download","what":"sd_xl_base"},)"
                                                 R"({"state":"install","what":"ComfyUI"}])"));
        Call("artgen_setup_report", Report(plan, R"("event":"done","ok":true)"));
        ASSERT_TRUE(SetupView().planShown);
        EXPECT_FALSE(SetupView().notInstalled);
        EXPECT_EQ(SetupView().platformText.find("This machine: windows-nvidia."), 0u);
        EXPECT_EQ(SetupView().rootText, "Into D:/ComfyUI:");
        ASSERT_EQ(SetupView().plan.size(), 2u);
        EXPECT_EQ(SetupView().plan[0].what, "sd_xl_base");
        EXPECT_EQ(SetupView().plan[0].size, "6.50 GB");
        EXPECT_EQ(SetupView().plan[0].tooltip, "Licence: OpenRAIL++-M\nD:/ComfyUI/models");
        EXPECT_EQ(SetupView().plan[1].tooltip, "") << "a step without a licence has no tooltip";
        EXPECT_EQ(SetupView().plan[1].size, "");
        EXPECT_TRUE(SetupView().fromSource);
        EXPECT_EQ(SetupView().downloadSize, "6.5 GB");

        Run(EditorCommandIds::kArtGenSetup, ArtGenPanelArgs::kInstall);
        const uint32_t install = session.GetSetup().id;
        Call("artgen_poll", kNotInstalledPoll);
        Call("artgen_setup_report", Report(install, R"("done":2000000,"event":"progress","total":8000000)"));
        EXPECT_TRUE(SetupView().busy);
        EXPECT_TRUE(SetupView().hasProgress);
        EXPECT_FLOAT_EQ(SetupView().progress, 0.25f);
        EXPECT_EQ(SetupView().progressText, "2 / 8 MB");
        EXPECT_TRUE(SetupView().cancelShown);
        EXPECT_FALSE(SetupView().cancelRequested);

        Run(EditorCommandIds::kArtGenSetup, ArtGenPanelArgs::kCancel);
        EXPECT_TRUE(SetupView().cancelRequested);
        Call("artgen_setup_report", Report(install, R"("error":"the download stopped","event":"done","ok":false)"));
        EXPECT_FALSE(SetupView().busy);
        EXPECT_TRUE(SetupView().failed);
        EXPECT_EQ(SetupView().error, "the download stopped");
    }

    TEST_F(ArtGenPanelModelTest, ADoneStartSaysWhatItDidAndARefusedRequestShowsWhy) {
        Listen();
        Call("artgen_poll", R"({"generator":"fake","state":"not_running"})");
        EXPECT_TRUE(SetupView().notRunning);
        Run(EditorCommandIds::kArtGenSetup, ArtGenPanelArgs::kStart);
        const uint32_t start = session.GetSetup().id;
        Call("artgen_poll", kReadyPoll);
        Call("artgen_setup_report", Report(start, R"("event":"log","text":"ComfyUI is already running: used as it is")"));
        Call("artgen_setup_report", Report(start, R"("event":"done","ok":true)"));
        EXPECT_FALSE(SetupView().doneLog.empty());
        EXPECT_EQ(SetupView().doneLog, "ComfyUI is already running: used as it is");

        ASSERT_TRUE(session.Request("wood", "queen", 1, Optional<int64_t>(1)).has_value());
        EXPECT_FALSE(SetupView().canAct) << "Set up and Start are off while a run is in work";
        Run(EditorCommandIds::kArtGenSetup, ArtGenPanelArgs::kStop);
        EXPECT_FALSE(SetupView().setupError.empty());
        EXPECT_FALSE(SetupView().setupError.empty());

        Run(EditorCommandIds::kArtGenSetup, ArtGenPanelArgs::kDismiss);
        EXPECT_TRUE(SetupView().setupError.empty());
        EXPECT_TRUE(SetupView().doneLog.empty()) << "Not now forgets the finished action";
    }

    TEST_F(ArtGenPanelModelTest, AnUnknownArgumentOrCommandDoesNothing) {
        Listen();
        Call("artgen_poll", kNotInstalledPoll);
        EXPECT_TRUE(Run(EditorCommandIds::kArtGenSetup, "explode"));
        EXPECT_TRUE(Run(EditorCommandIds::kArtGenService, ""));
        EXPECT_FALSE(SetupView().busy);
        EXPECT_TRUE(launchedPorts.empty());
        EXPECT_EQ(controlStarts, 0);
        EXPECT_FALSE(Run(EditorCommandIds::kViewGenerate, ArtGenPanelArgs::kStart)) << "the panel's own toggle is the widget's";
    }

    TEST_F(ArtGenPanelModelTest, ASteadyUpdateAllocatesNothing) {
        Listen();
        Call("artgen_poll", kNotInstalledPoll);
        Run(EditorCommandIds::kArtGenSetup, ArtGenPanelArgs::kPlan);
        model.Update();
        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kSteadyFrames; ++frame) {
                model.Update();
            }
        });
    }

    TEST_F(ArtGenPanelModelTest, TheFirstPresetThatLoadsIsShownAndABrokenOneCannotBePicked) {
        EXPECT_EQ(Preset().preview, "(no preset)");
        EXPECT_TRUE(Preset().noList);
        Catalog();
        EXPECT_FALSE(Preset().noList);
        EXPECT_EQ(Preset().index, 0);
        EXPECT_EQ(Preset().name, "wood");
        EXPECT_EQ(Preset().title, "Wood");
        EXPECT_EQ(Preset().prompt, "carved {subject}");
        EXPECT_EQ(Preset().preview, "wood");
        EXPECT_TRUE(Preset().savedHere);
        ASSERT_EQ(Preset().rows.size(), 4u);
        EXPECT_NE(Preset().rows[1].label.find(", engine"), String::npos);
        EXPECT_FALSE(Preset().rows[2].enabled);
        EXPECT_EQ(Preset().rows[2].tooltip, "no workflow 'x'");
        EXPECT_TRUE(Preset().rows[0].tooltip.empty());

        Edit().index = 2;
        EXPECT_EQ(Preset().index, 0) << "a broken preset is never loaded";
        EXPECT_EQ(Preset().name, "wood");
    }

    TEST_F(ArtGenPanelModelTest, PickingAnotherPresetDropsTheEditsAndPickingTheSameKeepsThem) {
        Catalog();
        Edit().title = "Carved";
        EXPECT_TRUE(Preset().dirty);
        EXPECT_EQ(Preset().preview, "wood *");
        EXPECT_EQ(Preset().stateText, "unsaved changes");
        EXPECT_FALSE(Preset().savedHere);

        Edit().index = 0;
        EXPECT_EQ(Preset().title, "Carved") << "the current one picked again changes nothing";

        Edit().index = 1;
        EXPECT_EQ(Preset().name, "sprite");
        EXPECT_EQ(Preset().title, "Sprite");
        EXPECT_FALSE(Preset().dirty);
        EXPECT_TRUE(Preset().engineStarter);
    }

    TEST_F(ArtGenPanelModelTest, ATypedNamePastTheFormIsCutAtACharacterBoundary) {
        Catalog();
        const size_t limit = ArtGenPresetForm::kNameSize - 1;
        // The two bytes of U+00E9 would straddle the limit: the whole character goes
        Edit().name = String(limit - 1, 'a') + "\xC3\xA9";
        EXPECT_EQ(Preset().name, String(limit - 1, 'a'));
        EXPECT_EQ(StringView(model.GetForm().name), StringView(Preset().name));
        EXPECT_EQ(Preset().preview, String(limit - 1, 'a') + " *");
    }

    TEST_F(ArtGenPanelModelTest, NewDuplicateAndRevert) {
        Catalog();
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kDuplicate);
        EXPECT_EQ(Preset().stateText, "not saved yet");
        EXPECT_TRUE(Preset().dirty);
        EXPECT_FALSE(Preset().canRevert) << "a copy has no saved file to go back to";
        EXPECT_EQ(Preset().prompt, "carved {subject}");

        Edit().index = 0;
        Preset();
        Edit().prompt = "burnt {subject}";
        EXPECT_TRUE(Preset().canRevert);
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kRevert);
        EXPECT_EQ(Preset().prompt, "carved {subject}");
        EXPECT_FALSE(Preset().dirty);

        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kNew);
        EXPECT_EQ(Preset().workflowPreview, "sdxl_basic");
        EXPECT_EQ(Preset().index, -1);
        EXPECT_NE(Preset().prompt, "carved {subject}") << "a command's change is never undone by the view made before it";
    }

    TEST_F(ArtGenPanelModelTest, SaveWritesTheGamesFileAndSaveAsTakesAValidName) {
        const Path root = TestTempDirectory("ArtGenPanelModelTest");
        MakeEmptyDirectory(root);
        session.SetAppRoot(root.View());
        Catalog();
        Edit().index = 1;
        EXPECT_TRUE(Preset().engineStarter);
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kSave);
        EXPECT_FALSE(Preset().message.empty());
        EXPECT_EQ(Preset().messageStyle, PanelTextStyle::Success);
        EXPECT_TRUE(Preset().savedHere) << "an engine starter saved is the game's own";
        EXPECT_FALSE(Preset().engineStarter);
        EXPECT_TRUE(PathExists(root / "artgen" / "presets" / "sprite.json"));

        Run(EditorCommandIds::kArtGenSaveAsOpened, "");
        EXPECT_EQ(Preset().saveAsName, "sprite");
        EXPECT_TRUE(Preset().saveAsValid);
        Edit().saveAsName = "bad name!";
        EXPECT_FALSE(Preset().saveAsValid);
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kSaveAs);
        EXPECT_FALSE(PathExists(root / "artgen" / "presets" / "bad name!.json"));

        Edit().saveAsName = "sprite_two";
        Preset();
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kSaveAs);
        EXPECT_EQ(Preset().name, "sprite_two");
        EXPECT_TRUE(PathExists(root / "artgen" / "presets" / "sprite_two.json"));
        RemoveDirectory(root);
    }

    TEST_F(ArtGenPanelModelTest, ALongPromptIsNeitherCutNorSentAsADraft) {
        // Past what a panel input holds, two bytes a letter
        String prompt = "{subject} ";
        for (int letter = 0; letter < 1500; ++letter) {
            prompt += "\xD0\xB6";
        }
        const String poll = Format(R"({{"generator":"fake","presets":[{{"name":"long","preset":{{"preset":1,"prompt":"{}","workflow":"sdxl_basic"}},"source":"app","title":"long"}}],"state":"ready",)"
                                   R"("workflows":[{{"inputs":{{}},"name":"sdxl_basic","source":"engine"}}]}})",
                                   prompt);
        Call("artgen_poll", StringView(poll));
        EXPECT_EQ(Preset().prompt, prompt);
        EXPECT_FALSE(Preset().dirty);
        const JsonDoc written{StringView(model.GetForm().ToJsonText())};
        EXPECT_EQ(StringOf(written.Root(), "prompt"), prompt);

        model.GetMutableView().run.subject = "queen";
        model.Update();
        Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kGenerate);
        const ControlReply reply = Call("artgen_poll", StringView(poll));
        const JsonView request = Require(reply.Result().Find("request"));
        EXPECT_EQ(StringOf(request, "preset"), "long") << "the saved preset goes by name";
    }

    TEST_F(ArtGenPanelModelTest, NewAndDuplicateTakeANameNoPresetHas) {
        const Path root = TestTempDirectory("ArtGenPanelModelTest");
        MakeEmptyDirectory(root);
        session.SetAppRoot(root.View());
        Catalog();
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kNew);
        EXPECT_EQ(Preset().name, "new_preset");
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kSave);
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kNew);
        EXPECT_EQ(Preset().name, "new_preset_2");

        // A file the list does not have yet, in other letters
        WriteFile(root / "artgen" / "presets" / "Wood_Copy.json", "{}");
        Edit().index = 0;
        Preset();
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kDuplicate);
        EXPECT_EQ(Preset().name, "wood_copy_2");

        Edit().name = String(ArtGenPresetForm::kNameSize - 1, 'n');
        Preset();
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kDuplicate);
        EXPECT_EQ(Preset().name, String(ArtGenPresetForm::kNameSize - 6, 'n') + "_copy");
        RemoveDirectory(root);
    }

    TEST_F(ArtGenPanelModelTest, SaveOverAnotherPresetWritesOnlyTheSecondTime) {
        const Path root = TestTempDirectory("ArtGenPanelModelTest");
        MakeEmptyDirectory(root);
        session.SetAppRoot(root.View());
        Catalog();
        const Path wood = root / "artgen" / "presets" / "wood.json";
        MakeDirectory(wood.Parent());
        WriteFile(wood, "old");
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kNew);
        Preset();
        Edit().name = "wood";
        Preset();
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kSave);
        EXPECT_EQ(ReadFile(wood), "old");
        EXPECT_EQ(Preset().messageStyle, PanelTextStyle::Error);
        EXPECT_NE(Preset().message.find("already exists"), String::npos);

        // An edit between the two clicks asks again
        Edit().prompt = "burnt {subject}";
        Preset();
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kSave);
        EXPECT_EQ(ReadFile(wood), "old");

        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kSave);
        EXPECT_NE(ReadFile(wood).find("burnt"), String::npos) << ReadFile(wood).c_str();
        EXPECT_TRUE(Preset().savedHere);
        RemoveDirectory(root);
    }

    TEST_F(ArtGenPanelModelTest, TheWorkflowListLeavesTheReferenceVariantOutAndAPickSetsIt) {
        Catalog();
        ASSERT_EQ(Preset().workflows.size(), 2u);
        EXPECT_EQ(Preset().workflows[0].label.find("sdxl_basic  ("), 0u);
        EXPECT_FALSE(Preset().workflows[1].enabled);
        EXPECT_EQ(Preset().workflows[1].tooltip, "no inputs");
        EXPECT_EQ(Preset().workflowIndex, 0);
        EXPECT_FALSE(Preset().unknownWorkflow);

        Edit().workflowIndex = 1;
        EXPECT_EQ(Preset().workflowPreview, "sdxl_basic") << "a broken workflow is never set";
    }

    TEST_F(ArtGenPanelModelTest, TheSizeShowsTheWorkflowsDefaultsUntilSetAndResets) {
        Catalog();
        EXPECT_TRUE(Preset().hasSize);
        EXPECT_EQ(Preset().width, 1024);
        EXPECT_EQ(Preset().height, 768);
        EXPECT_FALSE(Preset().sizeOverridden);

        Edit().width = ArtGenPresetForm::kMaxImageSide + 1;
        EXPECT_EQ(Preset().width, ArtGenPresetForm::kMaxImageSide);
        EXPECT_EQ(Preset().height, 768);
        EXPECT_TRUE(Preset().sizeOverridden);
        EXPECT_TRUE(Preset().dirty);

        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kResetSize);
        EXPECT_EQ(Preset().width, 1024);
        EXPECT_FALSE(Preset().sizeOverridden);
    }

    TEST_F(ArtGenPanelModelTest, TheAcceptSettingsAreTheFormsAndDefaultsDropThem) {
        Catalog();
        const ArtGenImageSettingsView& accept = Preset().accept;
        EXPECT_EQ(accept.maxSizes.size(), ArtGenImageSettings::kMaxSizeOptions.size());
        EXPECT_EQ(accept.maxSizes[0], "original size");
        EXPECT_FALSE(accept.overridden);

        Edit().accept.trim = false;
        Edit().accept.maxSizeIndex = 0;
        Edit().accept.padding = ArtGenImageSettings::kMaxPadding + 5;
        Preset();
        EXPECT_FALSE(model.GetForm().GetImageAccept().trim);
        EXPECT_EQ(model.GetForm().GetImageAccept().maxSize, 0);
        EXPECT_EQ(model.GetForm().GetImageAccept().padding, ArtGenImageSettings::kMaxPadding);
        EXPECT_TRUE(Preset().accept.overridden);
        EXPECT_EQ(Preset().accept.maxSizeText, "original size");

        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kAcceptDefaults);
        EXPECT_FALSE(Preset().accept.overridden);
        EXPECT_TRUE(Preset().accept.trim);
        EXPECT_EQ(Preset().accept.maxSizeText, "256 px");
    }

    TEST_F(ArtGenPanelModelTest, ThePresetsReferenceTakesTheSlotChangesModeAndWeightAndIsRemoved) {
        Catalog();
        EXPECT_FALSE(PresetRef().has);
        EXPECT_FALSE(PresetRef().canTake);
        session.SetReferenceSlot(ArtGenReferenceOfSprite("knight", "style"));
        EXPECT_TRUE(PresetRef().canTake);
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kTakeSlot);
        ASSERT_TRUE(PresetRef().has);
        EXPECT_EQ(PresetRef().mode, "style");
        EXPECT_EQ(PresetRef().modeTip, String(ArtGenReferenceModeOf("style").tip));
        EXPECT_FLOAT_EQ(PresetRef().weight, static_cast<float>(ArtGenReferenceDefaultWeight("style")));
        EXPECT_FALSE(PresetRef().imageTip.empty());

        model.GetMutableView().presetRef.weight = 0.9f;
        PresetRef();
        EXPECT_NEAR(model.GetForm().GetReference()->weight.value_or(0.0), 0.9, 1e-6);

        model.GetMutableView().presetRef.modeIndex = 0;
        EXPECT_EQ(PresetRef().mode, "init");
        EXPECT_FALSE(model.GetForm().GetReference()->weight.has_value()) << "a mode change drops the weight";
        EXPECT_FLOAT_EQ(PresetRef().weight, static_cast<float>(ArtGenReferenceDefaultWeight("init")));

        EXPECT_TRUE(PresetRef().canRemove);
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kRemoveReference);
        EXPECT_FALSE(PresetRef().has);
        EXPECT_FALSE(PresetRef().canRemove);
    }

    TEST_F(ArtGenPanelModelTest, ASaveOfAPresetThatTookAPictureFromOutsideTheAppNamesItAndWritesNothing) {
        Catalog();
        const TestTempFolder other{"artgen_panel_other"};
        const String outside = String((other.Root() / "a.png").View());
        session.SetReferenceSlot(ArtGenReference{String("init"), outside});
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kTakeSlot);
        ASSERT_TRUE(PresetRef().has);

        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kSaveAs);
        model.GetMutableView().preset.saveAsName = "outside";
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kSaveAs);
        EXPECT_EQ(Preset().messageStyle, PanelTextStyle::Error);
        EXPECT_NE(Preset().message.find(outside), String::npos) << Preset().message.c_str();
        EXPECT_FALSE(IsRegularFile((appRoot.Root() / "artgen" / "presets" / "outside.json").View()));
    }

    TEST_F(ArtGenPanelModelTest, TheFurtherPicturesOfAReferenceAreCountedAndAnotherModeDropsThem) {
        Catalog();
        ArtGenReference style = ArtGenReferenceOfSprite("knight", kArtGenReferenceStyleMode);
        style.moreImages = {"assets/artgen/rook.png", "assets/artgen/king.png"};
        session.SetReferenceSlot(style);
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kTakeSlot);
        EXPECT_EQ(Ref().name, "knight.png +2 more");
        EXPECT_FALSE(PresetRef().moreText.empty());
        EXPECT_NE(PresetRef().moreText.find('2'), String::npos);

        // A weight edit is of the same style, so the pictures stay
        model.GetMutableView().presetRef.weight = 0.9f;
        model.GetMutableView().ref.weight = 0.9f;
        model.Update();
        EXPECT_EQ(session.GetReferenceSlot()->moreImages, style.moreImages);
        EXPECT_EQ(model.GetForm().GetReference()->moreImages, style.moreImages);

        model.GetMutableView().presetRef.modeIndex = 0;
        model.GetMutableView().ref.modeIndex = 0;
        model.Update();
        EXPECT_TRUE(session.GetReferenceSlot()->moreImages.empty());
        EXPECT_TRUE(model.GetForm().GetReference()->moreImages.empty());
        EXPECT_EQ(Ref().name, "knight.png");
        EXPECT_TRUE(PresetRef().moreText.empty());
        EXPECT_TRUE(PresetRef().moreText.empty());
    }

    TEST_F(ArtGenPanelModelTest, AnUnreadableReferenceCanOnlyBeRemoved) {
        Catalog();
        Edit().index = 3;
        EXPECT_EQ(Preset().name, "odd");
        EXPECT_TRUE(PresetRef().unreadable);
        EXPECT_FALSE(PresetRef().has);
        EXPECT_TRUE(PresetRef().canRemove);
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kRemoveReference);
        EXPECT_FALSE(PresetRef().unreadable);
    }

    TEST_F(ArtGenPanelModelTest, TheSettingsFollowTheProviderAndAnotherOneDropsWhatItCannotTake) {
        Call("artgen_poll", kProvidersPoll);
        EXPECT_TRUE(Preset().choosesProvider);
        EXPECT_EQ(Preset().providerIndex, 0);
        EXPECT_EQ(Preset().providerPreview, "ComfyUI");
        EXPECT_TRUE(Preset().usesWorkflows);
        EXPECT_TRUE(Preset().takesNegative);
        EXPECT_TRUE(Preset().hasSettings);
        EXPECT_TRUE(Preset().hasSize);
        EXPECT_FALSE(Preset().hasSizeList) << "any size: the two numbers";

        Edit().providerIndex = 1;
        EXPECT_EQ(Preset().providerPreview, "Gemini");
        EXPECT_FALSE(Preset().usesWorkflows);
        EXPECT_FALSE(Preset().unknownWorkflow);
        EXPECT_FALSE(Preset().takesNegative);
        EXPECT_TRUE(Preset().hasSettings);
        ASSERT_TRUE(Preset().hasSizeList);
        EXPECT_EQ(Preset().sizes, (Vector<String>{"1024 x 1024", "2048 x 2048"}));
        EXPECT_EQ(Preset().sizeIndex, 0) << "the unlisted size went with the switch: the provider's default shows";
        EXPECT_FALSE(Preset().sizeOverridden);
        EXPECT_TRUE(Preset().dirty);
        EXPECT_TRUE(model.GetForm().GetWorkflow().empty());
        EXPECT_TRUE(model.GetForm().negative.empty());
        EXPECT_TRUE(model.GetForm().GetParams().empty()) << "the provider has no input 'steps'";

        Edit().sizeIndex = 1;
        EXPECT_EQ(Preset().sizePreview, "2048 x 2048");
        EXPECT_TRUE(Preset().sizeOverridden);
        EXPECT_EQ(model.GetForm().width, 2048);
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kResetSize);
        EXPECT_EQ(Preset().sizeIndex, 0);

        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kRevert);
        EXPECT_EQ(Preset().providerIndex, 0);
        EXPECT_EQ(Preset().negative, "blurry");
        EXPECT_FALSE(Preset().dirty);
    }

    TEST_F(ArtGenPanelModelTest, AProviderTheServiceDoesNotDescribeHidesNothingItCannotJudge) {
        Catalog();
        EXPECT_FALSE(Preset().choosesProvider) << "a service that lists no providers";
        EXPECT_TRUE(Preset().usesWorkflows);
        EXPECT_TRUE(Preset().takesNegative);
        EXPECT_TRUE(PresetRef().hasWeight);
        EXPECT_TRUE(Ref().hasWeight);
        for (const ArtGenComboRow& row : Ref().modes) {
            EXPECT_TRUE(row.enabled);
        }
    }

    TEST_F(ArtGenPanelModelTest, AProviderWithoutWeightsGetsTheSlotWithoutItsWeightAndTheModesItLacksAreOff) {
        Call("artgen_poll", kProvidersPoll);
        ArtGenReference slot = ArtGenReferenceOfSprite("knight", "style");
        slot.weight = 0.5;
        slot.moreImages = {"a.png", "b.png", "c.png"};
        session.SetReferenceSlot(slot);
        EXPECT_TRUE(Ref().hasWeight);
        EXPECT_TRUE(Ref().modes[ModeRow("structure")].enabled);

        Edit().index = 1;
        EXPECT_EQ(Preset().name, "cloud");
        EXPECT_FALSE(Preset().dirty);
        EXPECT_FALSE(Ref().hasWeight) << "the section follows the form's provider";
        EXPECT_FALSE(PresetRef().hasWeight);
        EXPECT_TRUE(Ref().modes[ModeRow("style")].enabled);
        EXPECT_FALSE(Ref().modes[ModeRow("structure")].enabled);
        EXPECT_FALSE(PresetRef().modes[ModeRow("structure")].enabled);

        model.GetMutableView().run.subject = "queen";
        model.Update();
        Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kGenerate);
        const ArtGenReference sent = Require(session.GetRun().reference);
        EXPECT_FALSE(sent.weight.has_value());
        EXPECT_EQ(sent.moreImages, slot.moreImages) << "how many pictures go is the service's to check";
        EXPECT_EQ(session.GetReferenceSlot(), Optional<ArtGenReference>(slot)) << "the slot keeps its weight";

        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kTakeSlot);
        const ArtGenReference taken = Require(model.GetForm().GetReference());
        EXPECT_FALSE(taken.weight.has_value());
        EXPECT_EQ(taken.moreImages, (Vector<String>{"a.png", "b.png"})) << "the preset holds what the provider takes";

        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kRemoveReference);
        session.SetReferenceSlot(ArtGenReferenceOfSprite("knight", "structure"));
        EXPECT_FALSE(PresetRef().canTake) << "the provider has no such mode";
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kTakeSlot);
        EXPECT_FALSE(model.GetForm().GetReference().has_value());
    }

    TEST_F(ArtGenPanelModelTest, ADraftOfACloudProviderGoesWithoutAWorkflowAndWithoutAWeight) {
        Call("artgen_poll", kProvidersPoll);
        ArtGenReference slot = ArtGenReferenceOfSprite("knight", "init");
        slot.weight = 0.5;
        session.SetReferenceSlot(slot);
        Preset();
        Edit().providerIndex = 1;
        Preset();
        model.GetMutableView().run.subject = "queen";
        model.Update();
        Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kGenerate);

        const ControlReply poll = Call("artgen_poll", kProvidersPoll);
        const JsonView request = Require(poll.Result().Find("request"));
        const JsonView preset = Require(request.Find("preset"));
        EXPECT_EQ(StringOf(preset, "provider"), "gemini");
        EXPECT_FALSE(preset.Find("workflow").has_value());
        EXPECT_FALSE(preset.Find("negative").has_value());
        EXPECT_FALSE(Require(request.Find("reference")).Find("weight").has_value());
    }

    TEST_F(ArtGenPanelModelTest, TheServiceLineIsOfTheFormsProviderAndOnlyALocalOneIsSetUp) {
        Listen();
        Call("artgen_poll", kPaidPoll);
        EXPECT_EQ(Service().statusText, "Generator not_installed");
        EXPECT_EQ(Service().reason, "no ComfyUI");
        EXPECT_TRUE(Service().localSetup);
        EXPECT_TRUE(SetupView().notInstalled);
        EXPECT_FALSE(SetupView().blocked);

        Edit().index = 1;
        EXPECT_EQ(Service().line, ArtGenServiceLine::Ready) << "the line follows the preset picked";
        EXPECT_EQ(Service().statusText, "Gemini ready");
        EXPECT_TRUE(Service().reason.empty());
        EXPECT_FALSE(Service().localSetup);
        EXPECT_FALSE(SetupView().notInstalled) << "nothing to install for a cloud provider";
        EXPECT_FALSE(SetupView().notRunning);

        Call("artgen_poll", GeminiWithoutKey());
        EXPECT_EQ(Service().line, ArtGenServiceLine::NotReady);
        EXPECT_EQ(Service().statusText, "Gemini: no API key");
        EXPECT_EQ(Service().reason, "set GEMINI_API_KEY");

        Edit().index = 2;
        EXPECT_EQ(Service().statusText, "The service does not describe the provider 'elsewhere'");
        EXPECT_TRUE(Service().reason.empty());
        EXPECT_FALSE(Service().localSetup);
        EXPECT_FALSE(RunView().gated) << "the service fails such a run with its reason";
    }

    TEST_F(ArtGenPanelModelTest, ASetupInWorkKeepsItsProgressUnderACloudPreset) {
        Listen();
        Call("artgen_poll", kPaidPoll);
        model.Update();
        Run(EditorCommandIds::kArtGenSetup, ArtGenPanelArgs::kPlan);
        Edit().index = 1;
        EXPECT_FALSE(Service().localSetup);
        EXPECT_TRUE(SetupView().busy);
        EXPECT_EQ(SetupView().doing, "Looking at this machine...");
    }

    TEST_F(ArtGenPanelModelTest, GenerateIsOffOnlyWhileAPollingServiceSaysTheProviderIsNotReady) {
        Call("artgen_poll", kPaidPoll);
        model.GetMutableView().run.subject = "queen";
        EXPECT_TRUE(RunView().gated) << "ComfyUI is not installed";
        EXPECT_FALSE(RunView().canGenerate);
        Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kGenerate);
        EXPECT_EQ(session.GetRun().state, ArtGenRunState::Idle);

        Edit().index = 1;
        EXPECT_FALSE(RunView().gated);
        EXPECT_TRUE(RunView().canGenerate);
        Call("artgen_poll", GeminiWithoutKey());
        EXPECT_TRUE(RunView().gated);

        now += ArtGenSession::kServiceTimeoutSeconds + 1.0;
        EXPECT_FALSE(RunView().gated) << "with no service the request waits";
        EXPECT_TRUE(RunView().canGenerate);
        Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kGenerate);
        EXPECT_EQ(session.GetRun().state, ArtGenRunState::Queued);
    }

    TEST_F(ArtGenPanelModelTest, ThePriceOfAPaidPresetIsShownBeforeGenerate) {
        Call("artgen_poll", kPaidPoll);
        const auto price = [this]() -> const ArtGenPriceView& {
            model.Update();
            return model.GetView().price;
        };
        EXPECT_FALSE(price().shown) << "a free preset shows nothing";
        EXPECT_TRUE(price().spend.empty());

        Edit().index = 1;
        model.GetMutableView().run.count = 4;
        ASSERT_TRUE(price().shown);
        EXPECT_EQ(price().text, "Up to $0.1600: 4 file(s) at up to $0.0400 each, and up to 2 extra: $0.2400 in all");
        EXPECT_EQ(price().spend, "Spent today $0.2500 of $2.0000; one run may spend $0.5000");
        EXPECT_FALSE(price().spendUnknown);
        EXPECT_FALSE(price().overLimit);

        model.GetMutableView().run.count = 16;
        EXPECT_TRUE(price().overLimit);
        EXPECT_NE(price().overText.find("limit of a run"), String::npos);
        model.GetMutableView().run.subject = "queen";
        EXPECT_TRUE(RunView().canGenerate) << "the service is what refuses";

        model.GetMutableView().run.count = 1;
        session.SetReferenceSlot(ArtGenReferenceOfSprite("knight"));
        EXPECT_NE(price().text.find("may be higher"), String::npos) << "the row's price counts no picture";
        session.ClearReferenceSlot();

        Edit().title = "Edited";
        EXPECT_EQ(price().text.find("Up to $0.0500: 1 file(s) at up to $0.0500 each, and up to 2 extra"), 0u) << price().text.c_str();
        EXPECT_NE(price().text.find("default settings"), String::npos);

        Call("artgen_poll", PaidPollWith(R"({"today":0.25,"perRun":0.5,"perDay":2.0})", R"({"error":"the spend ledger is damaged"})"));
        EXPECT_TRUE(price().spendUnknown);
        EXPECT_EQ(price().spend, "Spend unknown: the spend ledger is damaged");

        Edit().index = 0;
        EXPECT_FALSE(price().shown);
        EXPECT_TRUE(price().spend.empty());
    }

    TEST_F(ArtGenPanelModelTest, TheRunSaysWhatAPaidRunMayCostAndWhatItCost) {
        Call("artgen_poll", kPaidPoll);
        const uint32_t id = Require(session.Request("cloud", "queen", 2, Optional<int64_t>(1)));
        Call("artgen_poll", kPaidPoll);
        EXPECT_TRUE(RunView().estimateText.empty());

        Call("artgen_spend_report", Report(id, R"("count":2,"event":"estimate","maxExtra":2,"perImage":0.04,"total":0.16)"));
        ASSERT_FALSE(RunView().estimateText.empty());
        EXPECT_EQ(RunView().estimateText, "This run costs up to $0.1600: 2 file(s) at up to $0.0400 each, and up to 2 extra");
        Call("artgen_spend_report", Report(id, R"("event":"budget","reason":"the day's limit is reached")"));
        EXPECT_TRUE(RunView().hasBudgetNote);
        EXPECT_EQ(RunView().budgetText, "Stopped for the budget: the day's limit is reached");
        EXPECT_TRUE(RunView().spentText.empty());
        Call("artgen_spend_report", Report(id, R"("amount":0.0812,"event":"spent")"));
        EXPECT_EQ(RunView().spentText, "Spent: $0.0812");

        Call("artgen_done", Report(id, R"("status":"ok")"));
        Require(session.Request("wood", "king", 1, Optional<int64_t>(1)));
        EXPECT_TRUE(RunView().estimateText.empty()) << "another run has money of its own";
        EXPECT_FALSE(RunView().hasBudgetNote);
        EXPECT_TRUE(RunView().spentText.empty());
    }

    TEST_F(ArtGenPanelModelTest, ASetThatWaitsForItsProviderHoldsNothingBack) {
        Call("artgen_poll", kPaidPoll);
        model.Update();
        ArtGenSetRequest request;
        request.preset = "wood";
        request.subjects = {ArtGenSubject{"queen", "queen"}};
        Require(session.EnqueueSet(std::move(request)));
        Call("artgen_poll", kPaidPoll);
        EXPECT_FALSE(RunView().setRunning) << "ComfyUI is not installed, so the set only waits";
        EXPECT_FALSE(RunView().setWaiting);
        EXPECT_TRUE(SetupView().notInstalled);
        EXPECT_FALSE(SetupView().blocked) << "it is the setup that lets the set run";

        // A service that goes silent moves no version of the session, and the set holds Generate off again
        now += ArtGenSession::kServiceTimeoutSeconds + 1.0;
        EXPECT_TRUE(RunView().setRunning);
        EXPECT_TRUE(RunView().setWaiting);

        Call("artgen_poll", PaidPollWith(R"("state":"not_installed","reason":"no ComfyUI")", R"("state":"ready","reason":"")"));
        EXPECT_TRUE(RunView().setRunning);
        EXPECT_FALSE(RunView().setWaiting);
    }

    TEST_F(ArtGenPanelModelTest, ASteadyUpdateWithAPaidPresetAllocatesNothing) {
        Listen();
        Call("artgen_poll", kPaidPoll);
        model.Update();
        Edit().index = 1;
        model.GetMutableView().run.count = 16;
        session.SetReferenceSlot(ArtGenReferenceOfSprite("knight"));
        model.Update();
        model.Update();
        ASSERT_TRUE(model.GetView().price.overLimit);
        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kSteadyFrames; ++frame) {
                model.Update();
            }
        });
    }

    TEST_F(ArtGenPanelModelTest, ASteadyUpdateWithAPresetAllocatesNothing) {
        Catalog();
        Edit().title = "Carved";
        model.Update();
        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kSteadyFrames; ++frame) {
                model.Update();
            }
        });
    }

    TEST_F(ArtGenPanelModelTest, UseFileFillsTheSlotOnlyWithAFileThatExists) {
        const TempGame game;
        session.SetAppRoot(game.Root().View());
        model.GetMutableView().ref.typedPath = "sketch.png";
        Ref();
        EXPECT_TRUE(Run(EditorCommandIds::kArtGenReference, ArtGenPanelArgs::kUseFile));
        EXPECT_TRUE(Ref().fileMissing);
        EXPECT_FALSE(Ref().has);
        model.GetMutableView().ref.typedPath = "sketch2.png";
        EXPECT_FALSE(Ref().fileMissing) << "the note goes when the text changes";

        game.SavePng("sketch2.png", true);
        Run(EditorCommandIds::kArtGenReference, ArtGenPanelArgs::kUseFile);
        ASSERT_TRUE(Ref().has);
        EXPECT_EQ(Ref().name, "sketch2.png");
        EXPECT_EQ(Ref().mode, "structure") << "an empty slot takes a file as the shape";
        EXPECT_FLOAT_EQ(Ref().weight, static_cast<float>(ArtGenReferenceDefaultWeight("structure")));

        model.GetMutableView().ref.weight = 1.2f;
        Ref();
        EXPECT_NEAR(session.GetReferenceSlot()->weight.value_or(0.0), 1.2, 1e-6);
        model.GetMutableView().ref.modeIndex = ModeRow("init");
        EXPECT_EQ(Ref().mode, "init");
        EXPECT_FALSE(session.GetReferenceSlot()->weight.has_value()) << "a mode change drops the weight";

        Run(EditorCommandIds::kArtGenReference, ArtGenPanelArgs::kClear);
        EXPECT_FALSE(Ref().has);
        EXPECT_FALSE(session.GetReferenceSlot().has_value());
    }

    TEST_F(ArtGenPanelModelTest, GenerateNeedsASubjectAndSendsASavedPresetByNameAndAnEditedOneAsADraft) {
        Catalog();
        EXPECT_FALSE(RunView().canGenerate);
        Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kGenerate);
        EXPECT_EQ(session.GetRun().state, ArtGenRunState::Idle);

        model.GetMutableView().run.subject = "queen";
        model.GetMutableView().run.count = 99;
        model.GetMutableView().run.randomSeed = false;
        model.GetMutableView().run.seed = -5;
        EXPECT_TRUE(RunView().canGenerate);
        EXPECT_EQ(RunView().count, ArtGenSession::kMaxCount);
        EXPECT_EQ(RunView().seed, 0);
        Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kGenerate);
        EXPECT_EQ(session.GetRun().preset, "wood");
        EXPECT_TRUE(session.GetRun().presetData.empty());
        EXPECT_EQ(session.GetRun().count, ArtGenSession::kMaxCount);
        EXPECT_EQ(session.GetRun().seed, Optional<int64_t>(0));
        EXPECT_TRUE(RunView().singleRunInWork);
        EXPECT_FALSE(RunView().canGenerate);

        Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kCancel);
        EXPECT_FALSE(session.IsRunInWork());
        Edit().title = "Carved";
        Preset();
        Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kGenerate);
        EXPECT_FALSE(session.GetRun().presetData.empty()) << "an edited preset goes inline";
        EXPECT_TRUE(RunView().requestError.empty());
    }

    TEST_F(ArtGenPanelModelTest, TheRunStateShowsItsProgressAndItsEnd) {
        Catalog();
        const uint32_t id = Require(session.Request("wood", "queen", 2, Optional<int64_t>(1)));
        EXPECT_EQ(RunView().state, ArtGenRunState::Queued);
        Call("artgen_poll", kCatalogPoll);
        Call("artgen_progress", Report(id, R"("image":0,"step":5,"steps":25)"));
        EXPECT_EQ(RunView().state, ArtGenRunState::Running);
        EXPECT_FLOAT_EQ(RunView().progress, 0.1f);
        EXPECT_EQ(RunView().progressText, "image 1 of 2, step 5 of 25");
        Call("artgen_image", Report(id, R"("path":"D:/out/queen_1.png","seed":1)"));
        Call("artgen_done", Report(id, R"("error":"out of memory","status":"failed")"));
        EXPECT_EQ(RunView().state, ArtGenRunState::Failed);
        EXPECT_EQ(RunView().failedText, "Failed: out of memory");
        EXPECT_TRUE(RunView().hasImages);
        EXPECT_FALSE(RunView().hasSounds);
    }

    TEST_F(ArtGenPanelModelTest, ANotedPickSelectsAtTheEndOfTheFrameAndFillsTheName) {
        const TempGame game;
        Catalog();
        RunWithImages({game.SavePng("a.png", true), game.SavePng("b.png", false)});
        EXPECT_EQ(RunView().doneText, "2 image(s) of \"White Knight\"");
        EXPECT_FALSE(Accept().hasPick);

        model.Update();
        model.NotePick(1);
        EXPECT_FALSE(model.GetSelectedSeed().has_value()) << "a click is applied after the window";
        model.EndUpdate();
        EXPECT_EQ(model.GetSelectedSeed(), Optional<int64_t>(1));
        EXPECT_TRUE(Accept().hasPick);
        EXPECT_EQ(Accept().seedText, "seed 1");
        EXPECT_EQ(Accept().sprite, "white_knight");
        EXPECT_TRUE(Accept().spriteValid);
        EXPECT_EQ(Accept().summary.find(Format("drawn {} x {}", TempGame::kSide, TempGame::kSide)), 0u);
        EXPECT_EQ(Accept().summaryStyle, PanelTextStyle::Disabled);

        Pick(2);
        EXPECT_EQ(Accept().summary, "Nothing is drawn: Accept would refuse this picture");
        EXPECT_EQ(Accept().summaryStyle, PanelTextStyle::Error);

        model.Update();
        model.NoteDice(2);
        model.EndUpdate();
        EXPECT_FALSE(RunView().randomSeed);
        EXPECT_EQ(RunView().seed, 2);
    }

    TEST_F(ArtGenPanelModelTest, TheNameFollowsTheSubjectUntilAPersonTypesOne) {
        const TempGame game;
        Catalog();
        RunOne("White Knight", game.SavePng("a.png", true), 1, false);
        Pick(1);
        EXPECT_EQ(Accept().sprite, "white_knight");

        RunOne("Black Rook", game.SavePng("b.png", true), 2, false);
        EXPECT_EQ(Accept().sprite, "black_rook") << "another run";
        Pick(2);
        EXPECT_EQ(Accept().sprite, "black_rook");

        model.GetMutableView().accept.sprite = "castle";
        RunOne("Pawn", game.SavePng("c.png", true), 3, false);
        Pick(3);
        EXPECT_EQ(Accept().sprite, "castle") << "a typed name stays";

        model.GetMutableView().accept.sprite.clear();
        RunOne("Bishop", game.SavePng("d.png", true), 4, false);
        EXPECT_EQ(Accept().sprite, "bishop") << "a cleared field is the panel's again";
    }

    TEST_F(ArtGenPanelModelTest, ANameTheAppHoldsForTheKindOfThePickSaysWhatAcceptReplaces) {
        const TempGame game;
        const TestTempFolder assets("artgen_panel_assets");
        MakeDirectory(assets.Root() / "artgen");
        for (const char* file : {"artgen/hero.png", "artgen/crate.glb", "artgen/gong.wav"}) {
            WriteFile(assets.Root() / file, "x");
        }
        const AppAssets mounted(assets.Root());
        TextureLibrary& library = CoreManager::GetTextureLibrary();
        SpriteEntry entry;
        entry.name = "artgen_notice_sprite"_intern;
        library.AddOrUpdate(entry);

        const auto notice = [this](StringView name) {
            model.GetMutableView().accept.sprite = String(name);
            const ArtGenAcceptView& view = Accept();
            EXPECT_EQ(view.replaces, !view.replacesText.empty());
            return view.replacesText;
        };
        Catalog();
        RunOne("Knight", game.SavePng("a.png", true), 1, false);
        Pick(1);
        EXPECT_FALSE(Accept().replaces) << "a free name";
        EXPECT_EQ(notice("hero"), "Accept replaces assets/artgen/hero.png");
        EXPECT_EQ(notice("artgen_notice_sprite"), "Accept replaces the sprite 'artgen_notice_sprite'");
        EXPECT_EQ(notice("crate"), "") << "a model of the name is no picture";
        SpriteEntry sharer;
        sharer.name = "artgen_notice_sharer"_intern;
        sharer.texturePath = "assets/artgen/hero.png"_intern;
        library.AddOrUpdate(sharer);
        EXPECT_NE(notice("hero").find("'artgen_notice_sharer' draws"), String::npos) << "an accept that would be refused says why";
        library.Remove(sharer.name);
        library.Remove(entry.name);
        EXPECT_EQ(notice("artgen_notice_sprite"), "");

        RunOne("Box", game.SavePng("box.glb", true), 2, false, "model");
        Pick(2);
        EXPECT_EQ(notice("crate"), "Accept replaces assets/artgen/crate.glb");
        EXPECT_EQ(notice("hero"), "");

        const SoundFolder sounds;
        RunOne("Bell", sounds.Save("bell.wav"), 3, false, "audio");
        Pick(3);
        EXPECT_EQ(notice("gong"), "Accept replaces assets/artgen/gong.wav");
        EXPECT_EQ(notice("crate"), "");
    }

    TEST_F(ArtGenPanelModelTest, AcceptWritesTheMessageAndTheSpriteBecomesAReference) {
        const TempGame game;
        session.SetAcceptor(&FakeAcceptor);
        gAccepted = AcceptCall{};
        Catalog();
        RunWithImages({game.SavePng("a.png", true)});
        Pick(1);
        model.GetMutableView().accept.sprite = "bad name";
        EXPECT_TRUE(Accept().nameWarning);
        Run(EditorCommandIds::kArtGenAccept, ArtGenPanelArgs::kImage);
        EXPECT_EQ(gAccepted.calls, 0) << "an invalid name is never accepted";

        model.GetMutableView().accept.sprite = "icon";
        model.GetMutableView().accept.useOnSelected = true;
        EXPECT_FALSE(Accept().useOnSelected) << "cleared without a selected node";
        Run(EditorCommandIds::kArtGenAccept, ArtGenPanelArgs::kImage);
        EXPECT_EQ(gAccepted.calls, 1);
        EXPECT_EQ(gAccepted.seed, 1);
        EXPECT_EQ(gAccepted.sprite, "icon");
        EXPECT_EQ(Accept().message, "Accepted as 'icon' (assets/artgen/icon.png); 1 sprite(s) reloaded");
        EXPECT_EQ(Accept().messageStyle, PanelTextStyle::Success);
        EXPECT_TRUE(Accept().hasAccepted);

        Run(EditorCommandIds::kArtGenReference, ArtGenPanelArgs::kUseShape);
        ASSERT_TRUE(session.GetReferenceSlot().has_value());
        EXPECT_EQ(session.GetReferenceSlot()->mode, "structure");
        EXPECT_EQ(session.GetReferenceSlot()->image, ArtGenReferenceOfSprite("icon").image);

        Pick(1);
        EXPECT_FALSE(Accept().message.empty()) << "picking the same variant keeps the answer";
    }

    TEST_F(ArtGenPanelModelTest, AModelPresetIsGeneratedFromTheSlotsPictureWithoutASubject) {
        Call("artgen_poll", kModelPoll);
        EXPECT_FALSE(RunView().canGenerate) << "neither a subject nor a picture";
        Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kGenerate);
        EXPECT_EQ(session.GetRun().state, ArtGenRunState::Idle);

        const ArtGenReference slot{"structure", "assets/artgen/white_knight.png", Optional<double>(0.9)};
        session.SetReferenceSlot(slot);
        EXPECT_TRUE(RunView().canGenerate);
        Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kGenerate);
        EXPECT_EQ(session.GetRun().state, ArtGenRunState::Queued);
        EXPECT_EQ(session.GetRun().reference, Optional<ArtGenReference>(ArtGenReference{"source", "assets/artgen/white_knight.png", {}}));
        EXPECT_EQ(session.GetRun().subject, "white_knight");
        EXPECT_EQ(session.GetReferenceSlot(), Optional<ArtGenReference>(slot)) << "the slot keeps its own mode and weight";
    }

    TEST_F(ArtGenPanelModelTest, APictureInTheSlotDoesNotStandInForTheSubjectOfAnImagePreset) {
        Catalog();
        session.SetReferenceSlot(ArtGenReferenceOfSprite("knight"));
        EXPECT_FALSE(RunView().canGenerate);
        Run(EditorCommandIds::kArtGenRun, ArtGenPanelArgs::kGenerate);
        EXPECT_EQ(session.GetRun().state, ArtGenRunState::Idle);
    }

    TEST_F(ArtGenPanelModelTest, ARunOfModelsIsListedPreviewedAndAcceptedByName) {
        const TempGame game;
        session.SetModelAcceptor(&FakeModelAcceptor);
        gModelAccepted = ModelAcceptCall{};
        Call("artgen_poll", kModelPoll);
        EXPECT_TRUE(Preset().isModel);
        EXPECT_FALSE(Preset().isAudio);
        EXPECT_FALSE(RunView().images) << "a model's picture has no mode and no weight";
        EXPECT_TRUE(RunView().takesReference);

        const Path crate = game.Root() / "crate.glb";
        const Path broken = game.Root() / "broken.glb";
        WriteFile(crate, MakeTriangleModelBytes(2));
        WriteFile(broken, "not a model");
        const uint32_t id = Require(session.Request("crate", "Old Crate", 2, Optional<int64_t>(1)));
        Call("artgen_poll", kModelPoll);
        Call("artgen_progress", Report(id, R"("image":0,"step":5,"steps":25)"));
        EXPECT_EQ(RunView().progressText, "model 1 of 2, step 5 of 25") << "said before the first file";
        Call("artgen_image", Report(id, Format(R"("kind":"model","path":"{}","seed":1)", crate.View())));
        Call("artgen_image", Report(id, Format(R"("kind":"model","path":"{}","seed":2)", broken.View())));
        Call("artgen_done", Report(id, R"("status":"ok")"));
        EXPECT_TRUE(RunView().hasModels);
        EXPECT_FALSE(RunView().hasImages);
        EXPECT_EQ(RunView().doneText, "2 model(s) of \"Old Crate\"");

        const auto& rows = model.GetModelSlot().GetRows();
        ASSERT_EQ(rows.size(), 2u);
        EXPECT_EQ(rows[0].counts.triangles, 2u);
        EXPECT_TRUE(rows[0].error.empty());
        EXPECT_FALSE(rows[1].error.empty());
        EXPECT_EQ(model.GetModelSlot().GetPreview(), nullptr) << "nothing is picked";

        Pick(1);
        EXPECT_EQ(Accept().sprite, "old_crate");
        ModelPreview* const preview = model.GetModelSlot().GetPreview();
        ASSERT_NE(preview, nullptr);
        EXPECT_EQ(Require(preview->GetData()).meshes.size(), 1u);
        Pick(2);
        model.Update();
        EXPECT_EQ(model.GetModelSlot().GetPreview(), nullptr);
        EXPECT_FALSE(model.GetModelSlot().GetPreviewProblem().empty());

        Pick(1);
        model.Update();
        model.GetMutableView().accept.sprite = "bad name";
        Run(EditorCommandIds::kArtGenAccept, ArtGenPanelArgs::kModel);
        EXPECT_EQ(gModelAccepted.calls, 0);
        model.GetMutableView().accept.sprite = "crate";
        Run(EditorCommandIds::kArtGenAccept, ArtGenPanelArgs::kModel);
        EXPECT_EQ(gModelAccepted.calls, 1);
        EXPECT_EQ(gModelAccepted.seed, 1);
        EXPECT_EQ(gModelAccepted.name, "crate");
        EXPECT_EQ(Accept().message, "Accepted as assets/artgen/crate.glb; 1 model(s) reloaded");
        EXPECT_FALSE(Accept().hasAccepted) << "a model is no picture to start the next run from";

        Call("artgen_poll", kCatalogPoll);
        RunWithImages({game.SavePng("a.png", true)});
        model.Update();
        EXPECT_FALSE(RunView().hasModels);
        EXPECT_TRUE(model.GetModelSlot().GetRows().empty()) << "the run was replaced";
        EXPECT_EQ(model.GetModelSlot().GetPreview(), nullptr);
    }

    TEST_F(ArtGenPanelModelTest, TheRowOfAModelWithLevelsSaysTheTrianglesOfLevelZero) {
        const TempGame game;
        Call("artgen_poll", kModelPoll);
        const Path crate = game.Root() / "crate.glb";
        WriteFile(crate, MakeLevelsModelBytes());
        const uint32_t id = Require(session.Request("crate", "Old Crate", 1, Optional<int64_t>(1)));
        Call("artgen_poll", kModelPoll);
        Call("artgen_image", Report(id, Format(R"("kind":"model","path":"{}","seed":1)", crate.View())));
        Call("artgen_done", Report(id, R"("status":"ok")"));
        model.Update();

        const auto& rows = model.GetModelSlot().GetRows();
        ASSERT_EQ(rows.size(), 1u);
        EXPECT_NE(rows[0].label.find("  2 triangles,"), String::npos) << rows[0].label.c_str();
        EXPECT_EQ(rows[0].counts.triangles, 3u);
    }

    TEST_F(ArtGenPanelModelTest, ADroppedVariantIsAnsweredWhileThePanelIsClosed) {
        const TempGame game;
        session.SetAcceptor(&FakeAcceptor);
        gAccepted = AcceptCall{};
        Catalog();
        RunWithImages({game.SavePng("a.png", true)});
        Edit().accept.maxSizeIndex = 0;
        model.Update();

        ArtGenDropResult result;
        ArtGenVariantDropEvent::Emit(MakeArtGenDragPayload(ArtGenDragKind::Image, 1, {}, {}, "knight"), StringView("knight"), &result);
        EXPECT_TRUE(result.ok);
        EXPECT_EQ(gAccepted.sprite, "knight");
        EXPECT_EQ(gAccepted.settings.maxSize, 0) << "the form's accept settings, as the Accept button";
        EXPECT_EQ(Accept().message, result.message);

        ArtGenDropResult sound;
        ArtGenVariantDropEvent::Emit(MakeArtGenDragPayload(ArtGenDragKind::Audio, 1, {}, {}, "knight"), StringView("knight"), &sound);
        EXPECT_FALSE(sound.ok);
        EXPECT_EQ(sound.message, kArtGenSoundIsNotASprite);
    }

    TEST_F(ArtGenPanelModelTest, ANewImageOfAKeptSeedIsTheOneThatIsAcceptedDroppedAndUsedAsReference) {
        session.SetAcceptor(&FakeAcceptor);
        gAccepted = AcceptCall{};
        Catalog();
        const String first = TempGame::SavePngAt(appRoot.Root() / "first.png", false);
        const String second = TempGame::SavePngAt(appRoot.Root() / "second.png", true);
        RunOne("White Knight", first, 5, false);
        RunOne("Black Knight", second, 5, true);

        Pick(5);
        EXPECT_EQ(Accept().summary.find(Format("drawn {} x {}", TempGame::kSide, TempGame::kSide)), 0u) << Accept().summary.c_str();

        Run(EditorCommandIds::kArtGenAccept, ArtGenPanelArgs::kImage);
        EXPECT_EQ(gAccepted.path, second);

        gAccepted = AcceptCall{};
        ArtGenDropResult result;
        ArtGenVariantDropEvent::Emit(MakeArtGenDragPayload(ArtGenDragKind::Image, 5, {}, {}, "knight"), StringView("knight"), &result);
        EXPECT_TRUE(result.ok);
        EXPECT_EQ(gAccepted.path, second);

        model.NoteUseAsReference(5);
        model.EndUpdate();
        EXPECT_NE(Require(session.GetReferenceSlot()).image.find("second.png"), String::npos) << Require(session.GetReferenceSlot()).image.c_str();
    }

    TEST_F(ArtGenPanelModelTest, ANewSoundOfAKeptSeedIsTheOneThatIsHeardAndAccepted) {
        const SoundFolder sounds;
        session.SetSoundAcceptor(&FakeSoundAcceptor);
        gSoundAccepted = SoundAcceptCall{};
        Catalog();
        const String first = sounds.Save("first.wav");
        const String second = sounds.Save("second.wav", kSoundFrames * 2);
        RunOne("White Knight", first, 5, false, "audio");
        RunOne("Black Knight", second, 5, true, "audio");

        Pick(5);
        ASSERT_TRUE(SoundAccept().canListen);
        Run(EditorCommandIds::kArtGenListen, "");
        EXPECT_EQ(SoundAccept().previewText.find(Format("{:.2f} s", 2.0 * kSoundFrames / kSoundRate)), 0u) << SoundAccept().previewText.c_str();

        Run(EditorCommandIds::kArtGenAccept, ArtGenPanelArgs::kSound);
        EXPECT_EQ(gSoundAccepted.path, second);
    }

    TEST_F(ArtGenPanelModelTest, ANewModelOfAKeptSeedIsTheOneThatIsPreviewedAndAccepted) {
        const TempGame game;
        session.SetModelAcceptor(&FakeModelAcceptor);
        gModelAccepted = ModelAcceptCall{};
        Call("artgen_poll", kModelPoll);
        const Path first = game.Root() / "first.glb";
        const Path second = game.Root() / "second.glb";
        WriteFile(first, MakeTriangleModelBytes(2));
        WriteFile(second, MakeTriangleModelBytes(3));
        RunOne("Old Crate", first.View(), 5, false, "model", "crate", kModelPoll);
        RunOne("New Crate", second.View(), 5, true, "model", "crate", kModelPoll);

        Pick(5);
        model.Update();
        ModelPreview* const preview = model.GetModelSlot().GetPreview();
        ASSERT_NE(preview, nullptr);
        EXPECT_EQ(CountModel(Require(preview->GetData())).triangles, 3u);

        model.GetMutableView().accept.sprite = "crate";
        Run(EditorCommandIds::kArtGenAccept, ArtGenPanelArgs::kModel);
        EXPECT_EQ(gModelAccepted.path, second.View());
    }

    TEST_F(ArtGenPanelModelTest, AThumbnailWrittenAgainUnderItsPathIsLoadedAgain) {
        RegisterEvictProbeLoader();
        Catalog();
        const PoolString path = "artgen_panel/written_again.evictprobe"_intern;
        auto& cache = CoreManager::GetResourceManager().GetCache();
        RunOne("White Knight", path.ToStringView(), 5, false);
        model.Update();
        // Held, so the next load cannot reuse its address
        IntrusivePtr<IResource> shown = cache.Get(path);
        ASSERT_TRUE(shown);

        // In a run that keeps the variants, then in one made while the panel did not update
        for (const bool keep : {true, false}) {
            RunOne("Black Knight", path.ToStringView(), 5, keep);
            model.Update();
            const IntrusivePtr<IResource> loaded = cache.Get(path);
            ASSERT_TRUE(loaded);
            EXPECT_NE(loaded.Get(), shown.Get()) << "keep=" << keep;
            shown = loaded;
        }
    }

    TEST_F(ArtGenPanelModelTest, ASoundWrittenAgainUnderItsPathIsHeardFromTheNewFile) {
        const SoundFolder sounds;
        Catalog();
        const String path = sounds.Save("move.wav");
        RunOne("White Knight", path, 5, false, "audio");
        Pick(5);
        ASSERT_TRUE(SoundAccept().canListen);
        Run(EditorCommandIds::kArtGenListen, "");
        ASSERT_FALSE(SoundAccept().previewText.empty());

        size_t frames = kSoundFrames;
        for (const bool keep : {true, false}) {
            frames += kSoundFrames;
            sounds.Save("move.wav", frames);
            RunOne("Black Knight", path, 5, keep, "audio");
            model.Update();
            Run(EditorCommandIds::kArtGenListen, "");
            EXPECT_EQ(SoundAccept().previewText.find(Format("{:.2f} s", static_cast<double>(frames) / kSoundRate)), 0u) << "keep=" << keep << ": " << SoundAccept().previewText.c_str();
        }
    }

    TEST_F(ArtGenPanelModelTest, AModelWrittenAgainUnderItsPathIsReadAgain) {
        const TempGame game;
        Call("artgen_poll", kModelPoll);
        const Path crate = game.Root() / "crate.glb";
        size_t triangles = 2;
        WriteFile(crate, MakeTriangleModelBytes(triangles));
        RunOne("Old Crate", crate.View(), 5, false, "model", "crate", kModelPoll);
        Pick(5);
        model.Update();
        ASSERT_NE(model.GetModelSlot().GetPreview(), nullptr);

        for (const bool keep : {true, false}) {
            WriteFile(crate, MakeTriangleModelBytes(++triangles));
            RunOne("New Crate", crate.View(), 5, keep, "model", "crate", kModelPoll);
            model.Update();
            const auto& rows = model.GetModelSlot().GetRows();
            ASSERT_EQ(rows.size(), 1u);
            EXPECT_EQ(rows[0].counts.triangles, triangles) << "keep=" << keep;
            ModelPreview* const preview = model.GetModelSlot().GetPreview();
            ASSERT_NE(preview, nullptr);
            EXPECT_EQ(CountModel(Require(preview->GetData())).triangles, triangles) << "keep=" << keep;
        }
    }

    TEST_F(ArtGenPanelModelTest, TheSummaryIsReadAgainFromAPictureWrittenUnderTheSamePath) {
        Catalog();
        const String path = TempGame::SavePngAt(appRoot.Root() / "knight.png", true);
        RunOne("White Knight", path, 5, false);
        Pick(5);
        ASSERT_EQ(Accept().summaryStyle, PanelTextStyle::Disabled);

        const uint32_t id = Require(session.Request("wood", "Black Knight", 1, Optional<int64_t>(5), true));
        Call("artgen_poll", kCatalogPoll);
        // The panel reads the kept picture while the new one is still being made
        model.Update();
        TempGame::SavePngAt(appRoot.Root() / "knight.png", false);
        Call("artgen_image", Report(id, Format(R"("path":"{}","seed":5)", path)));
        Call("artgen_done", Report(id, R"("status":"ok")"));
        EXPECT_EQ(Accept().summary, "Nothing is drawn: Accept would refuse this picture");
    }

    TEST_F(ArtGenPanelModelTest, ASteadyUpdateWithARunAndAPickAllocatesNothing) {
        const TempGame game;
        Catalog();
        RunWithImages({game.SavePng("a.png", true)});
        Pick(1);
        model.GetMutableView().run.subject = "queen";
        model.Update();
        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kSteadyFrames; ++frame) {
                model.Update();
                model.EndUpdate();
            }
        });
    }

    TEST_F(ArtGenPanelModelTest, TheSoundSettingsAreClampedAndAChangeDropsThePreview) {
        const SoundFolder sounds;
        Catalog();
        RunWithSounds({sounds.Save("move_1.wav")});
        EXPECT_TRUE(RunView().hasSounds);
        Pick(1);
        ASSERT_TRUE(SoundAccept().hasPick);
        ASSERT_TRUE(SoundAccept().canListen) << "the picked sound is loaded";
        EXPECT_TRUE(Run(EditorCommandIds::kArtGenListen, ""));
        EXPECT_FALSE(SoundAccept().previewText.empty());
        EXPECT_NE(SoundAccept().previewText.find("Hz, mono"), String::npos);

        ArtGenSoundView& sound = model.GetMutableView().sound;
        sound.fadeIn = ArtGenSoundSettings::kMaxFadeMs + 1.0f;
        model.Update();
        EXPECT_FLOAT_EQ(model.GetView().sound.fadeIn, ArtGenSoundSettings::kMaxFadeMs);
        EXPECT_TRUE(SoundAccept().previewText.empty()) << "what was heard is no longer what Accept writes";
        EXPECT_NE(model.GetPlayingRow(), ArtGenPanelModel::kPreviewRow);

        sound.trim = false;
        sound.peakDb = ArtGenSoundSettings::kMaxPeakDb + 3.0f;
        sound.rateIndex = 1;
        model.Update();
        EXPECT_FALSE(model.GetView().sound.trim);
        EXPECT_FLOAT_EQ(model.GetView().sound.peakDb, ArtGenSoundSettings::kMaxPeakDb);
        EXPECT_EQ(model.GetView().sound.rates[1], Format("{} Hz", ArtGenSoundSettings::kRates[1]));
        sound.trim = true;
        model.Update();
        EXPECT_FLOAT_EQ(model.GetView().sound.trimDb, ArtGenSoundSettings::kDefaultTrimDb) << "switched on, the trim starts from the default";
    }

    TEST_F(ArtGenPanelModelTest, ASoundIsAcceptedUnderANameOrOverAClipOfTheGame) {
        const SoundFolder sounds;
        session.SetSoundAcceptor(&FakeSoundAcceptor);
        gSoundAccepted = SoundAcceptCall{};
        Catalog();
        RunWithSounds({sounds.Save("move_1.wav")});
        Pick(1);
        EXPECT_EQ(Accept().sprite, "knight_move");
        EXPECT_TRUE(SoundAccept().canAccept);
        EXPECT_NE(SoundAccept().acceptTip.find("assets/artgen/<name>.wav"), String::npos);

        model.GetMutableView().soundAccept.replaceClip = true;
        model.GetMutableView().soundAccept.clipPath = "sounds/move.wav";
        EXPECT_FALSE(SoundAccept().clipValid);
        EXPECT_FALSE(SoundAccept().canAccept);
        Run(EditorCommandIds::kArtGenAccept, ArtGenPanelArgs::kSound);
        EXPECT_EQ(gSoundAccepted.calls, 0);

        model.GetMutableView().soundAccept.clipPath = "assets/sounds/move.wav";
        EXPECT_TRUE(SoundAccept().canAccept);
        EXPECT_NE(SoundAccept().acceptTip.find("over the app's clip assets/sounds/move.wav"), String::npos);
        Run(EditorCommandIds::kArtGenAccept, ArtGenPanelArgs::kSound);
        EXPECT_EQ(gSoundAccepted.calls, 1);
        EXPECT_EQ(gSoundAccepted.target.clip, "assets/sounds/move.wav");
        EXPECT_EQ(Accept().message, "Accepted as assets/sounds/move.wav; 0 source(s) reloaded");
    }

    TEST_F(ArtGenPanelModelTest, TheSetTabsSoundStopsInAFrameThatDidNotDrawItAndOnClose) {
        DecodedAudio audio;
        audio.format = AudioFormat{kSoundRate, 1};
        audio.samples.assign(kSoundFrames, kSoundLevel);
        const IntrusivePtr<AudioClip> clip = AudioClip::Create("artgen-panel-test"_intern, std::move(audio));

        model.PlaySetTabSound(*clip);
        EXPECT_EQ(model.GetPlayingRow(), ArtGenPanelModel::kSetTabRow);
        model.Update();
        model.EndUpdate();
        EXPECT_EQ(model.GetPlayingRow(), -1) << "another tab was shown";

        model.PlaySetTabSound(*clip);
        model.OnOpenChanged(false);
        EXPECT_EQ(model.GetPlayingRow(), -1);
    }

    TEST_F(ArtGenPanelModelTest, ASteadyUpdateWithSoundsAllocatesNothing) {
        const SoundFolder sounds;
        Catalog();
        RunWithSounds({sounds.Save("move_1.wav")});
        Pick(1);
        model.GetMutableView().soundAccept.replaceClip = true;
        model.Update();
        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kSteadyFrames; ++frame) {
                model.Update();
                model.EndUpdate();
            }
        });
    }

    TEST_F(ArtGenPanelModelTest, TheProgressSourceFollowsARunTheServiceWorksOn) {
        EditorProgressRegistry& progress = EditorProgressRegistry::GetInstance();
        Catalog();
        EXPECT_FALSE(progress.Collect().first);

        const uint32_t id = Require(session.Request("wood", "queen", 2, Optional<int64_t>(1)));
        const EditorProgressSummary queued = progress.Collect();
        ASSERT_TRUE(queued.first);
        EXPECT_FALSE(queued.first->fraction) << "nothing is made yet";

        Call("artgen_poll", kCatalogPoll);
        Call("artgen_progress", Report(id, R"("image":0,"step":5,"steps":25)"));
        const EditorProgressSummary running = progress.Collect();
        ASSERT_TRUE(running.first);
        ASSERT_TRUE(running.first->fraction);
        EXPECT_FLOAT_EQ(*running.first->fraction, 0.1f);

        now += ArtGenSession::kServiceTimeoutSeconds + 1.0;
        EXPECT_FALSE(progress.Collect().first) << "a silent service works on nothing";

        Call("artgen_poll", kCatalogPoll);
        EXPECT_TRUE(progress.Collect().first);
        Call("artgen_done", Report(id, R"("status":"ok")"));
        EXPECT_FALSE(progress.Collect().first);
    }

    TEST_F(ArtGenPanelModelTest, CancelIsBackWhenTheServiceFallsSilent) {
        Catalog();
        Require(session.Request("wood", "queen", 1, Optional<int64_t>(1)));
        Call("artgen_poll", kCatalogPoll);
        session.Cancel();
        EXPECT_TRUE(RunView().cancelRequested);
        now += ArtGenSession::kServiceTimeoutSeconds + 1.0;
        EXPECT_FALSE(RunView().cancelRequested);
        EXPECT_TRUE(RunView().singleRunInWork);
        session.Cancel();
        EXPECT_EQ(RunView().state, ArtGenRunState::Cancelled);

        // A setup action keeps a Cancel with no service, whatever it does
        Call("artgen_poll", kCatalogPoll);
        Require(session.RequestSetup(ArtGenSetupAction::Start));
        Call("artgen_poll", kCatalogPoll);
        session.CancelSetup();
        EXPECT_TRUE(SetupView().cancelRequested);
        now += ArtGenSession::kServiceTimeoutSeconds + 1.0;
        EXPECT_TRUE(SetupView().busy);
        EXPECT_TRUE(SetupView().cancelShown);
        EXPECT_FALSE(SetupView().cancelRequested);
        Run(EditorCommandIds::kArtGenSetup, ArtGenPanelArgs::kCancel);
        EXPECT_FALSE(SetupView().busy);
        EXPECT_EQ(session.GetSetup().state, ArtGenSetupState::Failed);
    }

    TEST_F(ArtGenPanelModelTest, TheProgressSourceFollowsASetupAction) {
        EditorProgressRegistry& progress = EditorProgressRegistry::GetInstance();
        Call("artgen_poll", R"({"state":"not_installed"})");
        const uint32_t id = Require(session.RequestSetup(ArtGenSetupAction::Install));
        Call("artgen_poll", R"({"state":"not_installed"})");
        const EditorProgressSummary starting = progress.Collect();
        ASSERT_TRUE(starting.first);
        EXPECT_FALSE(starting.first->fraction) << "no total reported yet";

        Call("artgen_setup_report", Report(id, R"("done":2000000,"event":"progress","total":8000000)"));
        const EditorProgressSummary downloading = progress.Collect();
        ASSERT_TRUE(downloading.first);
        ASSERT_TRUE(downloading.first->fraction);
        EXPECT_FLOAT_EQ(*downloading.first->fraction, 0.25f);

        Call("artgen_setup_report", Report(id, R"("event":"done","ok":true)"));
        EXPECT_FALSE(progress.Collect().first);
    }

    TEST_F(ArtGenPanelModelTest, TheJobOfARunFollowsItsProgressAndEndsWithTheVariants) {
        ControlJobs& jobs = service.Jobs();
        Call("artgen_poll", kCatalogPoll);
        const uint64_t before = *jobs.GetOperation("artgen.run");
        const uint32_t run = Require(session.Request("wood", "queen", 2, Optional<int64_t>(1)));
        const Optional<String> id = jobs.Adopt("artgen.run", {}, before);
        ASSERT_TRUE(id.has_value());
        const ControlJob& job = Require(jobs.Find(*id));
        EXPECT_EQ(job.GetState(), ControlJobState::Running);
        EXPECT_FALSE(job.GetReading().fraction) << "queued: nothing is made yet";

        Call("artgen_poll", kCatalogPoll);
        Call("artgen_progress", Report(run, R"("image":0,"step":5,"steps":25)"));
        jobs.Poll();
        EXPECT_EQ(job.GetState(), ControlJobState::Running);
        EXPECT_EQ(job.GetReading().text, "image 1 of 2, step 5 of 25");
        ASSERT_TRUE(job.GetReading().fraction);
        EXPECT_FLOAT_EQ(*job.GetReading().fraction, 0.1f);

        Call("artgen_image", Report(run, R"("path":"/out/a.png","seed":1)"));
        Call("artgen_image", Report(run, R"("path":"/out/b.png","seed":2)"));
        Call("artgen_spend_report", Report(run, R"("amount":0.0812,"event":"spent")"));
        Call("artgen_done", Report(run, R"("status":"ok")"));
        jobs.Poll();

        EXPECT_EQ(job.GetState(), ControlJobState::Succeeded);
        EXPECT_EQ(job.GetReading().result, R"({"spent":0.0812,"variants":[{"kind":"image","path":"/out/a.png","seed":1},{"kind":"image","path":"/out/b.png","seed":2}]})");
        EXPECT_TRUE(job.GetLines().empty()) << "a run prints no lines";
    }

    // The registry reads a job at every frame end into the same reading, so a read of an operation in work lives in the capacity it left
    TEST_F(ArtGenPanelModelTest, ARepeatedReadOfARunInWorkAllocatesNothing) {
        Call("artgen_poll", kCatalogPoll);
        const uint32_t run = Require(session.Request("wood", "queen", 2, Optional<int64_t>(1)));
        Call("artgen_poll", kCatalogPoll);
        Call("artgen_progress", Report(run, R"("image":0,"step":5,"steps":25)"));
        ArtGenRunJobKind kind(model);
        ControlJobReading reading;
        kind.Read(reading);
        ExpectNoAllocations([&] {
            reading.Clear();
            kind.Read(reading);
        });
        EXPECT_EQ(reading.text, "image 1 of 2, step 5 of 25");
    }

    TEST_F(ArtGenPanelModelTest, ARepeatedReadOfASetupInWorkAllocatesNothing) {
        Call("artgen_poll", R"({"state":"not_installed"})");
        const uint32_t setup = Require(session.RequestSetup(ArtGenSetupAction::Install));
        Call("artgen_poll", R"({"state":"not_installed"})");
        Call("artgen_setup_report", Report(setup, R"("event":"step","what":"Downloading the weights of the generator")"));
        ArtGenSetupJobKind kind(model);
        ControlJobReading reading;
        kind.Read(reading);
        ExpectNoAllocations([&] {
            reading.Clear();
            kind.Read(reading);
        });
        EXPECT_EQ(reading.text, "Downloading the weights of the generator");
    }

    TEST_F(ArtGenPanelModelTest, TheJobOfARunSaysWhyItFailedAndCancelTakesTheSessionsPath) {
        ControlJobs& jobs = service.Jobs();
        Call("artgen_poll", kCatalogPoll);
        uint64_t before = *jobs.GetOperation("artgen.run");
        const uint32_t failing = Require(session.Request("wood", "queen", 1, Optional<int64_t>(1)));
        const ControlJob& failed = Require(jobs.Find(*jobs.Adopt("artgen.run", {}, before)));
        Call("artgen_poll", kCatalogPoll);
        Call("artgen_done", Report(failing, R"("error":"out of memory","status":"failed")"));
        jobs.Poll();
        EXPECT_EQ(failed.GetState(), ControlJobState::Failed);
        EXPECT_EQ(failed.GetReading().error, "out of memory");

        before = *jobs.GetOperation("artgen.run");
        const uint32_t running = Require(session.Request("wood", "king", 1, Optional<int64_t>(1)));
        const String id = *jobs.Adopt("artgen.run", {}, before);
        Call("artgen_poll", kCatalogPoll);
        EXPECT_EQ(jobs.Cancel(id), Optional<ControlJobState>(ControlJobState::Running)) << "the service has to say it stopped";
        EXPECT_TRUE(session.GetRun().cancelRequested);
        Call("artgen_done", Report(running, R"("status":"cancelled")"));
        jobs.Poll();
        EXPECT_EQ(Require(jobs.Find(id)).GetState(), ControlJobState::Cancelled);

        before = *jobs.GetOperation("artgen.run");
        Require(session.Request("wood", "rook", 1, Optional<int64_t>(1)));
        const String queued = *jobs.Adopt("artgen.run", {}, before);
        EXPECT_EQ(jobs.Cancel(queued), Optional<ControlJobState>(ControlJobState::Cancelled)) << "a request the service never saw ends at once";
    }

    TEST_F(ArtGenPanelModelTest, ARunOfASetIsNoJobAndAnotherRunTakesTheJobsPlace) {
        ControlJobs& jobs = service.Jobs();
        Call("artgen_poll", kCatalogPoll);
        const uint64_t before = *jobs.GetOperation("artgen.run");
        ArtGenSetRequest request;
        request.preset = "wood";
        request.subjects = {ArtGenSubject{"queen", "queen"}};
        Require(session.EnqueueSet(std::move(request)));
        Call("artgen_poll", kCatalogPoll);
        ASSERT_TRUE(session.IsRunInWork());
        ASSERT_FALSE(session.GetRun().setName.empty());

        EXPECT_EQ(*jobs.GetOperation("artgen.run"), before);
        EXPECT_FALSE(jobs.Adopt("artgen.run", {}, before).has_value());
    }

    TEST_F(ArtGenPanelModelTest, TheJobOfARunKeepsItsOutcomeWhenAQueuedSetTakesTheRunInTheSameFrame) {
        ControlJobs& jobs = service.Jobs();
        Call("artgen_poll", kCatalogPoll);
        const uint64_t before = *jobs.GetOperation("artgen.run");
        const uint32_t run = Require(session.Request("wood", "queen", 1, Optional<int64_t>(1)));
        const ControlJob& job = Require(jobs.Find(*jobs.Adopt("artgen.run", {}, before)));
        Call("artgen_poll", kCatalogPoll);

        ArtGenSetRequest request;
        request.preset = "wood";
        request.subjects = {ArtGenSubject{"king", "king"}};
        Require(session.EnqueueSet(std::move(request)));

        Call("artgen_image", Report(run, R"("path":"/out/a.png","seed":1)"));
        Call("artgen_done", Report(run, R"("status":"ok")"));
        ASSERT_FALSE(session.GetRun().setName.empty()) << "the set's job took the run when the ordinary one ended";
        jobs.Poll();

        EXPECT_EQ(job.GetState(), ControlJobState::Succeeded);
        EXPECT_EQ(job.GetReading().result, R"({"variants":[{"kind":"image","path":"/out/a.png","seed":1}]})");
    }

    TEST_F(ArtGenPanelModelTest, TheJobOfASetupFollowsItsLinesAndEndsWithTheAction) {
        ControlJobs& jobs = service.Jobs();
        Call("artgen_poll", R"({"state":"not_installed"})");
        const uint64_t before = *jobs.GetOperation("artgen.setup");
        const uint32_t install = Require(session.RequestSetup(ArtGenSetupAction::Install));
        const String id = *jobs.Adopt("artgen.setup", {}, before);
        const ControlJob& job = Require(jobs.Find(id));

        Call("artgen_poll", R"({"state":"not_installed"})");
        Call("artgen_setup_report", Report(install, R"("event":"step","what":"ComfyUI")"));
        Call("artgen_setup_report", Report(install, R"("done":2000000,"event":"progress","total":8000000)"));
        Call("artgen_setup_report", Report(install, R"("event":"log","text":"downloading")"));
        jobs.Poll();
        EXPECT_EQ(job.GetState(), ControlJobState::Running);
        EXPECT_EQ(job.GetReading().text, "ComfyUI");
        EXPECT_FLOAT_EQ(*job.GetReading().fraction, 0.25f);
        ASSERT_EQ(job.GetLines().size(), 1u);
        EXPECT_EQ(job.GetLines()[0].text, "downloading");

        Call("artgen_setup_report", Report(install, R"("event":"log","text":"unpacking")"));
        Call("artgen_setup_report", Report(install, R"("event":"done","ok":true)"));
        jobs.Poll();
        EXPECT_EQ(job.GetState(), ControlJobState::Succeeded);
        EXPECT_EQ(job.GetReading().result, R"({"action":"Install"})");
        ASSERT_EQ(job.GetLines().size(), 2u);
        EXPECT_EQ(job.GetLines()[1].text, "unpacking");
        EXPECT_EQ(job.GetNextLine(), 2u);
    }

    TEST_F(ArtGenPanelModelTest, TheJobOfASetupThatWasCancelledEndsCancelledAndTheNextOneStartsItsLinesAnew) {
        ControlJobs& jobs = service.Jobs();
        Call("artgen_poll", R"({"state":"not_installed"})");
        uint64_t before = *jobs.GetOperation("artgen.setup");
        const uint32_t install = Require(session.RequestSetup(ArtGenSetupAction::Install));
        const String first = *jobs.Adopt("artgen.setup", {}, before);
        Call("artgen_poll", R"({"state":"not_installed"})");
        Call("artgen_setup_report", Report(install, R"("event":"log","text":"old line")"));
        jobs.Poll();

        EXPECT_EQ(jobs.Cancel(first), Optional<ControlJobState>(ControlJobState::Running));
        EXPECT_TRUE(session.GetSetup().cancelRequested);
        Call("artgen_setup_report", Report(install, R"("error":"the download stopped","event":"done","ok":false)"));
        jobs.Poll();
        EXPECT_EQ(Require(jobs.Find(first)).GetState(), ControlJobState::Cancelled);

        before = *jobs.GetOperation("artgen.setup");
        const uint32_t start = Require(session.RequestSetup(ArtGenSetupAction::Start));
        const ControlJob& second = Require(jobs.Find(*jobs.Adopt("artgen.setup", {}, before)));
        Call("artgen_poll", R"({"state":"not_installed"})");
        Call("artgen_setup_report", Report(start, R"("event":"log","text":"starting")"));
        jobs.Poll();
        ASSERT_EQ(second.GetLines().size(), 1u);
        EXPECT_EQ(second.GetLines()[0].text, "starting");
        EXPECT_EQ(second.GetFirstLine(), 1u) << "numbers go on, the earlier action's lines are no part of this job";
    }

    TEST_F(ArtGenPanelModelTest, TheModelsEndCancelsTheJobsOfItsKinds) {
        ControlService other;
        String id;
        {
            ArtGenPanelModel local;
            ArtGenPanelServices services;
            services.session = &session;
            services.control = &other;
            services.controlStatus = [] { return ControlServerStatus{}; };
            local.SetServices(std::move(services));
            local.Initialize();
            Call("artgen_poll", kCatalogPoll);
            const uint64_t before = *other.Jobs().GetOperation("artgen.run");
            Require(session.Request("wood", "queen", 1, Optional<int64_t>(1)));
            id = *other.Jobs().Adopt("artgen.run", {}, before);
            EXPECT_EQ(Require(other.Jobs().Find(id)).GetState(), ControlJobState::Running);
        }
        session.RegisterControl(service);  // the session notes the service it reports touches to: not the one that is gone
        EXPECT_FALSE(other.Jobs().GetOperation("artgen.run").has_value()) << "the kind went with the model";
        other.Jobs().Poll();
        EXPECT_EQ(Require(other.Jobs().Find(id)).GetState(), ControlJobState::Cancelled);
    }

    TEST_F(ArtGenPanelModelTest, AnEditedPresetIsAnUnsavedDocumentThatASaveOfEverythingWrites) {
        EditorDocuments& documents = CoreManager::GetEditorDocuments();
        Catalog();
        EXPECT_FALSE(HasUnsavedEdits(documents, false));
        Edit().prompt = "burnt {subject}";
        Preset();

        const Vector<EditorDocumentState> rows = documents.Collect();
        const auto row = std::find_if(rows.begin(), rows.end(), [](const EditorDocumentState& state) { return state.id == "config:artgen/presets/wood"; });
        ASSERT_NE(row, rows.end());
        EXPECT_EQ(row->path, "artgen/presets/wood.json");
        EXPECT_NE(row->file.find("artgen/presets/wood.json"), String::npos) << row->file.c_str();
        EXPECT_TRUE(HasUnsavedEdits(documents, false));

        // The catalog's `wood` is the app's own, so no second Save is asked for
        documents.SaveAll();
        EXPECT_NE(ReadFile(appRoot.Root() / "artgen" / "presets" / "wood.json").find("burnt"), String::npos);
        EXPECT_FALSE(HasUnsavedEdits(documents, false));
    }

    TEST_F(ArtGenPanelModelTest, APresetWithNoEditOfThePersonIsNoUnsavedDocument) {
        const EditorDocuments& documents = CoreManager::GetEditorDocuments();
        Call("artgen_poll", R"({"generator":"fake","presets":[],"state":"ready","workflows":[{"inputs":{},"name":"sdxl_basic","source":"engine"}]})");
        EXPECT_TRUE(Preset().dirty) << "the panel made a preset that no file holds";
        EXPECT_FALSE(HasUnsavedEdits(documents, false));

        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kNew);
        Preset();
        EXPECT_FALSE(HasUnsavedEdits(documents, false));
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kDuplicate);
        Preset();
        EXPECT_FALSE(HasUnsavedEdits(documents, false));

        Edit().prompt = "burnt {subject}";
        Preset();
        EXPECT_TRUE(HasUnsavedEdits(documents, false));
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kDuplicate);
        Preset();
        EXPECT_TRUE(HasUnsavedEdits(documents, false)) << "a copy of unsaved edits still holds them";

        Call("artgen_poll", kCatalogPoll);
        Edit().index = 1;
        EXPECT_TRUE(Preset().engineStarter);
        EXPECT_FALSE(HasUnsavedEdits(documents, false));
    }

    TEST_F(ArtGenPanelModelTest, ASaveOfEverythingNeverReplacesAnotherPreset) {
        EditorDocuments& documents = CoreManager::GetEditorDocuments();
        const Path wood = appRoot.Root() / "artgen" / "presets" / "wood.json";
        MakeDirectory(wood.Parent());
        WriteFile(wood, "old");
        Catalog();
        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kNew);
        Preset();
        Edit().name = "wood";
        Preset();

        documents.SaveAll();
        documents.SaveAll();
        EXPECT_EQ(ReadFile(wood), "old");
        EXPECT_TRUE(HasUnsavedEdits(documents, false));
        EXPECT_EQ(Preset().messageStyle, PanelTextStyle::Error);

        Run(EditorCommandIds::kArtGenPreset, ArtGenPanelArgs::kSave);
        EXPECT_EQ(ReadFile(wood), "old") << "the person's first Save still asks";
    }

    TEST_F(ArtGenPanelModelTest, UseOnSelectedIsOffForANodeAnAcceptRefuses) {
        const IntrusivePtr<SceneManager> scenes = LoadTestScenes(StringView(SceneConfigText(R"(<node name="Hero"/>)")));
        scenes->Initialize();
        EngineEnvironment::UseSceneManager(scenes);
        SceneNode& root = Require(scenes->GetActiveScene()).GetRootNode();
        session.SetSelectedNode(IntrusivePtr<SceneNode>(&root));

        Accept();
        Edit();
        model.GetMutableView().accept.useOnSelected = true;
        EXPECT_TRUE(Accept().haveNode) << "outside an edit of the scenes the root keeps a component";

        // Nothing but the play state moved
        CoreManager::GetPlaySession().BeginEditing();
        EXPECT_FALSE(Accept().haveNode);
        EXPECT_FALSE(Accept().useOnSelected);
        const String refusal = Accept().useOnSelectedTip;
        EXPECT_NE(refusal.find("root"), String::npos) << refusal.c_str();
        EXPECT_EQ(SoundAccept().useOnSelectedTip, refusal);

        CoreManager::GetPlaySession().Reset();
        EXPECT_TRUE(Accept().haveNode);

        session.SetSelectedNode({});
        EngineEnvironment::UseSceneManager({});
    }

    TEST_F(ArtGenPanelModelTest, AModelPresetWithAPictureNeedsNoSubject) {
        Call("artgen_poll", R"({"generator":"fake","state":"ready","presets":[{"name":"statue","preset":{"preset":1,"prompt":"{subject}","workflow":"shape"},"source":"app","title":"Statue"}],)"
                            R"("workflows":[{"inputs":{},"kind":"model","name":"shape","source":"engine"}]})");
        EXPECT_TRUE(Preset().isModel);
        EXPECT_FALSE(RunView().modelFromPicture);

        session.SetReferenceSlot(ArtGenReference{.mode = "structure", .image = "knight.png"});
        EXPECT_TRUE(RunView().modelFromPicture);

        session.ClearReferenceSlot();
        EXPECT_FALSE(RunView().modelFromPicture);
    }

}  // namespace BECore::Tests
