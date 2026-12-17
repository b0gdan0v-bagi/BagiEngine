// The list of scenes of a game: names, a new scene, add and remove, and one scene read from the file again (Scene/SceneCatalog, SceneManager).

#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kViewWidth = 840.0f;
        constexpr float kViewHeight = 800.0f;

        /// The `SceneConfig` of two scenes; Main has a view size and one node
        String TwoSceneConfig(StringView mainNodes) {
            return Format(R"(<SceneManager contentVersion="{}"><scenes>
  <scene type="Scene" name="Main" viewWidth="840" viewHeight="800"><nodes>{}</nodes></scene>
  <scene type="Scene" name="Other"><nodes><node name="Foreign"/></nodes></scene>
</scenes></SceneManager>)",
                          kContentVersion, mainNodes);
        }

        IntrusivePtr<SceneManager> TwoScenes() {
            auto manager = New<SceneManager>();
            EXPECT_TRUE(manager->AddScene(MakeNewScene("Main"_intern, nullptr)));
            EXPECT_TRUE(manager->AddScene(MakeNewScene("Other"_intern, nullptr)));
            manager->Initialize();
            return manager;
        }

    }  // namespace

    class SceneCatalogTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(SceneCatalogTest, AGoodNameIsInterned) {
        const IntrusivePtr<SceneManager> manager = TwoScenes();

        const auto name = ValidateSceneName(*manager, "Level 2");

        ASSERT_TRUE(name.has_value());
        EXPECT_EQ(name->ToStringView(), "Level 2");
    }

    TEST_F(SceneCatalogTest, ANameInAnotherScriptIsGood) {
        const IntrusivePtr<SceneManager> manager = TwoScenes();

        const auto name = ValidateSceneName(*manager, "Сцена 2");

        ASSERT_TRUE(name.has_value()) << name.error().c_str();
        EXPECT_EQ(name->ToStringView(), "Сцена 2");
    }

    TEST_F(SceneCatalogTest, ABadNameIsASentenceAndNothingIsInterned) {
        const IntrusivePtr<SceneManager> manager = TwoScenes();
        const String control = FreshText("tab") + "\tx";
        const String spaced = FreshText("spaced") + " ";
        const String tooLong(ReaderLimits::kMaxPoolStringBytes + 1, 'a');

        for (const String& bad : {String(), String(" Level"), spaced, control, tooLong, String("Main")}) {
            const auto name = ValidateSceneName(*manager, bad);
            ASSERT_FALSE(name.has_value()) << bad.c_str();
            EXPECT_FALSE(name.error().empty());
            EXPECT_EQ(name.error().back(), '.') << "a sentence the person reads: " << name.error().c_str();
        }
        EXPECT_FALSE(PoolString::Find(StringView(control)).has_value());
        EXPECT_FALSE(PoolString::Find(StringView(spaced)).has_value());
    }

    /// The template check over a file system of a temporary folder with one node file, `nodes/Hud`, and one that is not a node file
    class SceneTemplateTest : public SceneCatalogTest {
    protected:
        void SetUp() override {
            WriteFile(_temp.PathOf("root") + "/config/nodes/Hud.xml", Format(R"(<node name="Hud" contentVersion="{}"/>)", kContentVersion));
            WriteFile(_temp.PathOf("root") + "/config/nodes/Broken.xml", "<scene/>");
            _fileSystem.AddContentRoot(Path(_temp.PathOf("root")));
            _fileSystem.Initialize();
            _loader = MakeFileSystemNodeLoader(_fileSystem);
        }

        std::expected<PoolString, String> Validate(StringView ref) {
            return ValidateSceneTemplate(_loader, ref);
        }

        TestTempFolder _temp{"scene_template"};
        FileSystem _fileSystem;
        NodeFileLoader _loader;
    };

    TEST_F(SceneTemplateTest, NoTextIsNoTemplateAndAFileThatLoadsIsItsReference) {
        const auto none = Validate("");
        ASSERT_TRUE(none.has_value());
        EXPECT_TRUE(none->Empty());

        const auto hud = Validate("nodes/Hud");
        ASSERT_TRUE(hud.has_value());
        EXPECT_EQ(*hud, "nodes/Hud"_intern);
    }

    TEST_F(SceneTemplateTest, ABadReferenceAMissingFileAndAFileThatIsNoNodeAreSentencesAndNothingIsInterned) {
        constexpr StringView kNotInterned = "nodes/NeverInterned";
        const auto escaping = Validate("../Hud");
        const auto missing = Validate(kNotInterned);
        const auto broken = Validate("nodes/Broken");

        EXPECT_FALSE(escaping.has_value());
        EXPECT_FALSE(missing.has_value());
        EXPECT_FALSE(broken.has_value());
        EXPECT_NE(missing.error().find(kNotInterned.data()), String::npos);
        EXPECT_FALSE(PoolString::Find(kNotInterned).has_value());
    }

    TEST_F(SceneCatalogTest, AnAddedSceneIsAppendedNotActivatedAndANameIsKeptOnce) {
        const IntrusivePtr<SceneManager> manager = TwoScenes();

        EXPECT_TRUE(manager->AddScene(MakeNewScene("Third"_intern, nullptr)));

        ASSERT_EQ(manager->GetScenes().size(), 3u);
        EXPECT_EQ(manager->GetScenes()[2]->GetName(), "Third"_intern);
        EXPECT_EQ(manager->GetActiveScene(), manager->GetScenes()[0].Get());
        EXPECT_FALSE(manager->GetScenes()[2]->IsActive());
        EXPECT_EQ(manager->GetScenes()[2]->GetRootNode().GetName(), "Root"_intern) << "the manager initialized it";
        EXPECT_FALSE(manager->AddScene(MakeNewScene("Third"_intern, nullptr)));
        EXPECT_FALSE(manager->AddScene({}));
        EXPECT_EQ(manager->GetScenes().size(), 3u);
    }

    TEST_F(SceneCatalogTest, ARemovedSceneIsGoneButTheActiveOneStays) {
        const IntrusivePtr<SceneManager> manager = TwoScenes();
        Scene& active = Require(manager->GetActiveScene());
        Scene& other = Require(manager->GetSceneByName("Other"_intern));
        const IntrusivePtr<Scene> stranger = MakeNewScene("Stranger"_intern, nullptr);

        EXPECT_FALSE(manager->RemoveScene(active));
        EXPECT_FALSE(manager->RemoveScene(*stranger));
        EXPECT_TRUE(manager->RemoveScene(other));

        EXPECT_EQ(manager->GetScenes().size(), 1u);
        EXPECT_EQ(manager->GetSceneByName("Other"_intern), nullptr);
        EXPECT_EQ(manager->GetActiveScene(), &active);
    }

    class SceneCatalogConfigTest : public SceneCatalogTest {
    protected:
        void WriteConfig(StringView mainNodes) {
            WriteFile(_temp.PathOf("config") + "/SceneConfig.xml", TwoSceneConfig(mainNodes));
        }

        TestTempFolder _temp{"scene_reload_config"};
    };

    TEST_F(SceneCatalogConfigTest, ANewSceneTakesTheViewSizeOfTheSceneItIsLikeAndNoNodes) {
        WriteConfig("");
        const ScopedShippedConfig config{Path(_temp.PathOf("config"))};
        const IntrusivePtr<SceneManager> live = LoadSceneManagerFromConfig();
        live->Initialize();

        const IntrusivePtr<Scene> scene = MakeNewScene("Child"_intern, live->GetActiveScene());
        const IntrusivePtr<Scene> plain = MakeNewScene("Plain"_intern, nullptr);

        EXPECT_EQ(scene->GetName(), "Child"_intern);
        EXPECT_FLOAT_EQ(scene->GetViewWidth(), kViewWidth);
        EXPECT_FLOAT_EQ(scene->GetViewHeight(), kViewHeight);
        EXPECT_FLOAT_EQ(plain->GetViewWidth(), 0.0f);
    }

    TEST_F(SceneCatalogConfigTest, TheSceneComesBackFromTheFile) {
        WriteConfig(R"(<node name="FromFile"/>)");
        const ScopedShippedConfig config{Path(_temp.PathOf("config"))};
        const IntrusivePtr<SceneManager> live = LoadSceneManagerFromConfig();
        live->Initialize();
        Scene& main = Require(live->GetSceneByName("Main"_intern));
        main.CreateNode("Added"_intern)->SetGenerated(false);
        main.PrepareForSave();
        ASSERT_NE(FindNodeBelow(main.GetRootNode(), "Added"), nullptr);

        ASSERT_TRUE(ReloadSceneFromConfig(*live, "Main"_intern));

        EXPECT_EQ(FindNodeBelow(main.GetRootNode(), "Added"), nullptr);
        EXPECT_NE(FindNodeBelow(main.GetRootNode(), "FromFile"), nullptr);
        EXPECT_EQ(live->GetActiveScene(), &main);
    }

    TEST_F(SceneCatalogConfigTest, ASceneTheFileLacksChangesNothing) {
        WriteConfig("");
        const ScopedShippedConfig config{Path(_temp.PathOf("config"))};
        const IntrusivePtr<SceneManager> live = LoadSceneManagerFromConfig();
        live->Initialize();
        ASSERT_TRUE(live->AddScene(MakeNewScene("Unsaved"_intern, nullptr)));
        Scene& unsaved = Require(live->GetSceneByName("Unsaved"_intern));
        unsaved.CreateNode("Kept"_intern)->SetGenerated(false);
        bool sent = false;
        struct Listener : SubscriptionHolder {
            explicit Listener(bool& flag) : sent(flag) {
                Subscribe<ScenesWillRestoreEvent, &Listener::OnWill>(this);
            }
            void OnWill() {
                sent = true;
            }
            bool& sent;
        } listener(sent);

        EXPECT_FALSE(ReloadSceneFromConfig(*live, "Unsaved"_intern));
        EXPECT_FALSE(ReloadSceneFromConfig(*live, "Nowhere"_intern));

        EXPECT_FALSE(sent);
        EXPECT_NE(FindNodeBelow(unsaved.GetRootNode(), "Kept"), nullptr);
    }

}  // namespace BECore::Tests
