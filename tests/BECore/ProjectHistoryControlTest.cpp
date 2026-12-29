// The restore points of a project in the running editor: when a call of a control client makes one, and what a restore under the editor leaves.

#include <BECore/Audio/AudioClip.h>
#include <BECore/Audio/AudioDecode.h>
#include <BECore/Audio/AudioSourceComponent.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Renderer/Material/MaterialDocument.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/LockedFile.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetBrowser/AssetImport.h>
#include <Widgets/AssetBrowser/AssetReload.h>
#include <Widgets/Feedback/ProjectHistoryControl.h>
#include <Widgets/Feedback/ProjectHistorySession.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kScript = "assets/scripts/a.luau";
        constexpr StringView kSceneFile = "config/SceneConfig.xml";

        constexpr StringView kSound = "assets/sounds/radio.wav";
        constexpr StringView kGround = "assets/terrain/ground.r16";

        /// A mono WAV of @p frames samples of silence, so that a test tells two clips apart by their length
        String WavOfFrames(size_t frames) {
            const Vector<float> samples(frames, 0.0f);
            const AudioEncodeResult wav = EncodeWav({samples.data(), samples.size()}, AudioFormat{8000, 1}, WavSampleFormat::Pcm16);
            EXPECT_TRUE(wav.has_value());
            return wav ? String(reinterpret_cast<const char*>(wav->data()), wav->size()) : String();
        }

        class WarningToasts : public SubscriptionHolder {
        public:
            WarningToasts() {
                Subscribe<EditorToastEvent, &WarningToasts::OnToast>(this);
            }

            Vector<String> texts;

        private:
            void OnToast(const EditorToastEvent& event) {
                if (event.level == ToastLevel::Warning) {
                    texts.push_back(event.text);
                }
            }
        };

        class ProjectHistoryControlTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _folder = TestTempDirectory("BagiEngineProjectHistoryControlTest");
                RemoveDirectory(_folder);
                _project = _folder / "project";
                WriteFile(_project / "project.xml", R"(<project name="Test" startScene="Main"/>)");
                WriteFile(_project / kSceneFile, SceneText(R"(<scene type="Scene" name="Main"><nodes><node name="Board"/></nodes></scene>)"));
                WriteFile(_project / kScript, "return {}");
                WriteFile(_folder / "root" / "config" / "Empty.xml", "<root/>");
                _fileSystem.AddContentRoot(_folder / "root");
                ASSERT_TRUE(_fileSystem.SetProjectFolder(_project).has_value());
                _fileSystem.Initialize();

                // What the scenes load, they load through the engine's file system: the project is its top layer of assets for the test
                FileSystem& engine = CoreManager::GetFileSystem();
                _engineLayers = engine.GetMountLayers(MountPoints::assets);
                ASSERT_TRUE(engine.Mount(MountPoints::assets, _project / "assets"));

                auto configs = MakeUnique<ConfigManager>(_fileSystem);
                configs->Initialize();
                _engineConfigs = EngineEnvironment::UseConfigManager(std::move(configs));
                _scenes = LoadSceneManagerFromConfig(CoreManager::GetConfigManager(), _fileSystem);
                _scenes->Initialize();
                _scenes->SetActiveScene("Main"_intern);
                EngineEnvironment::UseSceneManager(_scenes);
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetPlaySession().BeginEditing();

                _agent = _service.OpenLocalClient("agent");
                RegisterControlBuiltins(_service);
                RegisterHandlers();
                _session.Connect(_service, _fileSystem);
                RegisterProjectHistoryControl(_service, _session);
            }

            void TearDown() override {
                UnregisterProjectHistoryControl(_service);
                _session.Reset();
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
                static_cast<void>(EngineEnvironment::UseConfigManager(std::move(_engineConfigs)));
                CoreManager::GetTextureLibrary().Initialize();
                CoreManager::GetResourceManager().ClearCache();
                FileSystem& engine = CoreManager::GetFileSystem();
                engine.Unmount(MountPoints::assets);
                for (const Path& layer : _engineLayers) {
                    engine.Mount(MountPoints::assets, layer);
                }
                RemoveDirectory(_folder);
            }

            static String SceneText(StringView scenes, uint32_t version = kContentVersion) {
                return Format(R"(<SceneManager contentVersion="{}"><scenes>{}</scenes></SceneManager>)", version, scenes);
            }

            void RegisterHandlers() {
                const auto write = [this](JsonView params) { WriteFile(_project / *GetParamString(params, "path"), *GetParamString(params, "text")); };
                _service.RegisterHandler("write_file", [write](ControlCall& call) {
                    write(call.Params());
                    call.ReplyEmpty();
                });
                _service.RegisterHandler("write_later", [write](ControlCall& call) {
                    call.DeferFrames(1, [write](ControlCall& later) {
                        write(later.Params());
                        later.ReplyEmpty();
                    });
                });
                // A method of its own: a WAV is no text a request can carry
                _service.RegisterHandler("write_sound", [this](ControlCall& call) {
                    WriteFile(_project / kSound, WavOfFrames(16));
                    call.ReplyEmpty();
                });
                _service.RegisterHandler("write_twice", [this, write](ControlCall& call) {
                    write(call.Params());
                    call.DeferFrames(1, [this](ControlCall& later) {
                        WriteFile(_project / "continued.txt", "by the continuation");
                        later.ReplyEmpty();
                    });
                });
                _service.RegisterHandler("write_parked", [this, write](ControlCall& call) {
                    write(call.Params());
                    call.Park(
                        /*maxSeconds=*/3600.0, [this] { return _parkOver; },
                        [this](ControlCall& later) {
                            WriteFile(_project / "continued.txt", "by the continuation");
                            later.ReplyEmpty();
                        });
                });
                _service.RegisterHandler("wait_frame", [](ControlCall& call) { call.DeferFrames(1, [](ControlCall& later) { later.ReplyEmpty(); }); });
                _service.DescribeMethod("wait_frame", {"", {}, /*quiet=*/true});
                _service.RegisterHandler("quiet_write", [write](ControlCall& call) {
                    write(call.Params());
                    call.ReplyEmpty();
                });
                _service.DescribeMethod("quiet_write", {"", {}, /*quiet=*/true});
                _service.RegisterHandler("delete_file", [this](ControlCall& call) {
                    ASSERT_TRUE(RemoveFile((_project / *GetParamString(call.Params(), "path")).View()).has_value());
                    call.ReplyEmpty();
                });
                _service.RegisterHandler("script_reload", [this](ControlCall& call) {
                    ++_scriptReloads;
                    call.ReplyEmpty();
                });
                RegisterSceneSaveControl(_service, [this] { return _scenes->GetActiveScene(); }, [] { return &CoreManager::GetConfigManager(); });
            }

            /// The call of the client `agent`, answered at once
            ControlReply Call(StringView method, StringView params = {}) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _agent);
                _service.Drain();
                return reply;
            }

            static String WriteParams(StringView path, StringView text) {
                String params;
                JsonWriter writer(params);
                writer.BeginObject();
                writer.Member("path", path);
                writer.Member("text", text);
                writer.EndObject();
                return params;
            }

            /// The call of the client `agent`, left to the caller to run to its answer
            void Start(StringView method, StringView params, ControlReply& reply) {
                _service.Post(MakeRequestText(4, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _agent);
                _service.Drain();
            }

            [[nodiscard]] String AuthorOf(StringView path) {
                const ProjectHistory* const history = _session.FindHistory();
                EXPECT_NE(history, nullptr);
                const Optional<String> author = history != nullptr ? history->LastAuthorOf(path) : Optional<String>();
                return author ? *author : String();
            }

            void AgentWrites(StringView path, StringView text) {
                const ControlReply reply = Call("write_file", WriteParams(path, text));
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            }

            [[nodiscard]] Vector<ProjectPoint> Points() {
                const ProjectHistory* const history = _session.FindHistory();
                EXPECT_NE(history, nullptr);
                auto points = history != nullptr ? history->Points() : std::unexpected(String("off"));
                EXPECT_TRUE(points.has_value());
                return points ? std::move(*points) : Vector<ProjectPoint>();
            }

            [[nodiscard]] uint64_t Newest() {
                return Points().front().number;
            }

            /// A point of the files as they are now, made by no client
            [[nodiscard]] Optional<uint64_t> Capture() {
                Call("write_file", WriteParams("marker.txt", Format("{}", ++_markers)));
                return Newest();
            }

            /// The height of the terrain at the middle of the active scene
            [[nodiscard]] float GroundHeight() {
                const Optional<float> height = FindTerrainHeight(Require(_scenes->GetActiveScene()), 0.0f, 0.0f);
                return height ? *height : -1.0f;
            }

            [[nodiscard]] size_t RadioFrames() {
                SceneNode& radio = Require(FindNodeBelow(Require(_scenes->GetActiveScene()).GetRootNode(), "Radio"));
                const auto source = radio.GetComponent<AudioSourceComponent>();
                return source && source->GetLoadedClip() != nullptr ? source->GetLoadedClip()->GetFrameCount() : 0;
            }

            [[nodiscard]] String Text(StringView path) {
                const auto text = ReadTextFile((_project / path).View());
                return text ? *text : String("<missing>");
            }

            ControlReply Restore(uint64_t point) {
                return Call("project_restore", Format(R"({{"point":{}}})", point));
            }

            [[nodiscard]] bool HasNode(StringView scene, StringView node) {
                Scene* const found = _scenes->GetSceneByName(PoolString::Intern(scene));
                return found != nullptr && FindNodeBelow(found->GetRootNode(), String(node).c_str()) != nullptr;
            }

            Path _folder;
            Path _project;
            FileSystem _fileSystem;
            Vector<Path> _engineLayers;
            UniquePtr<ConfigManager> _engineConfigs;
            IntrusivePtr<SceneManager> _scenes;
            ControlService _service;
            ProjectHistorySession _session;
            IntrusivePtr<ControlClient> _agent;
            size_t _scriptReloads = 0;
            bool _parkOver = false;
            uint32_t _markers = 0;
        };

        TEST_F(ProjectHistoryControlTest, ActingCallLeavesAPointOfItsClient) {
            WriteFile(_project / "notes.txt", "by the person's own tools");
            AgentWrites(kScript, "return { speed = 1 }");

            const Vector<ProjectPoint> points = Points();
            ASSERT_EQ(points.size(), 3u);
            EXPECT_STREQ(points[0].author.c_str(), "agent");
            EXPECT_STREQ(points[0].label.c_str(), "write_file assets/scripts/a.luau");
            ExpectTexts(points[0].changed, {kScript});
            EXPECT_TRUE(points[1].author.empty()) << "what changed outside a call is nobody's";
            ExpectTexts(points[1].added, {"notes.txt"});
        }

        TEST_F(ProjectHistoryControlTest, QuietAndEngineCallsMakeNone) {
            const size_t before = Points().size();
            ASSERT_TRUE(Call("quiet_write", WriteParams(kScript, "return { a = 1 }")).IsOk());
            ASSERT_TRUE(CallControlText(_service, 2, "write_file", WriteParams(kScript, "return { b = 1 }")).IsOk());
            EXPECT_EQ(Points().size(), before);
        }

        TEST_F(ProjectHistoryControlTest, BatchAndDeferredCallsKeepTheirAuthor) {
            ASSERT_TRUE(Call("batch", Format(R"({{"calls":[{{"method":"write_file","params":{}}}]}})", WriteParams(kScript, "return { batch = 1 }"))).IsOk());
            EXPECT_STREQ(Points().front().author.c_str(), "agent");
            EXPECT_STREQ(Points().front().label.c_str(), "write_file assets/scripts/a.luau");

            ControlReply reply;
            _service.Post(MakeRequestText(3, "write_later", WriteParams(kScript, "return { later = 1 }")), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _agent);
            _service.Drain();
            const uint64_t before = Newest();
            _service.EndFrame();
            ASSERT_TRUE(reply.IsOk());
            EXPECT_EQ(Newest(), before + 1);
            EXPECT_STREQ(Points().front().author.c_str(), "agent");
        }

        TEST_F(ProjectHistoryControlTest, WhatChangesWhileADeferredCallWaitsIsNotItsClients) {
            ControlReply reply;
            Start("write_twice", WriteParams(kScript, "return { first = 1 }"), reply);
            WriteFile(_project / "notes.txt", "by the person's own tools");
            _service.EndFrame();
            ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();

            EXPECT_STREQ(AuthorOf(kScript).c_str(), "agent");
            EXPECT_STREQ(AuthorOf("continued.txt").c_str(), "agent");
            EXPECT_STREQ(AuthorOf("notes.txt").c_str(), "");
        }

        TEST_F(ProjectHistoryControlTest, ASaveWhileADeferredCallWaitsIsThePersons) {
            ControlReply reply;
            Start("write_twice", WriteParams(kScript, "return { first = 1 }"), reply);
            WriteFile(_project / "notes.txt", "saved by the person");
            NoteProjectFileWritten(_fileSystem, _project / "notes.txt");
            _session.Update();

            const Vector<ProjectPoint> points = Points();
            EXPECT_STREQ(points[0].label.c_str(), "Saved");
            EXPECT_TRUE(points[0].author.empty());
            ExpectTexts(points[0].added, {"notes.txt"});

            _service.EndFrame();
            ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            EXPECT_STREQ(Points().front().author.c_str(), "agent");
        }

        TEST_F(ProjectHistoryControlTest, ASaveOfADocumentMakesAPointAtTheNextUpdate) {
            constexpr StringView kMaterial = "assets/water.material.xml";
            WriteFile(_project / kMaterial, "<Material/>");
            static_cast<void>(Capture());
            ShaderLibrary shaders;
            MaterialDocument document(_fileSystem, shaders, PoolString::Intern(kMaterial));
            ContentAddress blend;
            blend.path = "blend";
            ASSERT_TRUE(document.Set(blend, PropertyValue(String("Add"))).has_value());
            const size_t before = Points().size();

            ASSERT_TRUE(document.Save().has_value());
            _session.Update();

            const Vector<ProjectPoint> points = Points();
            ASSERT_EQ(points.size(), before + 1);
            EXPECT_STREQ(points[0].label.c_str(), "Saved");
            EXPECT_NE(eastl::find(points[0].changed.begin(), points[0].changed.end(), String(kMaterial)), points[0].changed.end());
        }

        TEST_F(ProjectHistoryControlTest, SeveralWritesBeforeAnUpdateAreOnePoint) {
            const size_t before = Points().size();
            WriteFile(_project / "one.txt", "1");
            NoteProjectFileWritten(_fileSystem, _project / "one.txt");
            WriteFile(_project / "two.txt", "2");
            NoteProjectFileWritten(_fileSystem, _project / "two.txt");
            _session.Update();
            _session.Update();

            const Vector<ProjectPoint> points = Points();
            ASSERT_EQ(points.size(), before + 1);
            ExpectTexts(points[0].added, {"one.txt", "two.txt"});
        }

        TEST_F(ProjectHistoryControlTest, AWriteOutsideTheProjectMakesNoPoint) {
            const size_t before = Points().size();
            WriteFile(_project / "unsaved.txt", "no writer noted it");
            NoteProjectFileWritten(_fileSystem, _folder / "elsewhere.txt");
            _session.Update();

            EXPECT_EQ(Points().size(), before);
        }

        TEST_F(ProjectHistoryControlTest, AnImportedAssetMakesAPoint) {
            const Path source = _folder / "ping.wav";
            WriteFile(source, WavOfFrames(8));
            AssetImportRequest request;
            request.source = String(source.View());
            const auto save = [] { return true; };
            const auto evict = [](StringView) {};
            const auto reload = [](PoolString) {};

            const auto imported = ImportAsset(_fileSystem, request, AssetImportServices{nullptr, save, evict, reload});
            ASSERT_TRUE(imported.has_value()) << imported.error().message.c_str();
            _session.Update();

            EXPECT_STREQ(Points().front().label.c_str(), "Saved");
            EXPECT_NE(eastl::find(Points().front().added.begin(), Points().front().added.end(), imported->path), Points().front().added.end());
        }

        TEST_F(ProjectHistoryControlTest, AKeptFileIsInTheNewestPointOrTheErrorSaysWhy) {
            WriteFile(_project / "assets/drawn.txt", "by the person's own tools");
            const auto kept = _session.KeepFile("Before deleting assets/drawn.txt", _project / "assets/drawn.txt");
            ASSERT_TRUE(kept.has_value()) << kept.error().c_str();
            EXPECT_STREQ(Points().front().label.c_str(), "Before deleting assets/drawn.txt");
            ExpectTexts(Points().front().added, {"assets/drawn.txt"});

            WriteFile(_project / "assets/drawn.txt", "drawn again");
            const LockedFile lock(_project / "assets/drawn.txt");
            if (!lock.IsLocked()) {
                GTEST_SKIP() << kCannotLockMessage;
            }
            EXPECT_FALSE(_session.KeepFile("Before deleting it", _project / "assets/drawn.txt").has_value());
        }

        TEST_F(ProjectHistoryControlTest, WhatChangesWhileAParkedCallWaitsIsNotItsClients) {
            ControlReply reply;
            Start("write_parked", WriteParams(kScript, "return { parked = 1 }"), reply);
            WriteFile(_project / "notes.txt", "by the person's own tools");
            _service.EndFrame();
            _parkOver = true;
            _service.EndFrame();
            ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();

            EXPECT_STREQ(AuthorOf(kScript).c_str(), "agent");
            EXPECT_STREQ(AuthorOf("continued.txt").c_str(), "agent");
            EXPECT_STREQ(AuthorOf("notes.txt").c_str(), "");
        }

        TEST_F(ProjectHistoryControlTest, ABatchThatActsOnlyAfterAWaitIsBracketedThen) {
            ControlReply reply;
            Start("batch", Format(R"({{"calls":[{{"method":"wait_frame"}},{{"method":"write_file","params":{}}}]}})", WriteParams(kScript, "return { late = 1 }")), reply);
            WriteFile(_project / "notes.txt", "by the person's own tools");
            _service.EndFrame();
            ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();

            EXPECT_STREQ(AuthorOf(kScript).c_str(), "agent");
            EXPECT_STREQ(AuthorOf("notes.txt").c_str(), "");
        }

        TEST_F(ProjectHistoryControlTest, TheWatchIsToldInPairsAroundEveryRun) {
            String told;
            _service.SetActingCallWatch({[&told] { told.append("b"); }, [&told](const ControlClient&, StringView, JsonView) { told.append("e"); }});

            ControlReply reply;
            Start("write_twice", WriteParams(kScript, "return { a = 1 }"), reply);
            EXPECT_STREQ(told.c_str(), "be");
            _service.EndFrame();
            EXPECT_STREQ(told.c_str(), "bebe");

            told.clear();
            Start("batch", Format(R"({{"calls":[{{"method":"write_later","params":{}}},{{"method":"wait_frame"}}]}})", WriteParams(kScript, "return { b = 1 }")), reply);
            _service.EndFrame();
            _service.EndFrame();
            ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            EXPECT_STREQ(told.c_str(), "bebebe") << "the handler and both continuations";
        }

        TEST_F(ProjectHistoryControlTest, RestoreBringsBackAWrittenAndADeletedScript) {
            const uint64_t opened = Newest();
            AgentWrites(kScript, "return { broken");
            ASSERT_TRUE(Call("delete_file", Format(R"({{"path":"{}"}})", kScript)).IsOk());

            const ControlReply restored = Restore(opened);
            ASSERT_TRUE(restored.IsOk()) << restored.ErrorMessage().c_str();
            EXPECT_STREQ(Text(kScript).c_str(), "return {}");
            EXPECT_STREQ(Points().front().author.c_str(), "agent");
            _service.Drain();
            EXPECT_EQ(_scriptReloads, 1u);
        }

        TEST_F(ProjectHistoryControlTest, SaveAfterARestoreWritesNothingOfTheUndoneState) {
            const uint64_t opened = Newest();
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            Scene& scene = Require(_scenes->GetActiveScene());
            history.Bind(scene);
            ASSERT_TRUE(history.RenameNode(scene, Require(FindNodeBelow(scene.GetRootNode(), "Board")), "Renamed"_intern));
            ASSERT_TRUE(Call("scene_save").IsOk());
            ASSERT_TRUE(Text(kSceneFile).find("Renamed") != String::npos);
            history.MarkSaved();

            ASSERT_TRUE(Restore(opened).IsOk());
            EXPECT_TRUE(HasNode("Main", "Board"));
            EXPECT_FALSE(HasNode("Main", "Renamed"));
            EXPECT_FALSE(history.IsDirty());
            ASSERT_TRUE(Call("scene_save").IsOk());
            EXPECT_EQ(Text(kSceneFile).find("Renamed"), String::npos);
            EXPECT_NE(Text(kSceneFile).find("Board"), String::npos);
        }

        TEST_F(ProjectHistoryControlTest, RestoreFollowsASceneThatWasAdded) {
            const uint64_t opened = Newest();
            AgentWrites(kSceneFile, SceneText(R"(<scene type="Scene" name="Main"/><scene type="Scene" name="Extra"/>)"));
            CoreManager::GetConfigManager().TakeInFile(kSceneFile);
            ASSERT_TRUE(ReloadScenesFromConfig(*_scenes));
            ASSERT_NE(_scenes->GetSceneByName("Extra"_intern), nullptr);
            _scenes->SetActiveScene("Extra"_intern);

            ASSERT_TRUE(Restore(opened).IsOk());
            EXPECT_EQ(_scenes->GetSceneByName("Extra"_intern), nullptr);
            ASSERT_NE(_scenes->GetActiveScene(), nullptr);
            EXPECT_EQ(_scenes->GetActiveScene()->GetName(), "Main"_intern);
            EXPECT_TRUE(HasNode("Main", "Board"));
        }

        TEST_F(ProjectHistoryControlTest, RestoreIsRefusedWhileItWouldBeUndoneBySave) {
            const uint64_t opened = Newest();
            AgentWrites(kScript, "return { kept = 1 }");
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            Scene& scene = Require(_scenes->GetActiveScene());
            history.Bind(scene);

            history.BeginGroup(scene, "open");
            EXPECT_STREQ(Restore(opened).ErrorCode().c_str(), "edit_open");
            static_cast<void>(history.EndGroup());

            ASSERT_TRUE(history.RenameNode(scene, Require(FindNodeBelow(scene.GetRootNode(), "Board")), "Unsaved"_intern));
            EditorDocuments& documents = CoreManager::GetEditorDocuments();
            const EditorDocumentsHandle dirty = documents.Add([](Vector<EditorDocumentState>& out) { out.push_back({.id = "library:test", .dirty = true}); });
            EXPECT_STREQ(Restore(opened).ErrorCode().c_str(), "unsaved_changes");

            CoreManager::GetPlaySession().Reset();  // a session that plays
            EXPECT_STREQ(Restore(opened).ErrorCode().c_str(), "restore_blocked");
            EXPECT_STREQ(Text(kScript).c_str(), "return { kept = 1 }");
        }

        TEST_F(ProjectHistoryControlTest, WithoutAProjectThereIsNoHistory) {
            FileSystem plain;
            plain.AddContentRoot(_folder / "root");
            plain.Initialize();
            _session.Connect(_service, plain);

            EXPECT_STREQ(Call("project_history").ErrorCode().c_str(), "no_history");
            EXPECT_STREQ(Restore(1).ErrorCode().c_str(), "no_history");
        }

        TEST_F(ProjectHistoryControlTest, OlderContentIsMigratedAndNewerIsRefused) {
            const String older = SceneText(R"(<scene type="Scene" name="Main"/>)", 1);
            const String newer = SceneText(R"(<scene type="Scene" name="Main"/>)", kContentVersion + 1);
            const String current = SceneText(R"(<scene type="Scene" name="Main"><nodes><node name="Now"/></nodes></scene>)");
            AgentWrites(kSceneFile, older);
            const uint64_t ofOlder = Newest();
            AgentWrites(kSceneFile, newer);
            const uint64_t ofNewer = Newest();
            AgentWrites(kSceneFile, current);

            EXPECT_STREQ(Restore(ofNewer).ErrorCode().c_str(), "restore_failed");
            EXPECT_STREQ(Text(kSceneFile).c_str(), current.c_str());

            const ControlReply restored = Restore(ofOlder);
            ASSERT_TRUE(restored.IsOk()) << restored.ErrorMessage().c_str();
            EXPECT_NE(Text(kSceneFile).find(Format("contentVersion=\"{}\"", kContentVersion)), String::npos);
            EXPECT_FALSE(HasNode("Main", "Now"));
        }

        TEST_F(ProjectHistoryControlTest, ARestoredSoundIsLoadedByTheSourcesThatNameIt) {
            WriteFile(_project / kSound, WavOfFrames(8));
            WriteFile(_project / kSceneFile,
                      SceneText(Format(
                          R"(<scene type="Scene" name="Main"><nodes><node name="Radio"><components><component type="AudioSourceComponent" clip="{}"/></components></node></nodes></scene>)", kSound)));
            const uint64_t before = *Capture();
            ASSERT_TRUE(Call("write_sound").IsOk());
            CoreManager::GetConfigManager().TakeInFile(kSceneFile);
            ASSERT_TRUE(ReloadScenesFromConfig(*_scenes));
            ASSERT_EQ(RadioFrames(), 16u);

            ASSERT_TRUE(Restore(before).IsOk());
            EXPECT_EQ(RadioFrames(), 8u);
        }

        TEST_F(ProjectHistoryControlTest, ARestoredHeightMapReachesTheTerrain) {
            // 3 x 3 samples of two bytes, flat at the low and at the high end of the range
            const String low(18, '\0');
            const String high(18, '\xff');
            WriteFile(_project / kGround, low);
            WriteFile(
                _project / kSceneFile,
                SceneText(Format(
                    R"(<scene type="Scene" name="Main"><nodes><node name="Land"><components><component type="TransformComponent"/><component type="TerrainComponent" heightMap="{}" minHeight="0" maxHeight="10"><size x="8" y="8"/></component></components></node></nodes></scene>)",
                    kGround)));
            const uint64_t before = *Capture();
            AgentWrites(kScript, "return { raised = 1 }");
            WriteFile(_project / kGround, high);
            CoreManager::GetConfigManager().TakeInFile(kSceneFile);
            ASSERT_TRUE(ReloadScenesFromConfig(*_scenes));
            ASSERT_NEAR(GroundHeight(), 10.0f, 1e-3f);

            ASSERT_TRUE(Restore(before).IsOk());
            EXPECT_NEAR(GroundHeight(), 0.0f, 1e-3f);
        }

        // With a watch the restore rebuilds no scene, so the sprite on the screen is the one that was there
        TEST_F(ProjectHistoryControlTest, ARestoredSpriteRectReachesTheRendererUnderAFileWatch) {
            constexpr StringView kPicture = "assets/textures/hero.png";
            constexpr StringView kLibrary = "config/TextureLibrary.xml";
            const auto libraryOf = [kPicture](int width, int height) {
                return Format(R"(<root><sprites><sprite name="restored_hero" texturePath="{}"><srcRect x="0" y="0" w="{}" h="{}"/></sprite></sprites></root>)", kPicture, width, height);
            };
            WriteFile(_project / kPicture, "old pixels");
            WriteFile(_project / kLibrary, libraryOf(6, 4));
            WriteFile(
                _project / kSceneFile,
                SceneText(
                    R"(<scene type="Scene" name="Main"><nodes><node name="Hero"><components><component type="SpriteRendererComponent" spriteId="restored_hero"/></components></node></nodes></scene>)"));
            CoreManager::GetConfigManager().TakeInFile(kLibrary);
            CoreManager::GetTextureLibrary().Initialize();
            CoreManager::GetConfigManager().TakeInFile(kSceneFile);
            ASSERT_TRUE(ReloadScenesFromConfig(*_scenes));
            const auto shown = [this] {
                SceneNode& hero = Require(FindNodeBelow(Require(_scenes->GetActiveScene()).GetRootNode(), "Hero"));
                return Require(hero.GetComponent<SpriteRendererComponent>())._srcRect;
            };
            const uint64_t before = *Capture();

            AgentWrites(kPicture, "new pixels");
            AgentWrites(kLibrary, libraryOf(8, 8));
            CoreManager::GetConfigManager().TakeInFile(kLibrary);
            CoreManager::GetTextureLibrary().Initialize();
            ReloadAsset(PoolString::Intern(kPicture));
            ASSERT_EQ(shown(), Rect(0.0f, 0.0f, 8.0f, 8.0f));

            CoreManager::GetFileWatcher().Start(New<FakeFileWatchBackend>());
            const ControlReply restored = Restore(before);
            CoreManager::GetFileWatcher().Stop();

            ASSERT_TRUE(restored.IsOk()) << restored.ErrorMessage().c_str();
            EXPECT_EQ(shown(), Rect(0.0f, 0.0f, 6.0f, 4.0f));
        }

        TEST_F(ProjectHistoryControlTest, ARestoreWithNoSceneLeavesFilesAndScenesAsTheyWere) {
            const String empty = SceneText("");
            const String good = Text(kSceneFile);
            WriteFile(_project / kSceneFile, empty);
            const uint64_t broken = *Capture();
            WriteFile(_project / kSceneFile, good);
            AgentWrites(kScript, "return { kept = 1 }");

            const ControlReply refused = Restore(broken);
            EXPECT_STREQ(refused.ErrorCode().c_str(), "restore_failed");
            EXPECT_NE(refused.ErrorMessage().find("gives no scene"), String::npos) << refused.ErrorMessage().c_str();
            EXPECT_STREQ(Text(kSceneFile).c_str(), good.c_str());
            EXPECT_STREQ(Text(kScript).c_str(), "return { kept = 1 }");
            EXPECT_TRUE(HasNode("Main", "Board"));
        }

        TEST_F(ProjectHistoryControlTest, AnEntryThatCannotBeReadIsToldOnceAndWhileItLasts) {
            const WarningToasts toasts;
            {
                // Changed, so that the capture has to read it: a file the newest point already holds is not opened
                WriteFile(_project / kScript, "return { locked = 1 }");
                const LockedFile lock(_project / kScript);
                if (!lock.IsLocked()) {
                    GTEST_SKIP() << kCannotLockMessage;
                }
                AgentWrites("first.txt", "1");
                AgentWrites("second.txt", "2");

                const ControlReply list = Call("project_history");
                ASSERT_TRUE(list.IsOk()) << list.ErrorMessage().c_str();
                EXPECT_STREQ(StringOf(list.Result(), "problem").c_str(), "Not in restore points, cannot be read: assets/scripts/a.luau");
                EXPECT_STREQ(RawOf(list.Result(), "leftOut").c_str(), R"(["assets/scripts/a.luau"])");
                const ControlReply one = Call("project_history", Format(R"({{"point":{}}})", Newest()));
                EXPECT_STREQ(RawOf(one.Result(), "leftOut").c_str(), R"(["assets/scripts/a.luau"])");
                ASSERT_EQ(toasts.texts.size(), 1u);
                EXPECT_STREQ(toasts.texts.front().c_str(), StringOf(list.Result(), "problem").c_str());
            }
            AgentWrites("third.txt", "3");

            const ControlReply list = Call("project_history");
            ASSERT_TRUE(list.IsOk()) << list.ErrorMessage().c_str();
            EXPECT_STREQ(StringOf(list.Result(), "problem").c_str(), "");
            EXPECT_STREQ(RawOf(list.Result(), "leftOut").c_str(), "");
            EXPECT_EQ(toasts.texts.size(), 1u);
        }

        TEST_F(ProjectHistoryControlTest, APointThatCannotBeMadeIsTold) {
            const WarningToasts toasts;
            const Path objects = _project / ".bagi-backup" / "history" / "objects";
            RemoveDirectory(objects);
            WriteFile(objects, "no folder");
            AgentWrites("notes.txt", "1");

            const ControlReply list = Call("project_history");
            ASSERT_TRUE(list.IsOk()) << list.ErrorMessage().c_str();
            EXPECT_TRUE(StringView(StringOf(list.Result(), "problem")).starts_with("No restore point: ")) << StringOf(list.Result(), "problem").c_str();
            EXPECT_EQ(toasts.texts.size(), 1u);
        }

        TEST_F(ProjectHistoryControlTest, ANullCountIsAnAbsentOne) {
            AgentWrites(kScript, "return { x = 1 }");

            const ControlReply list = Call("project_history", R"({"point":null,"limit":null})");

            ASSERT_TRUE(list.IsOk()) << list.ErrorMessage().c_str();
            EXPECT_EQ(IntOf(list.Result(), "total"), Optional<int64_t>(2));
        }

        TEST_F(ProjectHistoryControlTest, HistoryListsPointsAndTheFilesOfOne) {
            AgentWrites(kScript, "return { x = 1 }");

            const ControlReply list = Call("project_history", R"({"limit":1})");
            ASSERT_TRUE(list.IsOk()) << list.ErrorMessage().c_str();
            EXPECT_EQ(IntOf(list.Result(), "total"), Optional<int64_t>(2));
            EXPECT_EQ(BoolOf(list.Result(), "truncated"), Optional<bool>(true));

            const ControlReply one = Call("project_history", Format(R"({{"point":{}}})", Newest()));
            ASSERT_TRUE(one.IsOk()) << one.ErrorMessage().c_str();
            EXPECT_STREQ(StringOf(one.Result(), "author").c_str(), "agent");
            EXPECT_STREQ(RawOf(one.Result(), "changed").c_str(), R"(["assets/scripts/a.luau"])");

            EXPECT_STREQ(Call("project_history", R"({"point":99})").ErrorCode().c_str(), "unknown_point");
            EXPECT_STREQ(Restore(99).ErrorCode().c_str(), "unknown_point");
            EXPECT_STREQ(Call("project_restore", R"({"point":1,"paths":[]})").ErrorCode().c_str(), "invalid_params");
        }

    }  // namespace

}  // namespace BECore::Tests
