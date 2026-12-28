// The sessions of the configs being edited (Widgets/ConfigEditor/ConfigDocumentStore): how long one lives and what drops its edits.

#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Logger/ConsoleSink.h>
#include <BECore/ReflectedConfigDocumentTypes.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ConfigEditor/ConfigDocumentSource.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        const PoolString kTypedConfig = "LoggerConfig"_intern;
        const PoolString kTextConfig = "StoreTextConfig"_intern;
        const PoolString kOtherConfig = "StoreOtherConfig"_intern;
        constexpr StringView kTypedText = "<root>\n    <sinks>\n        <sink type=\"ConsoleSink\" priority=\"1\"/>\n    </sinks>\n</root>\n";
        constexpr StringView kTextText = "<StoreTextConfig value=\"one\"/>\n";
        constexpr StringView kOtherText = "<StoreOtherConfig value=\"one\"/>\n";
        constexpr StringView kCheckedText = "<DocChecked limit=\"3\" floor=\"1\"/>\n";
        constexpr StringView kChangedText = "<StoreTextConfig value=\"by hand\"/>\n";

        const ConfigTextAddress kValue{{}, "value", 0};

        /// An undo target that is only claimed with
        class SomeTarget : public IUndoTarget {
        public:
            [[nodiscard]] const CommandHistory& GetHistory() const override {
                return _history;
            }
            [[nodiscard]] bool TakesSteps() const override {
                return true;
            }
            EditResult JumpTo(size_t /*position*/) override {
                return EditResult::NothingToDo;
            }
            [[nodiscard]] StringView GetDocumentName() const override {
                return {};
            }

        private:
            CommandHistory _history;
        };

    }  // namespace

    /// A store over a manager of its own on a `config` folder in a temporary directory
    class ConfigDocumentStoreTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("cfg_doc_store");
            MakeEmptyDirectory(_dir);
            WriteFile(_dir / "LoggerConfig.xml", kTypedText);
            WriteFile(_dir / "StoreTextConfig.xml", kTextText);
            WriteFile(_dir / "StoreOtherConfig.xml", kOtherText);
            WriteFile(_dir / "DocChecked.xml", kCheckedText);
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _store.Initialize();
            _store.UseConfigManager(&_manager);
        }

        void TearDown() override {
            RemoveDirectory(_dir);
        }

        /// The one sink of a session of the typed config
        static ConsoleSink& SinkOf(ConfigDocumentSession& session) {
            return *static_cast<ConsoleSink*>(session.GetDocument()->GetLists().front().elements.front().object.Get());
        }

        static void SetSinkPriority(ConfigDocumentSession& session, int priority) {
            SinkOf(session).SetPriority(priority);
            session.GetDocument()->NoteChange();
        }

        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        ConfigDocumentStore _store;
    };

    TEST_F(ConfigDocumentStoreTest, AHeldSessionKeepsItsEditsAndStepsWhileAnotherConfigIsSelected) {
        const IntrusivePtr<ConfigEditorPanelModel> model = New<ConfigEditorPanelModel>();
        model->Initialize();
        model->UseConfigManager(&_manager);
        model->SelectConfig(kTypedConfig);
        ConfigDocumentSession& held = model->GetStore().Hold(kTypedConfig);
        SetSinkPriority(held, 4);

        model->SelectConfig(kTextConfig);
        EXPECT_FALSE(model->HasUnsavedEdits()) << "another config is selected";
        model->SelectConfig(kTypedConfig);

        EXPECT_EQ(model->GetStore().GetSelected(), &held);
        EXPECT_TRUE(model->HasUnsavedEdits());
        EXPECT_EQ(SinkOf(held).GetPriority(), 4);
        EXPECT_EQ(held.Undo([](StringView) {}), EditResult::Applied);
        EXPECT_EQ(SinkOf(held).GetPriority(), 1);
    }

    TEST_F(ConfigDocumentStoreTest, TheSessionTheSelectionLeavesIsDroppedUnlessHeldOrUnsaved) {
        _store.Select(kTextConfig);
        _store.Select(kOtherConfig);
        EXPECT_EQ(_store.Find(kTextConfig), nullptr);

        _store.Hold(kTextConfig);
        _store.Select(kTextConfig);
        _store.Select(kOtherConfig);
        EXPECT_NE(_store.Find(kTextConfig), nullptr);

        ASSERT_NE(_store.GetSelected(), nullptr);
        _store.GetSelected()->StageText(kValue, "two");
        _store.Select(PoolString{});
        EXPECT_EQ(_store.GetSelected(), nullptr);
        ASSERT_NE(_store.Find(kOtherConfig), nullptr);
        EXPECT_TRUE(_store.Find(kOtherConfig)->HasUnsavedEdits());
    }

    TEST_F(ConfigDocumentStoreTest, AStoreThatEndsWithUnsavedEditsWarnsOnceAndNamesTheConfig) {
        const LogRecorder log;
        {
            ConfigDocumentStore store;
            store.Initialize();
            store.UseConfigManager(&_manager);
            store.Hold(kTextConfig).StageText(kValue, "two");
            store.Hold(kOtherConfig);
        }
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"ConfigDocumentStore"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"ConfigDocumentStore", "StoreTextConfig"}), 1u);
    }

    TEST_F(ConfigDocumentStoreTest, AChangeOnDiskDropsTheEditsOfHeldAndSelectedSessions) {
        ConfigDocumentSession& held = _store.Hold(kTextConfig);
        held.StageText(kValue, "two");
        _store.Select(kTypedConfig);
        ASSERT_NE(_store.GetSelected(), nullptr);
        SetSinkPriority(*_store.GetSelected(), 4);
        const LogRecorder log;

        WriteFile(_dir / "StoreTextConfig.xml", kChangedText);
        ASSERT_TRUE(_manager.ReloadConfig(kTextConfig));

        ASSERT_EQ(_store.Find(kTextConfig), &held);
        EXPECT_FALSE(held.HasUnsavedEdits());
        EXPECT_EQ(held.GetHistory().GetStepCount(), 0u);
        EXPECT_FALSE(held.ShowsChangedOnDiskNotice()) << "the line is the selected config's";
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"StoreTextConfig", "dropped"}), 1u);
        EXPECT_TRUE(_store.GetSelected()->HasUnsavedEdits()) << "another config changed";

        ASSERT_TRUE(_manager.ReloadConfig(kTypedConfig));

        EXPECT_FALSE(_store.GetSelected()->HasUnsavedEdits());
        EXPECT_TRUE(_store.GetSelected()->ShowsChangedOnDiskNotice());
        // The session is over the new document, so an edit and a save of it reach the file
        held.StageText(kValue, "three");
        ASSERT_TRUE(held.Save());
        EXPECT_NE(ReadFile(_dir / "StoreTextConfig.xml").find("three"), String::npos);
    }

    TEST_F(ConfigDocumentStoreTest, AChangeOfAnUnheldSessionTheSelectionLeftDropsIt) {
        _store.Select(kTextConfig);
        ASSERT_NE(_store.GetSelected(), nullptr);
        _store.GetSelected()->StageText(kValue, "two");
        _store.Select(kOtherConfig);
        ASSERT_NE(_store.Find(kTextConfig), nullptr);

        ASSERT_TRUE(_manager.ReloadConfig(kTextConfig));

        EXPECT_EQ(_store.Find(kTextConfig), nullptr);
    }

    TEST_F(ConfigDocumentStoreTest, AShownSessionStaysWhileTheSelectionIsElsewhereAndIsNotHeld) {
        _store.Select(kTextConfig);
        ConfigDocumentSession& shown = _store.Show(kTextConfig);
        EXPECT_EQ(&shown, _store.GetSelected()) << "one session for the panel and the window";

        _store.Select(kOtherConfig);

        EXPECT_EQ(_store.Find(kTextConfig), &shown);
        EXPECT_TRUE(_store.IsShown(kTextConfig));
        EXPECT_EQ(_store.FindHeld(kTextConfig), nullptr);
        size_t held = 0;
        Vector<EditorDocumentState> files;
        ConfigDocumentSource source(_store);
        source.AppendFiles(files);
        for (const EditorDocumentState& file : files) {
            held += source.Find(file.id) != nullptr ? 1 : 0;
        }
        EXPECT_EQ(held, 0u) << "a client sees no open document";
    }

    TEST_F(ConfigDocumentStoreTest, UnshowingDropsOnlyACleanSessionThatNothingElseWants) {
        _store.Show(kTextConfig);
        _store.Unshow(kTextConfig);
        EXPECT_EQ(_store.Find(kTextConfig), nullptr);

        _store.Show(kTextConfig).StageText(kValue, "two");
        _store.Unshow(kTextConfig);
        ASSERT_NE(_store.Find(kTextConfig), nullptr) << "unsaved edits stay";
        EXPECT_FALSE(_store.IsShown(kTextConfig));
        EXPECT_EQ(_store.Find(kTextConfig)->GetHistory().GetStepCount(), 1u);

        _store.Hold(kOtherConfig);
        _store.Show(kOtherConfig);
        _store.Unshow(kOtherConfig);
        EXPECT_NE(_store.FindHeld(kOtherConfig), nullptr) << "held stays";

        _store.Select(kTypedConfig);
        _store.Show(kTypedConfig);
        _store.Unshow(kTypedConfig);
        EXPECT_NE(_store.GetSelected(), nullptr) << "selected stays";
    }

    TEST_F(ConfigDocumentStoreTest, AChangeOnDiskTellsAShownSessionAndTheSelectionLeavesTheNotice) {
        _store.Select(kTextConfig);
        ConfigDocumentSession& shown = _store.Show(kTextConfig);
        _store.Select(kOtherConfig);
        shown.StageText(kValue, "two");
        const uint32_t opened = shown.GetOpenCount();

        WriteFile(_dir / "StoreTextConfig.xml", kChangedText);
        ASSERT_TRUE(_manager.ReloadConfig(kTextConfig));

        ASSERT_EQ(_store.Find(kTextConfig), &shown);
        EXPECT_NE(shown.GetOpenCount(), opened);
        EXPECT_FALSE(shown.HasUnsavedEdits());
        EXPECT_TRUE(shown.ShowsChangedOnDiskNotice());

        _store.Select(kTextConfig);
        _store.Select(kOtherConfig);
        EXPECT_TRUE(shown.ShowsChangedOnDiskNotice()) << "the window has not stopped looking";

        // With nothing lost there is nothing to tell
        shown.SetChangedOnDiskNotice(false);
        ASSERT_TRUE(_manager.ReloadConfig(kTextConfig));
        ASSERT_EQ(_store.Find(kTextConfig), &shown);
        EXPECT_FALSE(shown.ShowsChangedOnDiskNotice());
    }

    TEST_F(ConfigDocumentStoreTest, HoldTypedHoldsAShownSessionAndLeavesAShownTextOne) {
        ConfigDocumentSession& typed = _store.Show(kTypedConfig);
        ConfigDocumentSession& text = _store.Show(kTextConfig);
        text.StageText(kValue, "two");

        const auto held = _store.HoldTyped(kTypedConfig);
        const auto refused = _store.HoldTyped(kTextConfig);

        ASSERT_TRUE(held.has_value());
        EXPECT_EQ(*held, &typed);
        EXPECT_FALSE(refused.has_value());
        EXPECT_EQ(_store.Find(kTextConfig), &text);
        EXPECT_TRUE(text.HasUnsavedEdits());
        _store.Unshow(kTypedConfig);
        EXPECT_EQ(_store.FindHeld(kTypedConfig), &typed);
    }

    TEST_F(ConfigDocumentStoreTest, ConfigSaveIsClaimedOnlyWhileTheClaimantIsTheUndoTarget) {
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        SomeTarget claimant;
        SomeTarget other;
        EXPECT_FALSE(_store.IsSaveClaimed());

        _store.ClaimSave(claimant);
        EXPECT_FALSE(_store.IsSaveClaimed()) << "another document is the target";
        registry.Focus(claimant);
        EXPECT_TRUE(_store.IsSaveClaimed());

        _store.ReleaseSave(other);
        EXPECT_TRUE(_store.IsSaveClaimed()) << "the claim is another's";
        _store.ReleaseSave(claimant);
        EXPECT_FALSE(_store.IsSaveClaimed());
        registry.FocusScene();
    }

    TEST_F(ConfigDocumentStoreTest, TheStoreOfTheModelIsFoundForAsLongAsTheModelLives) {
        const ConfigDocumentStoreRegistry& registry = ConfigDocumentStoreRegistry::GetInstance();
        EXPECT_EQ(registry.Get(), nullptr) << "a store of its own is nobody's";
        IntrusivePtr<ConfigEditorPanelModel> model = New<ConfigEditorPanelModel>();
        model->Initialize();

        ASSERT_EQ(registry.Get(), &model->GetStore());
        const uint32_t epoch = registry.Get()->GetEpoch();
        model->UseConfigManager(&_manager);
        EXPECT_NE(registry.Get()->GetEpoch(), epoch) << "the sessions are another set";

        model.Reset();
        EXPECT_EQ(registry.Get(), nullptr);
    }

    TEST_F(ConfigDocumentStoreTest, ASaveOfOneSessionLeavesTheEditsOfAnother) {
        ConfigDocumentSession& text = _store.Hold(kTextConfig);
        ConfigDocumentSession& typed = _store.Hold(kTypedConfig);
        text.StageText(kValue, "two");
        SetSinkPriority(typed, 4);

        ASSERT_TRUE(typed.Save());

        EXPECT_FALSE(typed.HasUnsavedEdits());
        EXPECT_EQ(typed.GetHistory().GetStepCount(), 1u);
        EXPECT_TRUE(text.HasUnsavedEdits());
        EXPECT_EQ(text.GetHistory().GetStepCount(), 1u);
        EXPECT_EQ(ReadFile(_dir / "StoreTextConfig.xml"), String(kTextText));
    }

    TEST_F(ConfigDocumentStoreTest, AConfigThatTheTablesGeneratedIsWrittenByNeitherSaveAndTheReasonNamesTheSheets) {
        const String generated = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                 "<!-- GENERATED by tools/tables from the sheets: Sinks, Levels. Edit the table, not this file. body-sha256: 00 -->\n" +
                                 String(kTypedText);
        for (const PoolString name : {kTypedConfig, kTextConfig}) {
            SCOPED_TRACE(String(name.ToStringView()).c_str());
            const Path file = _dir / Format("{}.xml", name.ToStringView()).c_str();
            WriteFile(file, StringView{generated.data(), generated.size()});
            ASSERT_TRUE(_manager.ReloadConfig(name));
            const String before = ReadFile(file);
            ConfigDocumentSession& session = _store.Hold(name);
            if (session.GetDocument() != nullptr) {
                SetSinkPriority(session, 4);
            } else {
                session.StageText(ConfigTextAddress{{0, 0}, "priority", 0}, "4");
            }
            ASSERT_TRUE(session.HasUnsavedEdits());

            for (const bool overDisk : {false, true}) {
                EXPECT_FALSE(overDisk ? session.SaveOverDisk() : session.Save());
                EXPECT_NE(session.DescribeSaveRefusal().find("Sinks, Levels"), String::npos) << session.DescribeSaveRefusal().c_str();
                EXPECT_NE(session.DescribeSaveRefusal().find("edit the table"), String::npos);
                EXPECT_FALSE(session.OffersSaveOverDisk());
                EXPECT_EQ(ReadFile(file), before);
                EXPECT_TRUE(session.HasUnsavedEdits());
            }
        }
    }

    TEST_F(ConfigDocumentStoreTest, ARefusedSaveKeepsTheEditsAndTheReasonsUntilAStepOrASaveThatWrites) {
        ConfigDocumentSession& session = _store.Hold("DocChecked"_intern);
        ASSERT_NE(session.GetDocument(), nullptr);
        ASSERT_TRUE(session.HasCheck());
        const auto set = [&session](int32_t limit) {
            static_cast<ProbeDocumentChecked*>(Require(session.GetDocument()->GetRoot()).object.Get())->limit = limit;
            session.GetDocument()->NoteChange();
        };
        set(11);

        EXPECT_FALSE(session.Save());

        EXPECT_EQ(session.GetSaveRefusal(), (Vector<String>{"limit 11 is above 10"}));
        EXPECT_EQ(session.DescribeSaveRefusal(), "limit 11 is above 10");
        EXPECT_TRUE(session.HasUnsavedEdits());
        EXPECT_EQ(session.GetHistory().GetStepCount(), 1u);
        EXPECT_EQ(ReadFile(_dir / "DocChecked.xml"), String(kCheckedText));

        set(7);
        EXPECT_TRUE(session.GetSaveRefusal().empty()) << "a step ends it";
        EXPECT_TRUE(session.Save());
        EXPECT_NE(ReadFile(_dir / "DocChecked.xml").find("limit=\"7\""), String::npos);

        set(12);
        EXPECT_FALSE(session.Save());
        EXPECT_FALSE(session.GetSaveRefusal().empty());
        EXPECT_EQ(session.Undo([](StringView) {}), EditResult::Applied);
        EXPECT_TRUE(session.GetSaveRefusal().empty());
        EXPECT_FALSE(session.HasUnsavedEdits()) << "back at what was saved";
    }

    TEST_F(ConfigDocumentStoreTest, TheRefusalOfAToastIsCutToTheFirstReasonsAndEachOfThemShort) {
        ConfigDocumentSession& session = _store.Hold("DocChecked"_intern);
        auto& root = *static_cast<ProbeDocumentChecked*>(Require(session.GetDocument()->GetRoot()).object.Get());
        root.limit = 11;
        root.note = String(500, 'x');
        root.marks = {-1, 2, -3};
        session.GetDocument()->NoteChange();
        ASSERT_FALSE(session.Save());
        ASSERT_EQ(session.GetSaveRefusal().size(), 4u) << "the reasons themselves are whole";

        const String description = session.DescribeSaveRefusal();

        EXPECT_EQ(description.find("limit 11 is above 10; note refused: xxx"), 0u) << description.c_str();
        EXPECT_NE(description.find("...; mark 0 is negative"), String::npos) << description.c_str();
        EXPECT_NE(description.find(" (and 1 more)"), String::npos) << description.c_str();
        EXPECT_LT(description.size(), 300u);
    }

    TEST_F(ConfigDocumentStoreTest, ASaveOverAChangeOnDiskLeavesTheLoadedXmlAndTheStagedEdits) {
        ConfigDocumentSession& session = _store.Hold(kTextConfig);
        session.StageText(kValue, "two");
        const Path file = _dir / "StoreTextConfig.xml";
        WriteFile(file, kChangedText);

        EXPECT_FALSE(session.Save());

        EXPECT_EQ(ReadFile(file), String(kChangedText));
        EXPECT_STREQ(_manager.GetConfig(kTextConfig).GetPugiNode().attribute("value").as_string(), "one") << "the document is not ahead of the file";
        EXPECT_TRUE(session.HasUnsavedEdits());
        EXPECT_TRUE(session.OffersSaveOverDisk());
        ASSERT_EQ(session.Undo([](StringView) {}), EditResult::Applied);
        EXPECT_FALSE(session.OffersSaveOverDisk()) << "nothing waits to be written over the change";
        ASSERT_EQ(session.Redo([](StringView) {}), EditResult::Applied);

        EXPECT_TRUE(session.SaveOverDisk());
        EXPECT_NE(ReadFile(file).find("value=\"two\""), String::npos);
        EXPECT_FALSE(session.OffersSaveOverDisk());
        EXPECT_FALSE(session.HasUnsavedEdits());
    }

    TEST_F(ConfigDocumentStoreTest, AFailedReloadStaysOnTheSessionUntilTheFileIsReadAgain) {
        ConfigDocumentSession& session = _store.Hold(kTextConfig);
        const Path file = _dir / "StoreTextConfig.xml";
        WriteFile(file, "<<<<<<< ours\n");

        _manager.TakeInFile("config/StoreTextConfig.xml");  // what the watcher does with a changed file

        EXPECT_TRUE(session.ShowsReloadFailedNotice());
        session.Reload();
        EXPECT_TRUE(session.ShowsReloadFailedNotice()) << "a Reload that reads nothing";

        WriteFile(file, kChangedText);
        _manager.TakeInFile("config/StoreTextConfig.xml");

        EXPECT_FALSE(session.ShowsReloadFailedNotice());
    }

    TEST_F(ConfigDocumentStoreTest, AReloadThatCannotReadTheFileKeepsTheStagedEdits) {
        ConfigDocumentSession& session = _store.Hold(kTextConfig);
        session.StageText(kValue, "two");
        WriteFile(_dir / "StoreTextConfig.xml", "<<<<<<< ours\n");

        EXPECT_FALSE(session.Reload());

        EXPECT_TRUE(session.HasUnsavedEdits());
        EXPECT_TRUE(session.ShowsReloadFailedNotice());
        EXPECT_EQ(session.Undo([](StringView) {}), EditResult::Applied) << "the steps stay";
    }

    TEST_F(ConfigDocumentStoreTest, AReloadAfterAFailedWriteKeepsWhatTheFileLacks) {
        ConfigDocumentSession& session = _store.Hold(kTextConfig);
        session.StageText(kValue, "two");
        const Path file = _dir / "StoreTextConfig.xml";
        // A folder where the file was: nothing can be read or written there
        RemoveFileIfPresent(file);
        MakeDirectory(file);
        EXPECT_FALSE(session.Save()) << "refused once as deleted";
        EXPECT_FALSE(session.Save()) << "the write fails";

        EXPECT_FALSE(session.Reload());

        EXPECT_TRUE(session.HasUnsavedEdits());
        RemoveDirectory(file);
    }

}  // namespace BECore::Tests
