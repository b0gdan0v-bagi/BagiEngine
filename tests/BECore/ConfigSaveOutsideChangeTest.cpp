#include <BECore/Config/ConfigManager.h>
#include <BECore/ContentRootConfigTest.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/Cook/ContentRootRead.h>
#include <BECore/FileSystem/FileSystem.h>
#include <Common/ConfigReloadSupport.h>
#include <Common/CookTestSupport.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/ConfigEvents.h>

namespace BECore::Tests {

    namespace {

        const PoolString kConfig = "DiskConfig"_intern;

        constexpr StringView kLoadedText = "<DiskConfig value=\"loaded\"/>\n";
        constexpr StringView kOutsideText = "<DiskConfig value=\"outside\"/>\n";
        constexpr StringView kConflictText = "<<<<<<< ours\n<DiskConfig value=\"a\"/>\n=======\n<DiskConfig value=\"b\"/>\n>>>>>>> theirs\n";

        void SetRootValue(const ConfigManager& manager, PoolString name, const char* value) {
            manager.GetConfig(name).GetPugiNode().attribute("value") = value;
        }

        String RootValue(const ConfigManager& manager, PoolString name) {
            return String(manager.GetConfig(name).GetPugiNode().attribute("value").as_string());
        }

    }  // namespace

    /// One config, loaded and then changed by somebody else; no watcher runs, so the manager does not know
    class ConfigSaveOutsideChange : public ConfigReloadFixture {
    protected:
        const char* TempPrefix() const override {
            return "cfg_outside";
        }

        void WriteConfigFiles() override {
            WriteFile(_dir / "DiskConfig.xml", kLoadedText);
        }

        Path File() const {
            return _dir / "DiskConfig.xml";
        }
    };

    TEST_F(ConfigSaveOutsideChange, ASaveOverAnEditNobodyReadIsRefusedAndTheBytesStay) {
        ASSERT_EQ(_manager.GetConfigDiskState(kConfig), ConfigDiskState::Same);
        SetRootValue(_manager, kConfig, "mine");
        WriteFile(File(), kOutsideText);
        ChangeRecorder changes;

        EXPECT_FALSE(_manager.SaveConfig(kConfig));

        EXPECT_EQ(ReadFile(File()), String(kOutsideText));
        EXPECT_EQ(_manager.GetConfigDiskState(kConfig), ConfigDiskState::Changed);
        EXPECT_EQ(RootValue(_manager, kConfig), "mine");
        EXPECT_TRUE(changes.names.empty());
    }

    TEST_F(ConfigSaveOutsideChange, ASaveAfterAReloadThatFailedIsRefused) {
        WriteFile(File(), kConflictText);
        ASSERT_FALSE(_manager.ReloadConfig(kConfig));

        EXPECT_FALSE(_manager.SaveConfig(kConfig));

        EXPECT_EQ(ReadFile(File()), String(kConflictText));
    }

    TEST_F(ConfigSaveOutsideChange, AReloadTakesTheEditInAndTheNextSaveWrites) {
        WriteFile(File(), kOutsideText);
        ASSERT_FALSE(_manager.SaveConfig(kConfig));
        ASSERT_TRUE(_manager.ReloadConfig(kConfig));
        SetRootValue(_manager, kConfig, "mine");

        EXPECT_TRUE(_manager.SaveConfig(kConfig));

        EXPECT_NE(ReadFile(File()).find("value=\"mine\""), String::npos);
    }

    TEST_F(ConfigSaveOutsideChange, ASecondSaveComparesWithWhatTheFirstOneWrote) {
        SetRootValue(_manager, kConfig, "first");
        ASSERT_TRUE(_manager.SaveConfig(kConfig));
        EXPECT_EQ(_manager.GetConfigDiskState(kConfig), ConfigDiskState::Same);
        SetRootValue(_manager, kConfig, "second");

        EXPECT_TRUE(_manager.SaveConfig(kConfig));

        EXPECT_NE(ReadFile(File()).find("value=\"second\""), String::npos);
    }

    TEST_F(ConfigSaveOutsideChange, ASaveOfAnUnchangedDocumentKeepsTheBaseline) {
        ASSERT_TRUE(_manager.SaveConfig(kConfig));
        SetRootValue(_manager, kConfig, "mine");

        EXPECT_TRUE(_manager.SaveConfig(kConfig));
    }

    TEST_F(ConfigSaveOutsideChange, TheOldTextPutBackIsNoChange) {
        WriteFile(File(), kOutsideText);
        ASSERT_FALSE(_manager.SaveConfig(kConfig));
        WriteFile(File(), kLoadedText);
        SetRootValue(_manager, kConfig, "mine");

        EXPECT_TRUE(_manager.SaveConfig(kConfig));
    }

