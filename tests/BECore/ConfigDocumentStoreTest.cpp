// The sessions of the configs being edited (Widgets/ConfigEditor/ConfigDocumentStore): how long one lives and what drops its edits.

#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Logger/ConsoleSink.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        const PoolString kTypedConfig = "LoggerConfig"_intern;
        const PoolString kTextConfig = "StoreTextConfig"_intern;
        const PoolString kOtherConfig = "StoreOtherConfig"_intern;
        constexpr StringView kTypedText = "<root>\n    <sinks>\n        <sink type=\"ConsoleSink\" priority=\"1\"/>\n    </sinks>\n</root>\n";
        constexpr StringView kTextText = "<StoreTextConfig value=\"one\"/>\n";
        constexpr StringView kOtherText = "<StoreOtherConfig value=\"one\"/>\n";
        constexpr StringView kChangedText = "<StoreTextConfig value=\"by hand\"/>\n";

        const ConfigTextAddress kValue{{}, "value", 0};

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

    TEST_F(ConfigDocumentStoreTest, AHeldSessionKeepsItsEditsAndStepsWhileThePanelIsElsewhere) {
        const IntrusivePtr<ConfigEditorPanelModel> model = New<ConfigEditorPanelModel>();
        model->Initialize();
        model->UseConfigManager(&_manager);
        model->SelectConfig(kTypedConfig);
        ConfigDocumentSession& held = model->GetStore().Hold(kTypedConfig);
        SetSinkPriority(held, 4);

        model->SelectConfig(kTextConfig);
        EXPECT_FALSE(model->HasUnsavedEdits()) << "the panel shows another config";
        model->SelectConfig(kTypedConfig);

        EXPECT_EQ(model->GetStore().GetSelected(), &held);
        EXPECT_TRUE(model->HasUnsavedEdits());
        EXPECT_EQ(SinkOf(held).GetPriority(), 4);
        EXPECT_EQ(model->Undo(), EditResult::Applied);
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

}  // namespace BECore::Tests
