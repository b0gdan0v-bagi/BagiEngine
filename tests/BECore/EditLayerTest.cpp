#include <BECore/Application/CommandLine.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/FileSystem/EditLayer.h>
#include <BECore/FileSystem/FileSystem.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kShippedScene = "<SceneConfig value=\"shipped\"/>\n";
        constexpr StringView kShippedLibrary = "<TextureLibrary value=\"shipped\"/>\n";
        constexpr StringView kEditedScene = "<SceneConfig value=\"edited in an earlier page load\"/>\n";
        constexpr StringView kEditedLibrary = "<TextureLibrary value=\"edited in an earlier page load\"/>\n";

        String ValueOf(const ConfigManager& manager, PoolString name) {
            return manager.GetConfig(name).GetPugiNode().attribute("value").as_string();
        }

        /// The shipped content root and the folder that holds the edits of an earlier page load, as the page's layer does
        class EditLayerTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _base = TestTempDirectory("BagiEditLayerTest");
                MakeEmptyDirectory(_base);
                _root = _base / "root";
                _layer = _base / "layer";
                _sceneSource = _root / "config" / "SceneConfig.xml";
                WriteFile(_sceneSource, kShippedScene);
                WriteFile(_root / "config" / "TextureLibrary.xml", kShippedLibrary);
                MakeDirectory(_root / "assets");
                WriteFile(_layer / "config" / "SceneConfig.xml", kEditedScene);
                WriteFile(_layer / "config" / "TextureLibrary.xml", kEditedLibrary);
            }

            void TearDown() override {
                RemoveDirectory(_base);
            }

            Path _base;
            Path _root;
            Path _layer;
            Path _sceneSource;
        };

    }  // namespace

    TEST_F(EditLayerTest, TheArgumentGivesTheFolderBackThroughTheCommandLine) {
        // A mount point of a page holds "-" and "_" and never a space, but the rule is the flag's, so a hard folder is the better case
        for (const StringView folder : {"/bagi/edits/Game-_2fdemo_2f", "/tmp/a folder/with=equals", "relative/folder"}) {
            const String argument = MakeContentOverlayArgument(Path(folder));
            CommandLine line;
            line.Set(Vector<String>{String("--editor"), argument});

            const Optional<StringView> found = line.FindValue(kContentOverlayFlag);
            ASSERT_TRUE(found.has_value()) << argument.c_str();
            EXPECT_EQ(*found, folder);
        }
    }

    TEST_F(EditLayerTest, OffTheWebThereIsNoPageLayer) {
        EXPECT_EQ(GetEditLayerState(), EditLayerState::NotApplicable);
        EXPECT_TRUE(WebEditLayerDirectory().Empty());
        EXPECT_EQ(ReadEditLayerDiscardState(), EditLayerDiscardState::Idle);
        EXPECT_TRUE(ReadEditLayerDiscardError().empty());
    }

    TEST_F(EditLayerTest, TheDiscardRequestGoesToTheHandlerAndTheDefaultIsRestoredByAnEmptyOne) {
        int asked = 0;
        SetEditLayerDiscardHandler([&asked] { ++asked; });

        RequestEditLayerDiscard();
        RequestEditLayerDiscard();
        EXPECT_EQ(asked, 2);

        SetEditLayerDiscardHandler({});
        RequestEditLayerDiscard();  // the default on a desktop asks nobody
        EXPECT_EQ(asked, 2);
    }

    TEST_F(EditLayerTest, TheConfigsTheSceneAndTheSpriteLibraryReadWhatAnEarlierPageLoadEdited) {
        FileSystem fileSystem;
        fileSystem.AddContentRoot(_root);
        ASSERT_TRUE(fileSystem.SetContentOverlay(_layer));
        fileSystem.Initialize();
        ConfigManager manager(fileSystem);

        manager.Initialize();

        EXPECT_EQ(ValueOf(manager, ConfigNames::scene), "edited in an earlier page load");
        EXPECT_EQ(ValueOf(manager, ConfigNames::textureLibrary), "edited in an earlier page load");
    }

    TEST_F(EditLayerTest, ASaveWritesOnlyIntoTheLayerAndTheShippedFileStaysByteForByte) {
        FileSystem fileSystem;
        fileSystem.AddContentRoot(_root);
        ASSERT_TRUE(fileSystem.SetContentOverlay(_layer));
        fileSystem.Initialize();
        ConfigManager manager(fileSystem);
        manager.Initialize();
        manager.GetConfig(ConfigNames::scene).GetPugiNode().attribute("value") = "edited now";

        ASSERT_TRUE(manager.SaveConfig(ConfigNames::scene));

        EXPECT_EQ(ReadFile(_sceneSource), String(kShippedScene));
        EXPECT_NE(ReadFile(_layer / "config" / "SceneConfig.xml").find("edited now"), String::npos);
    }

    TEST_F(EditLayerTest, EmptyingTheLayerBringsTheShippedContentBackOnTheNextLoad) {
        // What "Discard my edits" does to the folder before the page reloads
        RemoveDirectory(_layer / "config");
        MakeDirectory(_layer / "config");
        FileSystem fileSystem;
        fileSystem.AddContentRoot(_root);
        ASSERT_TRUE(fileSystem.SetContentOverlay(_layer));
        fileSystem.Initialize();
        ConfigManager manager(fileSystem);

        manager.Initialize();

        EXPECT_EQ(ValueOf(manager, ConfigNames::scene), "shipped");
        EXPECT_EQ(ValueOf(manager, ConfigNames::textureLibrary), "shipped");
    }

}  // namespace BECore::Tests
