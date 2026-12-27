// A scene save against a SceneConfig that somebody else changed after the live scene was loaded from it (Scene/CLAUDE.md, "Saving").

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kChangedText = "changed on disk";
        constexpr float kLoadedWidth = 800.0f;
        constexpr float kOutsideWidth = 640.0f;

        /// What the two scenes of the file hold besides the node each always has
        struct FileContent {
            StringView main;
            StringView other;
            float mainWidth = kLoadedWidth;
        };

        constexpr StringView kOutsideNode = R"(<node name="Outside"/>)";
        constexpr StringView kConflictText = "<<<<<<< ours\n<SceneManager/>\n=======\n<SceneManager/>\n>>>>>>> theirs\n";

        String SceneConfigText(const FileContent& content) {
            return Format(R"(<SceneManager contentVersion="{}">
  <scenes>
    <scene type="Scene" name="Main" viewWidth="{}" viewHeight="600">
      <nodes>
        <node name="Box"/>{}
      </nodes>
    </scene>
    <scene type="Scene" name="Other">
      <nodes>
        <node name="Side"/>{}
      </nodes>
    </scene>
  </scenes>
</SceneManager>
)",
                          kContentVersion, content.mainWidth, content.main, content.other);
        }

    }  // namespace

    /// Two scenes loaded from a SceneConfig of a temporary folder; no watcher runs, so the manager learns of a change at a ReloadConfig alone
    class SceneSaveOutsideChange : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetSceneEditHistory().Clear();
            WriteOutside({});
            _config = MakeUnique<ScopedShippedConfig>(Path(_temp.PathOf("config")));
            _scenes = LoadSceneManagerFromConfig();
            _scenes->Initialize();
        }

        void TearDown() override {
            _scenes.Reset();
            _config.reset();
            CoreManager::GetSceneEditHistory().Clear();
        }

        String File() const {
            return _temp.PathOf("config") + "/SceneConfig.xml";
        }

        void WriteOutside(const FileContent& content) const {
            WriteFile(File(), SceneConfigText(content));
        }

        static ConfigManager& Configs() {
            return CoreManager::GetConfigManager();
        }

        static void Reload() {
            ASSERT_TRUE(Configs().ReloadConfig(ConfigNames::scene));
        }

        Scene& Main() const {
            return Require(_scenes->GetSceneByName("Main"_intern));
        }

        void AddMine() const {
            Main().CreateNode("Mine"_intern)->SetGenerated(false);
        }

        /// The reason of a refused save, empty when it wrote
        String Save(SceneSaveMode mode = SceneSaveMode::Compare) const {
            const auto saved = SaveSceneToConfig(Configs(), Main(), mode);
            return saved ? String() : String(saved.error());
        }

        bool FileHas(StringView text) const {
            return ReadFile(File()).find(String(text).c_str()) != String::npos;
        }

        TestTempFolder _temp{"scene_save_outside"};
        UniquePtr<ScopedShippedConfig> _config;
        IntrusivePtr<SceneManager> _scenes;
    };

    TEST_F(SceneSaveOutsideChange, ASaveOverASceneChangedAndReadAgainIsRefused) {
        AddMine();
        WriteOutside({.main = kOutsideNode});
        const String outside = ReadFile(File());
        ASSERT_NO_FATAL_FAILURE(Reload());
        EXPECT_TRUE(SceneSourceChanged(Configs(), Main()));

        EXPECT_NE(Save().find(kChangedText.data()), String::npos);

        EXPECT_EQ(ReadFile(File()), outside);
    }

    TEST_F(SceneSaveOutsideChange, ASaveOverAnEditNobodyReadIsRefusedAndTheDocumentIsNotPatched) {
        AddMine();
        WriteOutside({.main = kOutsideNode});
        const String outside = ReadFile(File());

        EXPECT_NE(Save().find(kChangedText.data()), String::npos);

        EXPECT_EQ(ReadFile(File()), outside);
        const pugi::xml_node main = FindSceneElement(Configs().GetConfig(ConfigNames::scene).GetPugiNode(), "Main");
        EXPECT_FALSE(main.child("nodes").find_child_by_attribute("name", "Mine"));
    }

    TEST_F(SceneSaveOutsideChange, ASaveOverConflictMarkersIsRefused) {
        AddMine();
        WriteFile(File(), kConflictText);
        ASSERT_FALSE(Configs().ReloadConfig(ConfigNames::scene));

        EXPECT_NE(Save().find(kChangedText.data()), String::npos);

        EXPECT_EQ(ReadFile(File()), String(kConflictText));
    }

    TEST_F(SceneSaveOutsideChange, AnOverwriteWritesTheSceneOverTheChange) {
        AddMine();
        WriteOutside({.main = kOutsideNode});
        ASSERT_NO_FATAL_FAILURE(Reload());

        EXPECT_EQ(Save(SceneSaveMode::Overwrite), "");

        EXPECT_TRUE(FileHas("Mine"));
        EXPECT_FALSE(FileHas("Outside"));
        EXPECT_FALSE(SceneSourceChanged(Configs(), Main()));
    }

    TEST_F(SceneSaveOutsideChange, AChangeOfAnotherSceneIsKeptByTheSave) {
        AddMine();
        WriteOutside({.other = kOutsideNode});
        ASSERT_NO_FATAL_FAILURE(Reload());

        EXPECT_EQ(Save(), "");

        EXPECT_TRUE(FileHas("Mine"));
        EXPECT_TRUE(FileHas("Outside"));
    }

    TEST_F(SceneSaveOutsideChange, ASaveComparesWithWhatTheLastOneWrote) {
        AddMine();
        ASSERT_EQ(Save(), "");
        ASSERT_NO_FATAL_FAILURE(Reload());
        EXPECT_FALSE(SceneSourceChanged(Configs(), Main()));
        Main().CreateNode("More"_intern)->SetGenerated(false);

        EXPECT_EQ(Save(), "");

        EXPECT_TRUE(FileHas("More"));
    }

    TEST_F(SceneSaveOutsideChange, ASceneRemovedOutsideIsNotPutBack) {
        WriteFile(File(), Format(R"(<SceneManager contentVersion="{}"><scenes><scene type="Scene" name="Other"/></scenes></SceneManager>)", kContentVersion));
        ASSERT_NO_FATAL_FAILURE(Reload());

        EXPECT_NE(Save().find(kChangedText.data()), String::npos);

        EXPECT_FALSE(FileHas("Main"));
    }

    TEST_F(SceneSaveOutsideChange, AReloadedSceneTakesTheViewSizeSoASaveKeepsIt) {
        WriteOutside({.main = kOutsideNode, .mainWidth = kOutsideWidth});
        ASSERT_NO_FATAL_FAILURE(Reload());

        ASSERT_TRUE(ReloadSceneFromConfig(*_scenes, "Main"_intern));

        EXPECT_FLOAT_EQ(Main().GetDefaultViewSize().x, kOutsideWidth);
        AddMine();
        EXPECT_EQ(Save(), "");
        EXPECT_TRUE(FileHas("Outside"));
        EXPECT_TRUE(FileHas(R"(viewWidth="640")"));
    }

    TEST_F(SceneSaveOutsideChange, AFailedWriteDoesNotMakeTheNextSaveRefuse) {
        AddMine();
        const String loaded = ReadFile(File());
        RemoveFileIfPresent(File());
        MakeDirectory(File());
        // A folder cannot be compared with, so the write is tried, and it cannot replace the folder
        EXPECT_NE(Save().find("could not be written"), String::npos);
        RemoveDirectory(File());
        WriteFile(File(), loaded);

        EXPECT_EQ(Save(), "");

        EXPECT_TRUE(FileHas("Mine"));
    }

    TEST_F(SceneSaveOutsideChange, ADeleteOverAnEditNobodyReadIsRefusedWithTheReason) {
        WriteOutside({.other = kOutsideNode});
        const String outside = ReadFile(File());

        const auto removed = RemoveSceneFromConfig(Configs(), "Main");

        ASSERT_FALSE(removed.has_value());
        EXPECT_NE(removed.error().find(kChangedText), StringView::npos);
        EXPECT_EQ(ReadFile(File()), outside);
    }

}  // namespace BECore::Tests
