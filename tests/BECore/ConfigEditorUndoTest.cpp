// Undo and redo of the Config Editor's model (Widgets/ConfigEditor), in both modes, with the unsaved mark and what clears the steps.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/ConsoleSink.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        const PoolString kTextConfig = "UndoTextConfig"_intern;
        const PoolString kTypedConfig = "LoggerConfig"_intern;
        constexpr StringView kTextText = "<UndoTextConfig value=\"one\">\n    <item name=\"a\">first<b/>second</item>\n</UndoTextConfig>\n";
        constexpr StringView kTypedText = "<root>\n    <sinks>\n        <sink type=\"ConsoleSink\" priority=\"1\"/>\n    </sinks>\n</root>\n";
        constexpr StringView kValueKey = "UndoTextConfig@value";
        constexpr int kSteadyFrames = 20;

        const ConfigTextAddress kValue{{}, "value", 0};
        const ConfigTextAddress kSecondText{{0}, {}, 1};

    }  // namespace

    /// The model over a manager of its own on a `config` folder in a temporary directory
    class ConfigEditorUndoTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("cfg_editor_undo");
            MakeEmptyDirectory(_dir);
            WriteFile(TextFile(), kTextText);
            WriteFile(TypedFile(), kTypedText);
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();

            _model = New<ConfigEditorPanelModel>();
            _model->Initialize();
            _model->UseConfigManager(&_manager);
            _model->Update();
        }

        void TearDown() override {
            _model.Reset();
            RemoveDirectory(_dir);
        }

        Path TextFile() const {
            return _dir / "UndoTextConfig.xml";
        }

        Path TypedFile() const {
            return _dir / "LoggerConfig.xml";
        }

        /// A directory where the file was: nothing can be written there
        static void BlockFile(const Path& file) {
            RemoveFileIfPresent(file);
            MakeEmptyDirectory(file);
        }

        void Select(PoolString name) {
            ASSERT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kConfigEditorSelect).ToStringView(), name.ToStringView()));
        }

        void Run(PoolString command) {
            ASSERT_TRUE(_model->RunCommand(command.ToStringView(), ""));
        }

        void Stage(const ConfigTextAddress& address, StringView value) {
            _model->StageText(address, value);
            _model->Update();
        }

        /// The staged value of the attribute `value`, empty when none is
        String Staged() const {
            const String* value = _model->GetStagedChanges().Get(kValueKey);
            return value != nullptr ? *value : String();
        }

        ReflectedConfigDocument& Document() {
            ReflectedConfigDocument* document = _model->GetDocument();
            EXPECT_NE(document, nullptr);
            return *document;
        }

        const ReflectedConfigDocument::Element& Element() {
            return Document().GetLists().front().elements.front();
        }

        ConsoleSink& Sink() {
            return *static_cast<ConsoleSink*>(Element().object.Get());
        }

        /// What an edit in the panel does: the object changes and the document is told
        void SetSinkPriority(int priority) {
            Sink().SetPriority(priority);
            Document().NoteChange();
            _model->Update();
        }

        /// The flag the Save button shows and the one `editor_state` reports, which must agree
        bool IsUnsaved() {
            Vector<EditorDocumentState> documents;
            _model->AppendDocuments(documents);
            const bool reported = documents.size() == 1 && documents.front().dirty;
            EXPECT_EQ(_model->GetView().hasStaged, reported);
            EXPECT_EQ(_model->HasUnsavedEdits(), reported);
            return reported;
        }

        size_t Steps() const {
            return _model->GetHistory().GetStepCount();
        }

        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        IntrusivePtr<ConfigEditorPanelModel> _model;
    };

    TEST_F(ConfigEditorUndoTest, ConfirmedTextValuesAreStepsThatAreTakenBackAndRepeated) {
        Select(kTextConfig);

        Stage(kValue, "two");
        Stage(kValue, "two");
        Stage(kSecondText, "words");
        ASSERT_EQ(Steps(), 2u) << "a value the field shows already is no step";
        EXPECT_TRUE(IsUnsaved());

        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_EQ(_model->Undo(), EditResult::NothingToDo);
        EXPECT_TRUE(_model->GetStagedChanges().IsEmpty()) << "the values of the file are not staged";
        EXPECT_FALSE(IsUnsaved());

        EXPECT_EQ(_model->Redo(), EditResult::Applied);
        EXPECT_EQ(Staged(), "two");
        EXPECT_TRUE(IsUnsaved());
        EXPECT_EQ(_model->JumpTo(2), EditResult::Applied);
        Run(EditorCommandIds::kConfigSave);
        const String saved = ReadFile(TextFile());
        EXPECT_NE(saved.find("value=\"two\""), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(">first<b />words<"), String::npos) << saved.c_str();
    }

    TEST_F(ConfigEditorUndoTest, ATextValueTypedBackIsAStepThatLeavesTheConfigSaved) {
        Select(kTextConfig);

        Stage(kValue, "two");
        Stage(kValue, "one");

        EXPECT_EQ(Steps(), 2u);
        EXPECT_FALSE(IsUnsaved());
        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_EQ(Staged(), "two");
        EXPECT_TRUE(IsUnsaved());
    }

    TEST_F(ConfigEditorUndoTest, EditsOfObjectsAreTakenBackAndTheHeadersAndTheFlagFollow) {
        Select(kTypedConfig);
        SetSinkPriority(4);
        Document().SetEnabled(0, 0, false);
        ASSERT_TRUE(Document().ChangeType(0, 0, Require(TypeRegistry::GetInstance().Find("OutputSink"))).has_value());
        _model->Update();
        ASSERT_EQ(Steps(), 3u);

        EXPECT_EQ(_model->JumpTo(0), EditResult::Applied);
        EXPECT_EQ(Element().type->Name(), "ConsoleSink");
        EXPECT_TRUE(Element().enabled);
        EXPECT_EQ(Sink().GetPriority(), 1);
        EXPECT_FALSE(IsUnsaved());

        EXPECT_EQ(_model->Redo(), EditResult::Applied);
        EXPECT_EQ(Sink().GetPriority(), 4);
        EXPECT_TRUE(IsUnsaved());
        EXPECT_EQ(_model->JumpTo(3), EditResult::Applied);
        EXPECT_EQ(Element().type->Name(), "OutputSink");
        EXPECT_FALSE(Element().enabled);
    }

    TEST_F(ConfigEditorUndoTest, ASaveKeepsTheStepsAndAnUndoAfterItIsUnsaved) {
        Select(kTypedConfig);
        SetSinkPriority(4);
        Run(EditorCommandIds::kConfigSave);
        ASSERT_EQ(Steps(), 1u);
        EXPECT_FALSE(IsUnsaved());
        SetSinkPriority(5);
        ASSERT_EQ(Steps(), 2u) << "an edit does not join the saved step";

        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_FALSE(IsUnsaved());
        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_TRUE(IsUnsaved());
        EXPECT_EQ(_model->Redo(), EditResult::Applied);
        EXPECT_FALSE(IsUnsaved());
        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        Run(EditorCommandIds::kConfigSave);

        EXPECT_NE(ReadFile(TypedFile()).find("priority=\"1\""), String::npos);
        EXPECT_FALSE(IsUnsaved());
    }

    TEST_F(ConfigEditorUndoTest, ASavedTextEditIsTakenBackTheSameWay) {
        Select(kTextConfig);
        Stage(kValue, "two");
        Run(EditorCommandIds::kConfigSave);
        ASSERT_EQ(Steps(), 1u);
        EXPECT_FALSE(IsUnsaved());

        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_EQ(Staged(), "one");
        EXPECT_TRUE(IsUnsaved());
        EXPECT_EQ(_model->Redo(), EditResult::Applied);
        EXPECT_FALSE(IsUnsaved());
        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        Run(EditorCommandIds::kConfigSave);

        EXPECT_NE(ReadFile(TextFile()).find("value=\"one\""), String::npos);
        EXPECT_FALSE(IsUnsaved());
    }

    TEST_F(ConfigEditorUndoTest, AFailedSaveLeavesObjectsUnsavedThroughUndoAndRedo) {
        Select(kTypedConfig);
        SetSinkPriority(4);
        BlockFile(TypedFile());
        Run(EditorCommandIds::kConfigSave);

        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_TRUE(IsUnsaved());
        EXPECT_EQ(_model->Redo(), EditResult::Applied);
        EXPECT_TRUE(IsUnsaved()) << "the file does not hold what the XML does";

        RemoveDirectory(TypedFile());
        Run(EditorCommandIds::kConfigSave);
        EXPECT_FALSE(IsUnsaved());
    }

    TEST_F(ConfigEditorUndoTest, AFailedSaveLeavesTextUnsavedThroughUndoAndRedo) {
        Select(kTextConfig);
        Stage(kValue, "two");
        BlockFile(TextFile());
        Run(EditorCommandIds::kConfigSave);

        EXPECT_EQ(_model->Undo(), EditResult::Applied);
        EXPECT_TRUE(IsUnsaved());
        EXPECT_EQ(_model->Redo(), EditResult::Applied);
        EXPECT_TRUE(_model->GetStagedChanges().IsEmpty()) << "the XML holds the value";
        EXPECT_TRUE(IsUnsaved());

        RemoveDirectory(TextFile());
        Run(EditorCommandIds::kConfigSave);
        EXPECT_FALSE(IsUnsaved());
        EXPECT_NE(ReadFile(TextFile()).find("value=\"two\""), String::npos);
    }

    TEST_F(ConfigEditorUndoTest, ASwitchAReloadAndAChangeOnDiskLeaveNoStep) {
        Select(kTextConfig);
        Stage(kValue, "two");
        Run(EditorCommandIds::kConfigSave);
        Select(kTypedConfig);
        EXPECT_EQ(Steps(), 0u) << "a switch, of a saved config too";

        SetSinkPriority(4);
        Run(EditorCommandIds::kConfigEditorReload);
        Run(EditorCommandIds::kConfigEditorReloadDiscard);
        EXPECT_EQ(Steps(), 0u);

        SetSinkPriority(4);
        String changed(kTypedText);
        changed.replace(changed.find("priority=\"1\""), StringView("priority=\"1\"").size(), "priority=\"9\"");
        WriteFile(TypedFile(), changed);
        ASSERT_TRUE(_manager.ReloadConfig(kTypedConfig));
        EXPECT_EQ(Steps(), 0u);
        EXPECT_EQ(_model->Undo(), EditResult::NothingToDo);
        EXPECT_EQ(Sink().GetPriority(), 9);
    }

    TEST_F(ConfigEditorUndoTest, ASaveThatMakesATextConfigOpenAsObjectsDropsItsSteps) {
        WriteFile(TypedFile(), "<root>\n    <sinks>\n        <sink type=\"NoSuchSink\"/>\n    </sinks>\n</root>\n");
        ASSERT_TRUE(_manager.ReloadConfig(kTypedConfig));
        Select(kTypedConfig);
        ASSERT_EQ(_model->GetDocument(), nullptr);
        Stage({{0, 0}, "type", 0}, "ConsoleSink");
        ASSERT_EQ(Steps(), 1u);

        Run(EditorCommandIds::kConfigSave);

        EXPECT_NE(_model->GetDocument(), nullptr);
        EXPECT_EQ(Steps(), 0u);
        EXPECT_FALSE(IsUnsaved());
        SetSinkPriority(4);
        EXPECT_EQ(Steps(), 1u) << "the objects record into the same history";
    }

    TEST_F(ConfigEditorUndoTest, TheUndoCommandsStepTheConfigOnlyWhileItIsTheUndoTarget) {
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        const auto runs = [&](PoolString command) { return _model->RunCommand(command.ToStringView(), ""); };
        Select(kTypedConfig);
        SetSinkPriority(4);
        registry.FocusScene();
        EXPECT_FALSE(runs(EditorCommandIds::kEditUndo));
        EXPECT_EQ(Sink().GetPriority(), 4);

        _model->OnFocusGained();
        ASSERT_TRUE(registry.IsTarget(*_model));
        EXPECT_EQ(registry.GetTarget().GetDocumentName(), kTypedConfig.ToStringView());
        const uint64_t sceneSteps = CoreManager::GetSceneEditHistory().Version();
        EXPECT_TRUE(runs(EditorCommandIds::kEditUndo));
        EXPECT_EQ(Sink().GetPriority(), 1);
        EXPECT_FALSE(IsUnsaved());
        EXPECT_TRUE(runs(EditorCommandIds::kEditRedo));
        EXPECT_EQ(Sink().GetPriority(), 4);
        EXPECT_EQ(CoreManager::GetSceneEditHistory().Version(), sceneSteps);

        registry.FocusScene();
        EXPECT_FALSE(runs(EditorCommandIds::kEditUndo));
        EXPECT_EQ(Sink().GetPriority(), 4);
    }

    TEST_F(ConfigEditorUndoTest, AClosedPanelAndAModelThatDiesGiveTheUndoTargetBackToTheScene) {
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        _model->OnFocusGained();
        const uint64_t revision = registry.Revision();
        _model->OnFocusGained();
        EXPECT_EQ(registry.Revision(), revision) << "the target did not change";

        _model->OnOpenChanged(false);
        EXPECT_TRUE(registry.IsSceneTarget());
        EXPECT_NE(registry.Revision(), revision);

        _model->OnFocusGained();
        ASSERT_FALSE(registry.IsSceneTarget());
        _model.Reset();
        EXPECT_TRUE(registry.IsSceneTarget());
    }

    TEST_F(ConfigEditorUndoTest, ASteadyUpdateWithStepsAllocatesNothing) {
        Select(kTypedConfig);
        SetSinkPriority(4);
        ASSERT_EQ(_model->Undo(), EditResult::Applied);

        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kSteadyFrames; ++frame) {
                _model->Update();
            }
        });
    }

}  // namespace BECore::Tests