    TEST_F(ConfigSaveOutsideChange, ASaveOverTheDiskWritesWhateverTheFileHolds) {
        SetRootValue(_manager, kConfig, "mine");
        WriteFile(File(), kConflictText);
        ChangeRecorder changes;

        ASSERT_TRUE(_manager.SaveConfigOverDisk(kConfig));

        EXPECT_NE(ReadFile(File()).find("value=\"mine\""), String::npos);
        EXPECT_EQ(_manager.GetConfigDiskState(kConfig), ConfigDiskState::Same);
        ASSERT_EQ(changes.causes.size(), 1u);
        EXPECT_EQ(changes.causes[0], ConfigEvents::ConfigChangeCause::Saved);
    }

    TEST_F(ConfigSaveOutsideChange, TheStateTellsAFileThatIsGoneFromOneThatCannotBeRead) {
        ASSERT_TRUE(RemoveFile(File().View()));
        EXPECT_EQ(_manager.GetConfigDiskState(kConfig), ConfigDiskState::Gone);

        MakeDirectory(File());

        EXPECT_EQ(_manager.GetConfigDiskState(kConfig), ConfigDiskState::Unreadable);
    }

    /// The content overlay: the file a save would replace is the copy there, once somebody made one
    class ConfigSaveOutsideChangeOverlay : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = TestTempDirectory("cfg_outside_overlay");
            MakeEmptyDirectory(_base);
            WriteFile(Source(), kLoadedText);
            _fileSystem.AddContentRoot(_base / "root");
            ASSERT_TRUE(_fileSystem.SetContentOverlay(_base / "overlay"));
            _fileSystem.Initialize();
            _manager.Initialize();
        }

        void TearDown() override {
            RemoveDirectory(_base);
        }

        Path Source() const {
            return _base / "root" / "config" / "DiskConfig.xml";
        }

        Path Copy() const {
            return _base / "overlay" / "config" / "DiskConfig.xml";
        }

        Path _base;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
    };

    TEST_F(ConfigSaveOutsideChangeOverlay, ACopyMadeAfterTheLoadIsNotWrittenOverAndAReloadReadsIt) {
        SetRootValue(_manager, kConfig, "mine");
        WriteFile(Copy(), kOutsideText);

        EXPECT_FALSE(_manager.SaveConfig(kConfig));
        EXPECT_EQ(ReadFile(Copy()), String(kOutsideText));

        ASSERT_TRUE(_manager.ReloadConfig(kConfig));
        EXPECT_EQ(RootValue(_manager, kConfig), "outside");
        EXPECT_TRUE(_manager.SaveConfig(kConfig));
        EXPECT_EQ(ReadFile(Source()), String(kLoadedText));
    }

    TEST_F(ConfigSaveOutsideChangeOverlay, AnEditOfTheSourceIsNotCopiedOver) {
        SetRootValue(_manager, kConfig, "mine");
        WriteFile(Source(), kOutsideText);

        EXPECT_FALSE(_manager.SaveConfig(kConfig));

        EXPECT_FALSE(GetFileInfo(Copy().View()).has_value());
    }

    TEST(ConfigSaveOutsideChangeContent, ADocumentOfAContentRootEditedOnDiskIsNotWrittenOver) {
        EngineEnvironment::EnsureCoreServices();
        CookTestTree tree;
        tree.MountSources("assets");
        ContentRoot root;
        root.name = "game";
        root.mount = "assets";
        root.folder = "content";
        root.types.push_back(ContentRootFolderOf<RootConfigTestData::CfgRootGem>("gems"));
        ContentRootRegistry roots;
        roots.Register(std::move(root));
        constexpr StringView kRelative = "content/gems/ruby.asset.xml";
        tree.WriteIn(0, "assets", kRelative, R"(<asset value="loaded"/>)");
        ConfigManager manager(tree.Sources());
        manager.Initialize();
        manager.LoadContentRoots(roots);
        const PoolString name = "game/gems/ruby"_intern;
        ASSERT_TRUE(manager.HasConfig(name));
        SetRootValue(manager, name, "mine");
        constexpr StringView kOutside = R"(<asset value="outside"/>)";
        tree.WriteIn(0, "assets", kRelative, kOutside);

        EXPECT_FALSE(manager.SaveConfig(name));

        EXPECT_EQ(ReadFile(tree.SourceRoot(0, "assets") / kRelative), String(kOutside));
        EXPECT_EQ(manager.GetConfigDiskState(name), ConfigDiskState::Changed);
    }

}  // namespace BECore::Tests
