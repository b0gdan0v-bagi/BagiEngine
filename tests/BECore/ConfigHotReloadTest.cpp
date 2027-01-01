#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/PollingFileWatchBackend.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/New.h>
#include <Common/ConfigReloadSupport.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Events/ConfigEvents.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        const PoolString kHot = "HotConfig"_intern;
        constexpr StringView kHotText = "<HotConfig value=\"one\"/>\n";
        constexpr StringView kOtherText = "<OtherConfig value=\"other\"/>\n";

        /// A reason is one line for a banner, never a dump of the file
        constexpr size_t kMaxReasonLength = 200;

    }  // namespace

    /// The folder holds two configs: the one the cases change and the one they leave alone
    class ConfigHotReloadTest : public ConfigReloadFixture {
    protected:
        const char* TempPrefix() const override {
            return "cfg_hot";
        }

        void WriteConfigFiles() override {
            WriteFile(_dir / "HotConfig.xml", kHotText);
            WriteFile(_dir / "OtherConfig.xml", kOtherText);
        }

        /// The `value` attribute of the root of the config @p name, empty when there is none
        String ValueOf(PoolString name) const {
            const auto value = _manager.GetConfig(name).ParseAttribute<StringView>("value");
            return value ? String(value->data(), value->size()) : String();
        }

        String HotValue() const {
            return ValueOf(kHot);
        }

        Path HotPath() const {
            return _dir / "HotConfig.xml";
        }
    };

    TEST_F(ConfigHotReloadTest, AnExternalWriteReloadsTheConfigAndEmitsOnce) {
        StartOnFake();
        ChangeRecorder recorder;
        WriteFile(HotPath(), "<HotConfig value=\"two\"/>\n");

        PostAndSettle(HotPath());

        ASSERT_EQ(recorder.names.size(), 1u);
        EXPECT_EQ(recorder.names[0], kHot);
        EXPECT_EQ(HotValue(), "two");
    }

    TEST_F(ConfigHotReloadTest, ARenameOverSaveReloadsTheConfigOnce) {
        StartOnFake();
        ChangeRecorder recorder;
        const Path temp = _dir / "HotConfig.xml.tmp";

        WriteFile(temp, "<HotConfig value=\"three\"/>\n");
        _fake->Emit(temp);
        _watcher.Update(_now);
        const auto renamed = RenameFile(temp, HotPath());
        ASSERT_TRUE(renamed) << renamed.error().c_str();
        PostAndSettle(HotPath());

        ASSERT_EQ(recorder.names.size(), 1u);
        EXPECT_EQ(HotValue(), "three");
    }

    TEST_F(ConfigHotReloadTest, TheManagersOwnSaveEmitsOnceAndItsEchoEmitsNothing) {
        StartOnFake();
        ChangeRecorder recorder;
        _manager.GetConfig(kHot).GetPugiNode().append_attribute("extra") = "saved";

        ASSERT_TRUE(_manager.SaveConfig(kHot));
        EXPECT_EQ(recorder.names.size(), 1u) << "the save";

        PostAndSettle(HotPath());
        EXPECT_EQ(recorder.names.size(), 1u) << "the echo of the save";
        EXPECT_EQ(String(_manager.GetConfig(kHot).GetPugiNode().attribute("extra").as_string()), "saved");
    }

    TEST_F(ConfigHotReloadTest, SaveConfigTextWritesTheBytesGivenAndItsEchoEmitsNothing) {
        StartOnFake();
        ChangeRecorder recorder;
        constexpr StringView kText = "<?xml version='1.0'?>\r\n<!-- kept -->\r\n<HotConfig   value='written' />";

        ASSERT_TRUE(_manager.SaveConfigText(kHot, kText));

        EXPECT_EQ(ReadFile(HotPath()), kText);
        EXPECT_EQ(HotValue(), "written");
        ASSERT_EQ(recorder.causes.size(), 1u);
        EXPECT_EQ(recorder.causes[0], ConfigEvents::ConfigChangeCause::Saved);
        PostAndSettle(HotPath());
        EXPECT_EQ(recorder.names.size(), 1u) << "the echo of the save";
    }

    TEST_F(ConfigHotReloadTest, SaveConfigTextRefusesAnUnknownNameAndATextThatDoesNotParse) {
        ChangeRecorder recorder;
        const LogRecorder log;

        EXPECT_FALSE(_manager.SaveConfigText("NoSuchConfig"_intern, kHotText));
        EXPECT_FALSE(_manager.SaveConfigText(kHot, "<HotConfig value=\"broken\">"));

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"SaveConfigText"}), 2u);
        EXPECT_EQ(ReadFile(HotPath()), kHotText);
        EXPECT_EQ(HotValue(), "one");
        EXPECT_TRUE(recorder.names.empty());
    }

    TEST_F(ConfigHotReloadTest, SaveConfigTextThroughASymbolicLinkKeepsTheLinkAsTheConfigsFile) {
        const TestTempFolder elsewhere("cfg_hot_linked");
        const Path linked(elsewhere.Write("linked.xml", String(kHotText)));
        const auto removed = RemoveFile(HotPath());
        ASSERT_TRUE(removed) << removed.error().c_str();
        CreateSymlink(HotPath(), linked);
        StartOnFake();
        ChangeRecorder recorder;

        ASSERT_TRUE(_manager.SaveConfigText(kHot, "<HotConfig value=\"saved\"/>\n"));

        EXPECT_TRUE(IsSymbolicLink(HotPath()));
        EXPECT_EQ(ReadFile(linked), "<HotConfig value=\"saved\"/>\n");
        EXPECT_EQ(_manager.GetConfigFilePath(kHot), HotPath());
        PostAndSettle(HotPath());
        WriteFile(HotPath(), "<HotConfig value=\"two\"/>\n");
        PostAndSettle(HotPath());
        EXPECT_EQ(HotValue(), "two");
        EXPECT_EQ(recorder.names.size(), 2u) << "the save and the later edit";
    }

    TEST_F(ConfigHotReloadTest, SaveConfigTextWritesIntoTheContentOverlay) {
        const Path overlay = TestTempDirectory("cfg_hot_overlay");
        MakeEmptyDirectory(overlay);
        const auto set = _fileSystem.SetContentOverlay(overlay);
        ASSERT_TRUE(set) << set.error().c_str();

        ASSERT_TRUE(_manager.SaveConfigText(kHot, "<HotConfig value=\"overlaid\"/>"));

        EXPECT_EQ(ReadFile(HotPath()), kHotText);
        const Path written = _manager.GetConfigFilePath(kHot);
        EXPECT_NE(written, HotPath());
        EXPECT_EQ(ReadFile(written), "<HotConfig value=\"overlaid\"/>");
        RemoveDirectory(overlay);
    }

    TEST_F(ConfigHotReloadTest, ARewriteWithTheSameTextEmitsNothing) {
        StartOnFake();
        ChangeRecorder recorder;
        WriteFile(HotPath(), kHotText);

        PostAndSettle(HotPath());

        EXPECT_TRUE(recorder.names.empty());
    }

    TEST_F(ConfigHotReloadTest, AFileThatDoesNotParseKeepsTheOldDocumentAndEmitsNothing) {
        StartOnFake();
        ChangeRecorder recorder;
        const LogRecorder log;
        WriteFile(HotPath(), "<HotConfig value=\"broken\"");

        PostAndSettle(HotPath());
        LogEvent::Flush();

        EXPECT_TRUE(recorder.names.empty());
        EXPECT_EQ(HotValue(), "one");
        EXPECT_EQ(log.Count(LogLevel::Error, {"HotConfig"}), 1u);
    }

    TEST_F(ConfigHotReloadTest, AFileThatDoesNotParseEmitsTheFailureOnceAndALaterGoodFileTheChange) {
        StartOnFake();
        ChangeRecorder changes;
        FailureRecorder failures;
        WriteFile(HotPath(), "<HotConfig value=\"broken\"");

        PostAndSettle(HotPath());

        ASSERT_EQ(failures.names.size(), 1u);
        EXPECT_EQ(failures.names[0], kHot);
        EXPECT_FALSE(failures.reasons[0].empty());
        EXPECT_LT(failures.reasons[0].size(), kMaxReasonLength);
        EXPECT_EQ(failures.lastThread, std::this_thread::get_id());
        EXPECT_TRUE(changes.names.empty());
        EXPECT_EQ(HotValue(), "one") << "the old document is kept";

        WriteFile(HotPath(), "<HotConfig value=\"two\"/>\n");
        PostAndSettle(HotPath());

        EXPECT_EQ(failures.names.size(), 1u);
        ASSERT_EQ(changes.names.size(), 1u);
        EXPECT_EQ(HotValue(), "two");
    }

    TEST_F(ConfigHotReloadTest, ReturningToTheLoadedTextAfterAFailureIsAChangeOnce) {
        StartOnFake();
        ChangeRecorder changes;
        WriteFile(HotPath(), "<HotConfig value=\"broken\"");
        PostAndSettle(HotPath());

        WriteFile(HotPath(), kHotText);
        PostAndSettle(HotPath());
        ASSERT_EQ(changes.names.size(), 1u);
        EXPECT_EQ(changes.names[0], kHot);

        WriteFile(HotPath(), kHotText);
        PostAndSettle(HotPath());
        EXPECT_EQ(changes.names.size(), 1u);
    }

    TEST_F(ConfigHotReloadTest, TheEchoOfASaveOverAFileThatDidNotParseEmitsNothing) {
        StartOnFake();
        ChangeRecorder changes;
        WriteFile(HotPath(), "<HotConfig value=\"broken\"");
        PostAndSettle(HotPath());

        ASSERT_TRUE(_manager.SaveConfigOverDisk(kHot));
        PostAndSettle(HotPath());

        ASSERT_EQ(changes.causes.size(), 1u);
        EXPECT_EQ(changes.causes[0], ConfigEvents::ConfigChangeCause::Saved);
    }

    TEST_F(ConfigHotReloadTest, TheEchoOfASaveConfigTextOverAFileThatDidNotParseEmitsNothing) {
        StartOnFake();
        ChangeRecorder changes;
        WriteFile(HotPath(), "<HotConfig value=\"broken\"");
        PostAndSettle(HotPath());

        ASSERT_TRUE(_manager.SaveConfigText(kHot, "<HotConfig value=\"saved\"/>\n"));
        PostAndSettle(HotPath());

        ASSERT_EQ(changes.causes.size(), 1u);
        EXPECT_EQ(changes.causes[0], ConfigEvents::ConfigChangeCause::Saved);
    }

    TEST_F(ConfigHotReloadTest, AFileThatIsGoneEmitsTheFailure) {
        StartOnFake();
        FailureRecorder failures;
        const auto removed = RemoveFile(HotPath());
        ASSERT_TRUE(removed) << removed.error().c_str();

        PostAndSettle(HotPath());

        ASSERT_EQ(failures.names.size(), 1u);
        EXPECT_EQ(failures.names[0], kHot);
        EXPECT_EQ(HotValue(), "one");
    }

    TEST_F(ConfigHotReloadTest, ReloadConfigByHandEmitsNoFailure) {
        FailureRecorder failures;
        WriteFile(HotPath(), "<HotConfig value=\"broken\"");

        EXPECT_FALSE(_manager.ReloadConfig(kHot));

        EXPECT_TRUE(failures.names.empty());
    }

    TEST_F(ConfigHotReloadTest, ANewFileIsLoadedAndAnnouncedOnce) {
        StartOnFake();
        ChangeRecorder recorder;
        const Path file = _dir / "NewConfig.xml";
        WriteFile(file, "<NewConfig value=\"new\"/>\n");

        PostAndSettle(file);
        PostAndSettle(file);

        ASSERT_TRUE(_manager.HasConfig("NewConfig"_intern));
        EXPECT_EQ(ValueOf("NewConfig"_intern), "new");
        ASSERT_EQ(recorder.names.size(), 1u);
        EXPECT_EQ(recorder.names[0], "NewConfig"_intern);
        EXPECT_EQ(recorder.causes[0], ConfigEvents::ConfigChangeCause::Added);
    }

    TEST_F(ConfigHotReloadTest, ANewFileInASubfolderIsLoadedByItsStemAndALaterEditReloadsIt) {
        StartOnFake();
        ChangeRecorder recorder;
        MakeDirectory(_dir / "sub");
        const Path file = _dir / "sub" / "Deep.xml";
        WriteFile(file, "<Deep value=\"one\"/>\n");
        PostAndSettle(file);

        WriteFile(file, "<Deep value=\"two\"/>\n");
        PostAndSettle(file);

        const Vector<ConfigEvents::ConfigChangeCause> expected = {ConfigEvents::ConfigChangeCause::Added, ConfigEvents::ConfigChangeCause::Reloaded};
        EXPECT_TRUE(recorder.causes == expected);
        EXPECT_EQ(ValueOf("Deep"_intern), "two");
    }

    TEST_F(ConfigHotReloadTest, ANewFileThatDoesNotParseIsAFailureAndTheNextWriteLoadsIt) {
        StartOnFake();
        ChangeRecorder changes;
        FailureRecorder failures;
        const Path file = _dir / "Late.xml";
        WriteFile(file, "");

        PostAndSettle(file);

        EXPECT_FALSE(_manager.HasConfig("Late"_intern));
        EXPECT_TRUE(changes.names.empty());
        ASSERT_EQ(failures.names.size(), 1u);
        EXPECT_EQ(failures.names[0], "Late"_intern);
        EXPECT_FALSE(failures.reasons[0].empty());
        EXPECT_LT(failures.reasons[0].size(), kMaxReasonLength);

        WriteFile(file, "<Late value=\"fixed\"/>\n");
        PostAndSettle(file);

        EXPECT_EQ(failures.names.size(), 1u);
        ASSERT_EQ(changes.causes.size(), 1u);
        EXPECT_EQ(changes.causes[0], ConfigEvents::ConfigChangeCause::Added);
        EXPECT_EQ(ValueOf("Late"_intern), "fixed");
    }

    TEST_F(ConfigHotReloadTest, ANewFileOfALoadedStemIsNotRead) {
        StartOnFake();
        ChangeRecorder changes;
        FailureRecorder failures;
        MakeDirectory(_dir / "sub");
        const Path file = _dir / "sub" / "HotConfig.xml";
        WriteFile(file, "<HotConfig value=\"second\"/>\n");

        PostAndSettle(file);

        EXPECT_EQ(HotValue(), "one");
        EXPECT_EQ(_manager.GetConfigFilePath(kHot), HotPath());
        EXPECT_TRUE(changes.names.empty());
        EXPECT_TRUE(failures.names.empty());
    }

    TEST_F(ConfigHotReloadTest, ANewStemWithAnXmlAndABinInOneFolderIsAFailure) {
        StartOnFake();
        ChangeRecorder changes;
        FailureRecorder failures;
        WriteFile(_dir / "Pair.xml", "<Pair/>\n");
        WriteFile(_dir / "Pair.bin", "not read");

        PostAndSettle(_dir / "Pair.xml");

        EXPECT_FALSE(_manager.HasConfig("Pair"_intern));
        EXPECT_TRUE(changes.names.empty());
        ASSERT_EQ(failures.names.size(), 1u);
        EXPECT_EQ(failures.names[0], "Pair"_intern);
    }

    TEST_F(ConfigHotReloadTest, ANewNodeFileYieldsItsStemToANewConfigFileAsAtStart) {
        StartOnFake();
        MakeDirectory(_dir / "nodes");
        WriteFile(_dir / "Thing.xml", "<Thing value=\"config\"/>\n");
        WriteFile(_dir / "nodes" / "Thing.xml", "<node value=\"node\"/>\n");

        PostAndSettle(_dir / "nodes" / "Thing.xml");

        EXPECT_EQ(ValueOf("Thing"_intern), "config");
        EXPECT_EQ(_manager.GetConfigFilePath("Thing"_intern), _dir / "Thing.xml");
    }

    TEST_F(ConfigHotReloadTest, ApplyLoadsANewFileAndReportsOneThatCannotBeLoaded) {
        StartOnFake();
        WriteFile(_dir / "Good.xml", "<Good value=\"applied\"/>\n");
        WriteFile(_dir / "Bad.xml", "<Bad value=\"broken\"");

        const Vector<PendingFileChange> pending = _watcher.Rescan();
        const Vector<AppliedFileChange> applied = _watcher.Apply();

        ASSERT_EQ(pending.size(), 2u);
        EXPECT_EQ(pending[0].kind, FileChangeKind::Added);
        EXPECT_EQ(pending[1].kind, FileChangeKind::Added);
        ASSERT_EQ(applied.size(), 2u);
        for (const AppliedFileChange& change : applied) {
            const bool good = change.virtualPath.ToStringView().ends_with("Good.xml");
            EXPECT_EQ(change.ok, good);
            EXPECT_EQ(change.error.empty(), good);
        }
        EXPECT_EQ(ValueOf("Good"_intern), "applied");
        EXPECT_FALSE(_manager.HasConfig("Bad"_intern));
    }

    /// The folder also holds a config that does not parse at start
    class ConfigHotReloadBrokenStartTest : public ConfigHotReloadTest {
    protected:
        void WriteConfigFiles() override {
            ConfigHotReloadTest::WriteConfigFiles();
            WriteFile(_dir / "Broken.xml", "<Broken value=\"one\"");
        }
    };

    TEST_F(ConfigHotReloadBrokenStartTest, AConfigThatDidNotLoadAtStartIsLoadedWhenFixed) {
        ASSERT_FALSE(_manager.HasConfig("Broken"_intern));
        StartOnFake();
        ChangeRecorder recorder;
        WriteFile(_dir / "Broken.xml", "<Broken value=\"two\"/>\n");

        PostAndSettle(_dir / "Broken.xml");

        ASSERT_EQ(recorder.causes.size(), 1u);
        EXPECT_EQ(recorder.causes[0], ConfigEvents::ConfigChangeCause::Added);
        EXPECT_EQ(ValueOf("Broken"_intern), "two");
    }

    TEST_F(ConfigHotReloadTest, ARemovedFileAndAFileThatIsNoConfigEmitNothing) {
        StartOnFake();
        ChangeRecorder recorder;
        FailureRecorder failures;
        WriteFile(_dir / "notes.txt", "text");
        WriteFile(_dir / "Fresh.xml.tmp", "<Fresh/>\n");
        const auto removed = RemoveFile(_dir / "OtherConfig.xml");
        ASSERT_TRUE(removed) << removed.error().c_str();

        _fake->Emit(_dir / "notes.txt");
        _fake->Emit(_dir / "Fresh.xml.tmp");
        PostAndSettle(_dir / "OtherConfig.xml");

        EXPECT_TRUE(recorder.names.empty());
        ASSERT_EQ(failures.names.size(), 1u) << "the removed file of a loaded config only";
        EXPECT_EQ(failures.names[0], "OtherConfig"_intern);
        EXPECT_FALSE(_manager.HasConfig("Fresh"_intern));
        EXPECT_FALSE(_manager.HasConfig("notes"_intern));
        EXPECT_TRUE(_manager.HasConfig("OtherConfig"_intern)) << "the loaded document stays";
    }

    TEST_F(ConfigHotReloadTest, TheEventArrivesOnTheThreadThatCalledUpdate) {
        StartOnFake();
        ChangeRecorder recorder;
        WriteFile(HotPath(), "<HotConfig value=\"two\"/>\n");

        std::thread poster([this] { _fake->Emit(HotPath()); });
        poster.join();
        _watcher.Update(_now);
        _watcher.Update(After(_now));

        ASSERT_EQ(recorder.names.size(), 1u);
        EXPECT_EQ(recorder.lastThread, std::this_thread::get_id());
    }

    TEST_F(ConfigHotReloadTest, ANodeFetchedAfterAReloadIsTheCurrentDocument) {
        StartOnFake();
        WriteFile(HotPath(), "<HotConfig value=\"two\"/>\n");
        PostAndSettle(HotPath());

        const XmlNode fresh = _manager.GetConfig(kHot);
        ASSERT_FALSE(fresh.IsEmpty());
        EXPECT_EQ(String(fresh.GetPugiNode().attribute("value").as_string()), "two");
    }

    TEST_F(ConfigHotReloadTest, ReloadConfigAndNotifyConfigChangedEmit) {
        ChangeRecorder recorder;

        ASSERT_TRUE(_manager.ReloadConfig(kHot));
        EXPECT_EQ(recorder.names.size(), 1u);
        _manager.NotifyConfigChanged(kHot);
        EXPECT_EQ(recorder.names.size(), 2u);
        EXPECT_FALSE(_manager.ReloadConfig("NoSuchConfig"_intern));
        EXPECT_EQ(recorder.names.size(), 2u);
    }

    TEST_F(ConfigHotReloadTest, TheEventSaysWhetherTheDocumentWasSavedReloadedOrEdited) {
        using Cause = ConfigEvents::ConfigChangeCause;
        StartOnFake();
        ChangeRecorder recorder;

        ASSERT_TRUE(_manager.SaveConfig(kHot));
        ASSERT_TRUE(_manager.ReloadConfig(kHot));
        _manager.NotifyConfigChanged(kHot);
        WriteFile(HotPath(), "<HotConfig value=\"two\"/>\n");
        PostAndSettle(HotPath());
        ConfigEvents::ConfigChangedEvent::Emit(kHot);

        const Vector<Cause> expected = {Cause::Saved, Cause::Reloaded, Cause::Edited, Cause::Reloaded, Cause::Edited};
        EXPECT_TRUE(recorder.causes == expected);
    }

    TEST_F(ConfigHotReloadTest, TheStatPollingBackendReloadsARealWrite) {
        _watcher.Start(IntrusivePtr<IFileWatchBackend>(New<PollingFileWatchBackend>()));
        _manager.StartWatching(_watcher);
        ChangeRecorder recorder;
        _watcher.Update(_now);

        WriteFile(HotPath(), "<HotConfig value=\"a longer value than before\"/>\n");  // another size: a rewrite inside one timestamp tick still shows
        _now += kPollIntervalSeconds;
        _watcher.Update(_now);
        _now = After(_now);
        _watcher.Update(_now);

        ASSERT_EQ(recorder.names.size(), 1u);
        EXPECT_EQ(HotValue(), "a longer value than before");
    }

    namespace {

        /// What `tools/tables` writes for the Heroes sheet (`expected`) and for the same sheet after an edit (`edited`), under tools/tables/tests/fixtures
        Path TableFixtureFile(StringView folder) {
            return Path(__FILE__).Parent().Parent().Parent() / "tools" / "tables" / "tests" / "fixtures" / String(folder) / "Heroes.xml";
        }

        const PoolString kHeroes = "Heroes"_intern;

    }  // namespace

    /// The folder holds the config the tool generated; a designer's re-import rewrites the file under a running game
    class GeneratedTableHotReloadTest : public ConfigReloadFixture {
    protected:
        const char* TempPrefix() const override {
            return "cfg_hot_table";
        }

        void WriteConfigFiles() override {
            WriteFile(_dir / "Heroes.xml", ReadFile(TableFixtureFile("expected")));
        }

        /// The `item` rows of the table, read through the node as the neighbouring cases do
        Vector<pugi::xml_node> Rows() const {
            Vector<pugi::xml_node> rows;
            for (const pugi::xml_node row : _manager.GetConfig(kHeroes).GetPugiNode().child("heroes").children("item")) {
                rows.push_back(row);
            }
            return rows;
        }
    };

    TEST_F(GeneratedTableHotReloadTest, AReimportedTableIsPickedUpWithItsNewValuesInOneEvent) {
        ASSERT_EQ(Rows().size(), 3u);
        ASSERT_STREQ(_manager.GetConfig(kHeroes).GetPugiNode().name(), "HeroConfig") << "the header comment is no part of the data";
        StartOnFake();
        ChangeRecorder recorder;

        WriteFile(_dir / "Heroes.xml", ReadFile(TableFixtureFile("edited")));
        PostAndSettle(_dir / "Heroes.xml");

        ASSERT_EQ(recorder.names.size(), 1u);
        EXPECT_EQ(recorder.names[0], kHeroes);
        EXPECT_EQ(recorder.causes[0], ConfigEvents::ConfigChangeCause::Reloaded);
        const Vector<pugi::xml_node> rows = Rows();
        ASSERT_EQ(rows.size(), 4u);
        EXPECT_EQ(rows[0].attribute("hp").as_int(), 150);
    }

}  // namespace BECore::Tests
