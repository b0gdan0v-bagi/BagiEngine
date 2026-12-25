#include <BECore/Application/RunMode.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelHotReload.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/AnimatorComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/EngineEnvironment.h>
#include <Common/GlbBuilder.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/ModelEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kModelPath = "assets/hot_reload_test/walker.glb";
        constexpr float kStep = 0.25f;
        constexpr float kTolerance = 1e-5f;

        // The model is shown by a hidden node and by a scene that is not the active one too
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Stage"><nodes>
    <node name="Hero"><components>
      <component type="TransformComponent"/>
      <component type="ModelRendererComponent" model="assets/hot_reload_test/walker.glb"/>
      <component type="AnimatorComponent" clip="walk"/>
    </components></node>
    <node name="Hidden"><components>
      <component type="TransformComponent"/>
      <component type="ModelRendererComponent" model="assets/hot_reload_test/walker.glb"/>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Backstage"><nodes>
    <node name="Extra"><components>
      <component type="TransformComponent"/>
      <component type="ModelRendererComponent" model="assets/hot_reload_test/walker.glb"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// The clip "walk" takes the only node @p reach units along X in 1 s
        Vector<uint8_t> MakeWalker(float reach) {
            GlbBuilder builder;
            builder.Accessor<float>("SCALAR", {0.0f, 1.0f});
            builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, reach, 0.0f, 0.0f});
            return builder.Build(R"("nodes":[{"name":"hips"}],)"
                                 R"("animations":[{"name":"walk","samplers":[{"input":0,"output":1}],"channels":[{"sampler":0,"target":{"node":0,"path":"translation"}}]}])");
        }

        class ReloadRecorder : public SubscriptionHolder {
        public:
            ReloadRecorder() {
                Subscribe<ModelEvents::ModelReloadedEvent, &ReloadRecorder::OnReloaded>(this);
            }

            size_t count = 0;

        private:
            void OnReloaded(const ModelEvents::ModelReloadedEvent&) {
                ++count;
            }
        };

    }  // namespace

    /// A content root of the test's own, watched over a fake backend and mounted for the loaders too
    class ModelHotReloadTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
            _base = AbsoluteNormalPath(TestTempDirectory("BagiEngineModelHotReloadTest"));
            MakeEmptyDirectory(_base);
            Write(MakeWalker(2.0f));

            FileSystem& engine = CoreManager::GetFileSystem();
            _engineLayers = engine.GetMountLayers(MountPoints::assets);
            ASSERT_TRUE(engine.Mount(MountPoints::assets, _base / "root" / "assets"));

            _fileSystem.AddContentRoot(_base / "root");
            _fileSystem.Initialize();
            _hotReload = MakeUnique<ModelHotReload>(_fileSystem, CoreManager::GetResourceManager(), [this] { return _isEditing; });
            _backend = New<FakeFileWatchBackend>();
            _watcher.Start(_backend);
            _hotReload->StartWatching(_watcher);
            // After the setup: TearDown runs for a skipped case too, and mounts `_engineLayers` back
            if constexpr (!kEditorBuilt) {
                GTEST_SKIP() << "the watcher takes a model in only in a build with the editor";
            }
        }

        void TearDown() override {
            _manager.Reset();
            _watcher.Stop();
            _hotReload.reset();
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
            FileSystem& engine = CoreManager::GetFileSystem();
            engine.Unmount(MountPoints::assets);
            for (const Path& layer : _engineLayers) {
                engine.Mount(MountPoints::assets, layer);
            }
            RemoveDirectory(_base);
        }

        Path FileOf(const char* name) const {
            return _base / "root" / "assets" / "hot_reload_test" / name;
        }

        void Write(const Vector<uint8_t>& bytes, const char* name = "walker.glb") {
            WriteFile(FileOf(name), StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        }

        /// What the platform reports for the file, taken and delivered past the settle window
        void Deliver(const char* name = "walker.glb") {
            _backend->Emit(FileOf(name));
            _now += 1.0;
            _watcher.Update(_now);
            _now += 1.0;
            _watcher.Update(_now);
        }

        void Load() {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kScenesXml));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            NodeOf("Stage"_intern, "Hidden").SetVisible(false);
        }

        void Step() {
            CoreManager::GetTime().Advance(kStep);
            _manager->UpdateAll();
        }

        SceneNode& NodeOf(PoolString scene, StringView node) const {
            return Require(FindNodeBelow(Require(_manager->GetSceneByName(scene)).GetRootNode(), node));
        }

        ModelRendererComponent& Renderer(PoolString scene, StringView node) const {
            return Require(NodeOf(scene, node).GetComponent<ModelRendererComponent>().Get());
        }

        ModelRendererComponent& Hero() const {
            return Renderer("Stage"_intern, "Hero");
        }

        /// How far along X the only node of the model of "Hero" stands in the pose
        float HeroX() const {
            return Hero().GetPose().locals.front().translation.x;
        }

        static IntrusivePtr<IResource> Cached(StringView path = kModelPath) {
            return CoreManager::GetResourceManager().GetCache().Get(PoolString::Intern(path));
        }

        Path _base;
        FileSystem _fileSystem;
        FileWatcher _watcher{_fileSystem};
        IntrusivePtr<FakeFileWatchBackend> _backend;
        UniquePtr<ModelHotReload> _hotReload;
        Vector<Path> _engineLayers;  // of the engine's `assets` mount, while the test's folder is one of them
        IntrusivePtr<SceneManager> _manager;
        double _now = 0.0;
        bool _isEditing = true;
    };

    TEST_F(ModelHotReloadTest, AChangedFileGivesEveryRendererOfItTheNewModelWithoutAnEdit) {
        ASSERT_NO_FATAL_FAILURE(Load());
        const IntrusivePtr<ModelResource> old = Hero().GetModel();
        ASSERT_TRUE(old);
        const SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        const size_t steps = history.GetSteps().GetStepCount();
        const bool wasDirty = history.IsDirty();

        Write(MakeWalker(4.0f));
        Deliver();

        const IntrusivePtr<ModelResource> fresh = Hero().GetModel();
        ASSERT_TRUE(fresh);
        EXPECT_NE(fresh.Get(), old.Get());
        EXPECT_EQ(fresh.Get(), Cached().Get());
        EXPECT_EQ(Renderer("Stage"_intern, "Hidden").GetModel().Get(), fresh.Get());
        EXPECT_EQ(Renderer("Backstage"_intern, "Extra").GetModel().Get(), fresh.Get());
        EXPECT_EQ(Hero()._model, PoolString::Intern(kModelPath));
        EXPECT_EQ(history.GetSteps().GetStepCount(), steps);
        EXPECT_EQ(history.IsDirty(), wasDirty);
    }

    TEST_F(ModelHotReloadTest, ARefusedFileKeepsTheModelAndSaysWhy) {
        ASSERT_NO_FATAL_FAILURE(Load());
        const IntrusivePtr<ModelResource> old = Hero().GetModel();
        const Vector<uint8_t> broken{'n', 'o', 't', ' ', 'a', ' ', 'm', 'o', 'd', 'e', 'l'};
        const auto refusal = ImportGlb({broken.data(), broken.size()});
        ASSERT_FALSE(refusal);

        const LogRecorder log;
        Write(broken);
        const Vector<AppliedFileChange> applied = _watcher.Apply();
        LogEvent::Flush();

        ASSERT_EQ(applied.size(), 1u);
        EXPECT_FALSE(applied.front().ok);
        EXPECT_EQ(applied.front().error, refusal.error());
        EXPECT_EQ(Hero().GetModel().Get(), old.Get());
        EXPECT_EQ(Cached().Get(), old.Get());
        EXPECT_EQ(log.Count(LogLevel::Warning, {kModelPath}), 1u);
    }

    TEST_F(ModelHotReloadTest, AFileFixedAfterAFailedLoadIsTakenIn) {
        Write({'b', 'a', 'd'});
        ASSERT_NO_FATAL_FAILURE(Load());
        ASSERT_FALSE(Hero().GetModel());

        Write(MakeWalker(2.0f));
        Deliver();

        EXPECT_TRUE(Hero().GetModel());
    }

    TEST_F(ModelHotReloadTest, ARemovedFileKeepsTheModel) {
        ASSERT_NO_FATAL_FAILURE(Load());
        const IntrusivePtr<ModelResource> old = Hero().GetModel();

        RemoveFileIfPresent(FileOf("walker.glb"));
        const Vector<AppliedFileChange> applied = _watcher.Apply();

        ASSERT_EQ(applied.size(), 1u);
        EXPECT_TRUE(applied.front().ok);
        EXPECT_EQ(Hero().GetModel().Get(), old.Get());
        EXPECT_EQ(Cached().Get(), old.Get());
    }

    TEST_F(ModelHotReloadTest, APathNobodyLoadedStaysOutOfTheCache) {
        const ReloadRecorder reloads;

        Write(MakeWalker(2.0f), "unused.glb");
        Deliver("unused.glb");

        EXPECT_FALSE(Cached("assets/hot_reload_test/unused.glb"));
        EXPECT_EQ(reloads.count, 0u);
    }

    TEST_F(ModelHotReloadTest, NothingIsTakenInOutsideTheEditor) {
        ASSERT_NO_FATAL_FAILURE(Load());
        const IntrusivePtr<ModelResource> old = Hero().GetModel();
        _isEditing = false;

        Write(MakeWalker(4.0f));
        Deliver();

        EXPECT_EQ(Hero().GetModel().Get(), old.Get());
        EXPECT_EQ(Cached().Get(), old.Get());
    }

    TEST_F(ModelHotReloadTest, APlayingAnimatorGoesOnWithItsClipOfTheNewModel) {
        ASSERT_NO_FATAL_FAILURE(Load());
        Step();
        ASSERT_NEAR(HeroX(), 2.0f * kStep, kTolerance);

        Write(MakeWalker(8.0f));
        Deliver();
        Step();

        EXPECT_NEAR(HeroX(), 8.0f * kStep, kTolerance) << "the clip starts again, over the new keys";
    }

}  // namespace BECore::Tests
