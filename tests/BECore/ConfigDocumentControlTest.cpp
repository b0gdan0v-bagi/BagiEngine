// The configs of the Config Editor through the `doc_*` control methods (Widgets/ConfigEditor/ConfigDocumentSource).

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Cook/EditableConfigs.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/ReflectedConfigDocumentTypes.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentValidateControl.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/XmlShapeDocumentSource.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/ShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/sort.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        const PoolString kLoggerConfig = "LoggerConfig"_intern;
        const PoolString kTextConfig = "DocTextConfig"_intern;
        constexpr StringView kTextText = "<DocTextConfig value=\"one\"/>\n";
        constexpr StringView kOpenLogger = R"({"path":"config/LoggerConfig.xml"})";
        constexpr StringView kSetLevel = R"({"document":"config:LoggerConfig","path":"sinks[0].minLevel","value":"Warning"})";
        constexpr StringView kGetLevel = R"({"document":"config:LoggerConfig","path":"sinks[0].minLevel"})";
        constexpr StringView kSaveLogger = R"({"document":"config:LoggerConfig"})";
        constexpr StringView kOpenAudio = R"({"path":"config/AudioConfig.xml"})";
        constexpr StringView kPutMusic = R"({"document":"config:AudioConfig","path":"music","value":{"volume":0.5,"muted":true}})";

        // A config no cooker claims, whose hand-written reader takes `<list><row/></list>`: in the program's registry, which the model asks
        const EditableConfig<ProbeDocumentRows> kRowsDocument{{.stem = "DocRows", .listElements = {{"list", "row"}}}};
        constexpr StringView kCheckedText = "<DocChecked limit=\"3\" floor=\"1\"/>\n";
        constexpr StringView kSetLimit = R"({"document":"config:DocChecked","path":"limit","value":11})";
        constexpr StringView kSaveChecked = R"({"document":"config:DocChecked"})";
        // A config of the program's shape registry, which the source of shaped documents serves and the Config Editor's source leaves to it
        const XmlShape& ShapedConfigShape() {
            static const XmlShape shape{.attributes = {{.name = "value"}}};
            return shape;
        }

        // Its new file is for `ContentKindsTest`, which makes a file of every shape of the program
        const XmlShapedConfig kShapedDocument{{.stem = "DocShaped", .rootElement = "DocShaped", .shape = &ShapedConfigShape(), .newText = "<DocShaped/>\n"}};
        constexpr StringView kShapedText = "<DocShaped value=\"one\"/>\n";
        constexpr StringView kRowsText = "<DocRows limit=\"4\">\n  <!-- kept -->\n  <list/>\n</DocRows>\n";

    }  // namespace

    /// The config editor's model over a content root in a temporary folder, with a ControlService and document registries of the test's own
    class ConfigDocumentControlTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = TestTempDirectory("cfg_doc_control");
            MakeEmptyDirectory(_base);
            _root = _base / "root";
            _overlay = _base / "overlay";
            WriteFile(_root / "config" / "LoggerConfig.xml", ReadShippedConfig("LoggerConfig.xml"));
            WriteFile(_root / "config" / "DocTextConfig.xml", kTextText);
            WriteFile(_root / "config" / "AudioConfig.xml", ReadShippedConfig("AudioConfig.xml"));
            WriteFile(_root / "config" / "TextureLibrary.xml", "<TextureLibrary>\n  <sprites />\n</TextureLibrary>\n");
            WriteFile(_root / "config" / "SceneConfig.xml", Format("<SceneManager contentVersion=\"{}\"/>\n", kContentVersion));
            WriteFile(_root / "config" / "nodes" / "DocNode.xml", Format("<node name=\"DocNode\" contentVersion=\"{}\"/>\n", kContentVersion));
            // Loaded as a config like any other xml of the folder, and another source's document
            WriteFile(_root / "config" / "DocWater.material.xml", "<Material/>\n");
            MakeDirectory(_root / "assets");
        }

        void TearDown() override {
            _sourceHandle.Reset();
            _shapeHandle.Reset();
            _panelHandle.Reset();
            _model.Reset();
            RemoveDirectory(_base);
        }

        void Start(bool withOverlay = false, bool withShapes = false) {
            _fileSystem.AddContentRoot(_root);
            if (withOverlay) {
                ASSERT_TRUE(_fileSystem.SetContentOverlay(_overlay));
            }
            _fileSystem.Initialize();
            _manager.Initialize();
            _model = New<ConfigEditorPanelModel>();
            _model->Initialize();
            _model->UseConfigManager(&_manager);
            if (withShapes) {
                // Ahead of the Config Editor's source, as CoreManager registers it
                _shapeSource = MakeUnique<XmlShapeDocumentSource>(_fileSystem);
                _shapeHandle = _documents.Add(*_shapeSource);
            }
            _sourceHandle = _documents.Add(_model->GetDocumentSource());
            _panelHandle = _panels.Add([this](Vector<EditorDocumentState>& out) { _model->AppendDocuments(out); });
            RegisterDocumentControl(_service, _documents, _panels, [] { return true; });
            RegisterContentValidateControl(_service, {[] { return nullptr; }, [this] { return &_manager; }, [] { return nullptr; }, &_documents, &_panels, [] { return true; }});
            RegisterSceneUndoControl(_service, [] { return nullptr; }, _history, {&_documents, &_panels, [] { return true; }});
            _client = _service.OpenLocalClient("tool");
        }

        /// As the named client of the fixture, whose name the steps it makes carry
        ControlReply Call(StringView method, StringView params = {}) {
            ControlReply reply;
            _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
            _service.Drain();
            return reply;
        }

        /// `value` of `doc_get` as it stands in the answer, or the code of the refusal
        String Get(StringView params) {
            const ControlReply reply = Call("doc_get", params);
            return reply.IsOk() ? RawOf(reply.Result(), "value") : reply.ErrorCode();
        }

        /// The ids of the rows of `editor_state` that are unsaved
        Vector<String> DirtyRows() const {
            Vector<String> ids;
            for (const EditorDocumentState& row : _panels.Collect()) {
                if (row.dirty) {
                    ids.push_back(row.id);
                }
            }
            return ids;
        }

        /// The steps of the selected config, as every editor of it sees them
        const CommandHistory* History() const {
            const ConfigDocumentSession* const session = _model->GetStore().GetSelected();
            return session != nullptr ? &session->GetHistory() : nullptr;
        }

        size_t Position() const {
            return History() != nullptr ? History()->GetPosition() : 0;
        }

        /// What `edit.undo` does in an editor of the selected config
        EditResult Undo() {
            ConfigDocumentSession* const session = _model->GetStore().GetSelected();
            return session != nullptr ? session->Undo([](StringView) {}) : EditResult::NothingToDo;
        }

        Path LoggerFile() const {
            return _root / "config" / "LoggerConfig.xml";
        }

        Path _base;
        Path _root;
        Path _overlay;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        IntrusivePtr<ConfigEditorPanelModel> _model;
        ContentDocuments _documents;
        UniquePtr<XmlShapeDocumentSource> _shapeSource;
        ContentDocumentsHandle _shapeHandle;
        ContentDocumentsHandle _sourceHandle;
        EditorDocuments _panels;
        EditorDocumentsHandle _panelHandle;
        SceneEditHistory _history;
        ControlService _service;
        IntrusivePtr<ControlClient> _client;
    };

    TEST_F(ConfigDocumentControlTest, TheListHoldsEveryXmlConfigThatIsNoContentFile) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const ControlReply reply = Call("doc_list", R"({"kind":"config"})");

        Vector<String> rows;
        for (const JsonView item : MemberOf(reply.Result(), "documents").Items()) {
            rows.push_back(Format("{} {} {}", StringOf(item, "id"), StringOf(item, "path"), BoolOf(item, "open").value_or(true)));
        }
        EXPECT_EQ(rows,
                  (Vector<String>{"config:AudioConfig config/AudioConfig.xml false", "config:DocTextConfig config/DocTextConfig.xml false", "config:LoggerConfig config/LoggerConfig.xml false"}));
        EXPECT_EQ(Call("doc_open", R"({"path":"config/DocWater.material.xml"})").ErrorCode(), "unknown_document");
    }

    TEST_F(ConfigDocumentControlTest, AFileOfTheShapeRegistryIsOneRowAndTheShapedDocumentOpensIt) {
        WriteFile(_root / "config" / "DocShaped.xml", kShapedText);
        ASSERT_NO_FATAL_FAILURE(Start(/*withOverlay=*/false, /*withShapes=*/true));

        const ControlReply reply = Call("doc_list", R"({"kind":"config"})");
        size_t shaped = 0;
        for (const JsonView item : MemberOf(reply.Result(), "documents").Items()) {
            shaped += StringOf(item, "id") == "config:DocShaped" ? 1 : 0;
        }
        EXPECT_EQ(shaped, 1u);
        const ControlReply opened = Call("doc_open", R"({"path":"config/DocShaped.xml"})");
        ASSERT_TRUE(opened.IsOk()) << opened.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(opened.Result(), "id"), "config:DocShaped");
        EXPECT_EQ(Get(R"({"document":"config:DocShaped","path":"value"})"), "\"one\"");
        // The Config Editor's own source does not take it: the model holds no session of it
        EXPECT_EQ(_model->GetDocumentSource().Find("config:DocShaped"), nullptr);
    }

    TEST_F(ConfigDocumentControlTest, TheScopeSeparatesTheEditorsOwnFilesFromTheAppsContent) {
        WriteFile(_root / "config" / "panels" / "ConsolePanel.xml", ReadShippedConfig("panels/ConsolePanel.xml"));
        WriteFile(_root / "config" / "EditorConfig.xml", ReadShippedConfig("EditorConfig.xml"));
        ASSERT_NO_FATAL_FAILURE(Start());

        const auto rows = [this](StringView params) {
            Vector<String> ids;
            const ControlReply reply = Call("doc_list", params);
            for (const JsonView item : MemberOf(reply.Result(), "documents").Items()) {
                if (StringOf(item, "kind") == "config") {
                    ids.push_back(Format("{} {}", StringOf(item, "id"), StringOf(item, "scope")));
                }
            }
            return ids;
        };

        const Vector<String> editor = {"config:ConsolePanel editor", "config:EditorConfig editor"};
        const Vector<String> app = {"config:AudioConfig app", "config:DocTextConfig app", "config:LoggerConfig app"};
        EXPECT_EQ(rows(R"({"scope":"editor"})"), editor);
        EXPECT_EQ(rows(R"({"scope":"app"})"), app);
        Vector<String> everything = app;
        everything.insert(everything.end(), editor.begin(), editor.end());
        eastl::sort(everything.begin(), everything.end());
        EXPECT_EQ(rows({}), everything);
        EXPECT_EQ(rows(R"({"scope":"all"})"), everything);
        EXPECT_EQ(Call("doc_list", R"({"scope":"Editor"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("doc_list", R"({"scope":1})").ErrorCode(), "invalid_params");
        EXPECT_EQ(StringOf(Call("doc_open", kOpenAudio).Result(), "scope"), "app");
    }

    TEST_F(ConfigDocumentControlTest, AClientReadsWritesAndSavesOneLineOfAConfig) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const String before = ReadFile(LoggerFile());

        const ControlReply opened = Call("doc_open", kOpenLogger);
        ASSERT_TRUE(opened.IsOk()) << opened.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(opened.Result(), "id"), "config:LoggerConfig");
        EXPECT_EQ(Get(kGetLevel), "\"Debug\"");
        EXPECT_TRUE(DirtyRows().empty());

        const ControlReply set = Call("doc_set", kSetLevel);
        ASSERT_TRUE(set.IsOk()) << set.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(set.Result(), "dirty"), true);
        EXPECT_EQ(DirtyRows(), (Vector<String>{"config:LoggerConfig"}));
        EXPECT_EQ(ReadFile(LoggerFile()), before) << "an edit stays in memory";
        const ControlReply snapshot = Call("doc_snapshot", R"({"document":"config:LoggerConfig","path":"sinks[0]"})");
        EXPECT_EQ(StringOf(MemberOf(snapshot.Result(), "value"), "minLevel"), "Warning");

        const ControlReply saved = Call("doc_save", kSaveLogger);

        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        EXPECT_EQ(Path(StringOf(saved.Result(), "file")), LoggerFile());
        EXPECT_TRUE(DirtyRows().empty());
        const Vector<String> changed = ChangedLines(before, ReadFile(LoggerFile()));
        ASSERT_EQ(changed.size(), 1u);
        EXPECT_NE(changed[0].find("minLevel=\"Warning\""), String::npos) << changed[0].c_str();
    }

    TEST_F(ConfigDocumentControlTest, APutOfAnObjectIsOneStepThatTheDocumentsUndoTakesBackAndASaveWrites) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const Path audioFile = _root / "config" / "AudioConfig.xml";
        const String before = ReadFile(audioFile);
        ASSERT_TRUE(Call("doc_open", kOpenAudio).IsOk());

        const ControlReply put = Call("doc_put", kPutMusic);

        ASSERT_TRUE(put.IsOk()) << put.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(put.Result(), "changed"), true);
        EXPECT_EQ(BoolOf(put.Result(), "dirty"), true);
        EXPECT_EQ(DirtyRows(), (Vector<String>{"config:AudioConfig"}));
        EXPECT_EQ(RawOf(MemberOf(Call("doc_snapshot", R"({"document":"config:AudioConfig","path":"music"})").Result(), "value"), "volume"), "0.5");
        EXPECT_EQ(BoolOf(Call("doc_put", kPutMusic).Result(), "changed"), false) << "the value held is no step";
        EXPECT_EQ(Call("doc_put", R"({"document":"config:AudioConfig","path":"music","value":{"volume":9}})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("doc_put", R"({"document":"config:AudioConfig","path":"music"})").ErrorCode(), "invalid_params") << "'value' is required";

        ASSERT_TRUE(Call("doc_save", R"({"document":"config:AudioConfig"})").IsOk());

        const Vector<String> changed = ChangedLines(before, ReadFile(audioFile));
        ASSERT_EQ(changed.size(), 1u);
        EXPECT_NE(changed[0].find("volume=\"0.5\""), String::npos) << changed[0].c_str();
        EXPECT_NE(changed[0].find("muted=\"true\""), String::npos) << changed[0].c_str();
        EXPECT_TRUE(DirtyRows().empty());

        ASSERT_TRUE(Call("undo", R"({"document":"config:AudioConfig"})").IsOk());
        EXPECT_EQ(DirtyRows(), (Vector<String>{"config:AudioConfig"})) << "the step is back and the file is as it was saved";
        EXPECT_EQ(Get(R"({"document":"config:AudioConfig","path":"music.volume"})"), "1.0");
    }

    TEST_F(ConfigDocumentControlTest, ASinkIsAddedAndRemovedThroughTheListMethodsAndASaveKeepsTheRestOfTheFile) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const String before = ReadFile(LoggerFile());
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());

        const ControlReply added = Call("doc_list_insert", R"({"document":"config:LoggerConfig","path":"sinks","at":1,"type":"ConsoleSink"})");
        ASSERT_TRUE(added.IsOk()) << added.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(added.Result(), "at"), "1");
        EXPECT_EQ(RawOf(added.Result(), "size"), "5");
        EXPECT_EQ(BoolOf(added.Result(), "dirty"), true);
        const ControlReply data = Call("doc_list_insert", R"({"document":"config:LoggerConfig","path":"sinks","value":{"type":"FileSink","filename":"a.log","priority":3}})");
        ASSERT_TRUE(data.IsOk()) << data.ErrorMessage().c_str();
        const ControlReply removed = Call("doc_list_remove", R"({"document":"config:LoggerConfig","path":"sinks","at":2})");
        ASSERT_TRUE(removed.IsOk()) << removed.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(removed.Result(), "size"), "5");
        EXPECT_EQ(Get(R"({"document":"config:LoggerConfig","path":"sinks[1].type"})"), "\"ConsoleSink\"");
        EXPECT_EQ(Call("doc_list_insert", R"({"document":"config:LoggerConfig","path":"sinks","type":"Nothing"})").ErrorCode(), "unknown_type");
        EXPECT_EQ(Call("doc_list_remove", R"({"document":"config:LoggerConfig","path":"sinks","at":9})").ErrorCode(), "out_of_range");
        EXPECT_EQ(ReadFile(LoggerFile()), before) << "an edit stays in memory";

        ASSERT_TRUE(Call("undo", R"({"document":"config:LoggerConfig","steps":3})").IsOk());
        EXPECT_TRUE(DirtyRows().empty()) << "back at the file as loaded";
        ASSERT_TRUE(Call("redo", R"({"document":"config:LoggerConfig","steps":3})").IsOk());
        ASSERT_TRUE(Call("doc_save", kSaveLogger).IsOk());

        const String after = ReadFile(LoggerFile());
        EXPECT_NE(after.find("filename=\"a.log\""), String::npos) << after.c_str();
        EXPECT_NE(after.find("<!-- Output sink runs first"), String::npos) << "the comments stay";
        EXPECT_EQ(Get(R"({"document":"config:LoggerConfig","path":"sinks[4].filename"})"), "\"a.log\"");
        EXPECT_TRUE(DirtyRows().empty());
    }

    TEST_F(ConfigDocumentControlTest, ASinkTakesTheClassInTypeAndItsFieldsInValue) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());

        const ControlReply added = Call("doc_list_insert", R"({"document":"config:LoggerConfig","path":"sinks","type":"FileSink","value":{"filename":"game.log","minLevel":"Warning"}})");
        ASSERT_TRUE(added.IsOk()) << added.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(added.Result(), "at"), "4");
        EXPECT_EQ(Get(R"({"document":"config:LoggerConfig","path":"sinks[4].type"})"), "\"FileSink\"");
        EXPECT_EQ(Get(R"({"document":"config:LoggerConfig","path":"sinks[4].filename"})"), "\"game.log\"");

        const ControlReply same = Call("doc_list_insert", R"({"document":"config:LoggerConfig","path":"sinks","type":"FileSink","value":{"type":"FileSink","filename":"b.log"}})");
        EXPECT_TRUE(same.IsOk()) << same.ErrorMessage().c_str();
        EXPECT_EQ(Call("doc_list_insert", R"({"document":"config:LoggerConfig","path":"sinks","type":"ConsoleSink","value":{"type":"FileSink","filename":"c.log"}})").ErrorCode(), "invalid_params")
            << "two classes are no choice";
    }

    TEST_F(ConfigDocumentControlTest, TheStartSettingsAnswerAWarningAndStayWritable) {
        WriteFile(_root / "config" / "ApplicationConfig.xml", ReadShippedConfig("ApplicationConfig.xml"));
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", R"({"path":"config/ApplicationConfig.xml"})").IsOk());
        const String before = ReadFile(_root / "config" / "ApplicationConfig.xml");

        const ControlReply set = Call("doc_set", R"({"document":"config:ApplicationConfig","path":"headless","value":true})");
        const ControlReply saved = Call("doc_save", R"({"document":"config:ApplicationConfig"})");

        ASSERT_TRUE(set.IsOk()) << set.ErrorMessage().c_str();
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        EXPECT_NE(StringOf(set.Result(), "warning").find("next start"), String::npos);
        EXPECT_NE(StringOf(saved.Result(), "warning").find("next start"), String::npos);
        EXPECT_NE(ReadFile(_root / "config" / "ApplicationConfig.xml"), before) << "the write is not refused";

        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        const ControlReply other = Call("doc_set", kSetLevel);
        const ControlReply otherSaved = Call("doc_save", kSaveLogger);
        ASSERT_TRUE(other.IsOk()) << other.ErrorMessage().c_str();
        ASSERT_TRUE(otherSaved.IsOk()) << otherSaved.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(other.Result(), "warning"), "");
        EXPECT_EQ(RawOf(otherSaved.Result(), "warning"), "");
    }

    TEST_F(ConfigDocumentControlTest, AConfigTakesNoNodeInAnAddress) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());

        EXPECT_EQ(Call("doc_get", R"({"document":"config:LoggerConfig","path":"sinks[0].minLevel","node":"Board"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("doc_set", R"({"document":"config:LoggerConfig","path":"sinks[0].minLevel","value":"Error","component":"A"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("doc_snapshot", R"({"document":"config:LoggerConfig","node":1})").ErrorCode(), "invalid_params");
        EXPECT_TRUE(DirtyRows().empty());
    }

    TEST_F(ConfigDocumentControlTest, ATextWithANulByteIsRefusedAndTheFieldKeepsItsValue) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());

        const ControlReply refused = Call("doc_set", R"({"document":"config:LoggerConfig","path":"sinks[2].filename","value":"a\u0000b"})");

        EXPECT_EQ(refused.ErrorCode(), "out_of_range");
        EXPECT_EQ(Get(R"({"document":"config:LoggerConfig","path":"sinks[2].filename"})"), "\"engine.log\"");
        EXPECT_TRUE(DirtyRows().empty());
    }

    TEST_F(ConfigDocumentControlTest, AWholeValueWithATextThatHoldsANulByteIsRefusedAndNothingChanges) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());

        const ControlReply added = Call("doc_list_insert", R"({"document":"config:LoggerConfig","path":"sinks","value":{"type":"FileSink","filename":"a\u0000b"}})");

        EXPECT_EQ(added.ErrorCode(), "invalid_params");
        EXPECT_TRUE(DirtyRows().empty());
    }

    TEST_F(ConfigDocumentControlTest, ASaveTheCheckOfTheTypeRefusesWritesNothingAndKeepsTheEditsUntilTheyAreUndone) {
        WriteFile(_root / "config" / "DocChecked.xml", kCheckedText);
        ASSERT_NO_FATAL_FAILURE(Start());
        const Path file = _root / "config" / "DocChecked.xml";
        ASSERT_TRUE(Call("doc_open", R"({"path":"config/DocChecked.xml"})").IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLimit).IsOk());
        ASSERT_TRUE(Call("doc_set", R"({"document":"config:DocChecked","path":"floor","value":-2})").IsOk());

        const ControlReply refused = Call("doc_save", kSaveChecked);

        EXPECT_EQ(refused.ErrorCode(), "save_failed");
        EXPECT_NE(refused.ErrorMessage().find("limit 11 is above 10"), String::npos) << refused.ErrorMessage().c_str();
        EXPECT_NE(refused.ErrorMessage().find("floor -2 is below 0"), String::npos) << refused.ErrorMessage().c_str();
        EXPECT_EQ(ReadFile(file), String(kCheckedText)) << "a refused save writes nothing";
        EXPECT_EQ(DirtyRows(), (Vector<String>{"config:DocChecked"}));
        EXPECT_EQ(Get(R"({"document":"config:DocChecked","path":"limit"})"), "11") << "the edits stay";

        const ControlReply checked = Call("content_validate", kSaveChecked);
        ASSERT_TRUE(checked.IsOk()) << checked.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(checked.Result(), "errors"), Optional<int64_t>(2));
        EXPECT_NE(RawOf(checked.Result(), "findings").find("limit 11 is above 10"), String::npos);

        ASSERT_TRUE(Call("undo", R"({"document":"config:DocChecked","steps":2})").IsOk());
        EXPECT_TRUE(DirtyRows().empty()) << "back at the file as loaded";
        EXPECT_EQ(IntOf(Call("content_validate", kSaveChecked).Result(), "errors"), Optional<int64_t>(0));
        ASSERT_TRUE(Call("doc_set", kSetLimit).IsOk());
        EXPECT_EQ(Call("doc_save", kSaveChecked).ErrorCode(), "save_failed");
        ASSERT_TRUE(Call("doc_set", R"({"document":"config:DocChecked","path":"limit","value":8})").IsOk());
        EXPECT_TRUE(Call("doc_save", kSaveChecked).IsOk()) << "fixing the value is the other way out";
        EXPECT_TRUE(DirtyRows().empty());
    }

    TEST_F(ConfigDocumentControlTest, ACleanDocumentOfACheckedTypeSavesAndValidatesAsAnyOther) {
        WriteFile(_root / "config" / "DocChecked.xml", kCheckedText);
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", R"({"path":"config/DocChecked.xml"})").IsOk());
        ASSERT_TRUE(Call("doc_set", R"({"document":"config:DocChecked","path":"limit","value":9})").IsOk());

        EXPECT_EQ(IntOf(Call("content_validate", kSaveChecked).Result(), "errors"), Optional<int64_t>(0));
        ASSERT_TRUE(Call("doc_save", kSaveChecked).IsOk());

        const Vector<String> changed = ChangedLines(String(kCheckedText), ReadFile(_root / "config" / "DocChecked.xml"));
        ASSERT_EQ(changed.size(), 1u);
        EXPECT_NE(changed[0].find("limit=\"9\""), String::npos) << changed[0].c_str();
        EXPECT_TRUE(DirtyRows().empty());
    }

    TEST_F(ConfigDocumentControlTest, ASaveWithNothingToWriteLeavesTheFileAlone) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        // A save of a session would write the loaded document over this
        WriteFile(LoggerFile(), "<root/>\n");

        EXPECT_TRUE(Call("doc_save", kSaveLogger).IsOk());

        EXPECT_EQ(ReadFile(LoggerFile()), "<root/>\n");
    }

    TEST_F(ConfigDocumentControlTest, ASaveThatCannotWriteKeepsTheDocumentUnsaved) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());
        // A folder where the file was: nothing can be written there
        RemoveFileIfPresent(LoggerFile());
        MakeDirectory(LoggerFile());

        EXPECT_EQ(Call("doc_save", kSaveLogger).ErrorCode(), "save_failed");
        EXPECT_EQ(DirtyRows(), (Vector<String>{"config:LoggerConfig"}));

        RemoveDirectory(LoggerFile());
        EXPECT_TRUE(Call("doc_save", kSaveLogger).IsOk());
        EXPECT_NE(ReadFile(LoggerFile()).find("minLevel=\"Warning\""), String::npos);
    }

    TEST_F(ConfigDocumentControlTest, UnderAContentOverlayTheCheckoutKeepsItsBytesAndTheSaveNamesTheCopy) {
        ASSERT_NO_FATAL_FAILURE(Start(/*withOverlay=*/true));
        const String before = ReadFile(LoggerFile());
        _model->SelectConfig(kLoggerConfig);
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());

        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());
        const ControlReply saved = Call("doc_save", kSaveLogger);

        const Path copy = _overlay / "config" / "LoggerConfig.xml";
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        EXPECT_EQ(Path(StringOf(saved.Result(), "file")), copy);
        EXPECT_EQ(ReadFile(LoggerFile()), before);
        EXPECT_NE(ReadFile(copy).find("minLevel=\"Warning\""), String::npos);
    }

    TEST_F(ConfigDocumentControlTest, AClientsWriteIsAnUnsavedEditThatAnEditorTakesBack) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());

        _model->SelectConfig(kLoggerConfig);

        EXPECT_TRUE(_model->HasUnsavedEdits());
        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Get(kGetLevel), "\"Debug\"");
        EXPECT_FALSE(_model->HasUnsavedEdits());

        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());
        EXPECT_TRUE(_model->HasUnsavedEdits());
    }

    TEST_F(ConfigDocumentControlTest, TheDocumentMovesTheOneHistoryTheEditorsUse) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _model->SelectConfig(kLoggerConfig);
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());
        ContentDocument* const document = _documents.Find("config:LoggerConfig");
        ASSERT_NE(document, nullptr);
        const auto history = document->GetHistory();
        ASSERT_TRUE(history.has_value());
        EXPECT_EQ(*history, History()) << "one history per config";
        EXPECT_EQ((*history)->GetPosition(), 1u);

        EXPECT_EQ(document->JumpTo(0).value(), EditResult::Applied);

        EXPECT_EQ(Get(kGetLevel), "\"Debug\"");
        EXPECT_EQ(Position(), 0u);
        EXPECT_TRUE(DirtyRows().empty());
        EXPECT_FALSE(_model->HasUnsavedEdits());

        EXPECT_EQ(document->JumpTo(1).value(), EditResult::Applied);
        EXPECT_EQ(Get(kGetLevel), "\"Warning\"");
        EXPECT_EQ(DirtyRows(), (Vector<String>{"config:LoggerConfig"}));
        EXPECT_EQ(document->JumpTo(1).value(), EditResult::NothingToDo);

        // An editor's undo takes back the step a client's JumpTo made again
        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Get(kGetLevel), "\"Debug\"");
        EXPECT_EQ((*history)->GetPosition(), 0u);
    }

    TEST_F(ConfigDocumentControlTest, AnOpenDocumentKeepsItsEditsWhateverIsSelected) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _model->SelectConfig(kLoggerConfig);
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());

        _model->SelectConfig(kTextConfig);

        EXPECT_EQ(DirtyRows(), (Vector<String>{"config:LoggerConfig"})) << "another config is selected";
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        EXPECT_EQ(Get(kGetLevel), "\"Warning\"");
    }

    TEST_F(ConfigDocumentControlTest, ASelectedConfigTakesNoWriteOfAClientUntilItIsOpened) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _model->SelectConfig(kLoggerConfig);

        EXPECT_EQ(Call("doc_set", kSetLevel).ErrorCode(), "unknown_document");

        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        _model->SelectConfig(kTextConfig);
        EXPECT_EQ(Get(kGetLevel), "\"Debug\"");
    }

    TEST_F(ConfigDocumentControlTest, AChangeOnDiskDropsTheEditsOfAnOpenDocument) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());

        ASSERT_TRUE(_manager.ReloadConfig(kLoggerConfig));

        EXPECT_TRUE(DirtyRows().empty());
        EXPECT_EQ(Get(kGetLevel), "\"Debug\"");
    }

    TEST_F(ConfigDocumentControlTest, TheSaveAfterAChangeOnDiskDroppedTheEditsSaysSoOnce) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());
        WriteFile(LoggerFile(), ReadShippedConfig("LoggerConfig.xml") + "<!-- by hand -->\n");
        ASSERT_TRUE(_manager.ReloadConfig(kLoggerConfig));
        constexpr const char* kNote = "they were dropped";

        const ControlReply first = Call("doc_save", kSaveLogger);
        const ControlReply second = Call("doc_save", kSaveLogger);

        ASSERT_TRUE(first.IsOk()) << first.ErrorMessage().c_str();
        EXPECT_NE(RawOf(first.Result(), "notes").find(kNote), String::npos) << RawOf(first.Result(), "notes").c_str();
        ASSERT_TRUE(second.IsOk()) << second.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(second.Result(), "notes"), "[]");
    }

    // The sprite library has a source of its own: whichever source is asked first, the file opens as one document
    TEST_F(ConfigDocumentControlTest, TheSpriteLibraryFileIsNoConfigDocument) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Call("doc_open", R"({"path":"config/TextureLibrary.xml"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Get(R"({"document":"config:TextureLibrary","path":"sprites"})"), "unknown_document");
    }

    // The configs are asked first here: a content file is not theirs whatever the order
    TEST_F(ConfigDocumentControlTest, TheConfigsAndTheNodeFilesEachOpenTheirOwnFiles) {
        ASSERT_NO_FATAL_FAILURE(Start());
        NodeFileDocumentSource nodes(_fileSystem, [this] { return &_manager; }, [] { return nullptr; });
        const ContentDocumentsHandle nodesHandle = _documents.Add(nodes);

        const ControlReply config = Call("doc_open", kOpenLogger);
        const ControlReply node = Call("doc_open", R"({"path":"config/nodes/DocNode.xml"})");

        EXPECT_EQ(StringOf(config.Result(), "kind"), "config") << config.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(node.Result(), "kind"), "nodeFile") << node.ErrorMessage().c_str();
        EXPECT_EQ(Call("doc_open", R"({"path":"config/SceneConfig.xml"})").ErrorCode(), "unknown_document");
    }

    TEST_F(ConfigDocumentControlTest, WhatDoesNotOpenSaysWhy) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const ControlReply text = Call("doc_open", R"({"path":"config/DocTextConfig.xml"})");
        EXPECT_EQ(text.ErrorCode(), "not_editable");
        EXPECT_NE(text.ErrorMessage().find("no reflected type"), String::npos) << text.ErrorMessage().c_str();
        EXPECT_EQ(_model->GetStore().Find(kTextConfig), nullptr) << "a refused open keeps no session";
        // The content files are those of other sources
        EXPECT_EQ(Call("doc_open", R"({"path":"config/SceneConfig.xml"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_open", R"({"path":"config/nodes/DocNode.xml"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_open", R"({"path":"config/NoSuchConfig.xml"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_open", R"({"path":"LoggerConfig"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Get(R"({"document":"config:a name no pool holds yet","path":"x"})"), "unknown_document");
    }

    TEST_F(ConfigDocumentControlTest, UndoOfTheDocumentAndTheHistoryOfThePanelAreOne) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _model->SelectConfig(kLoggerConfig);
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());
        ASSERT_EQ(DirtyRows(), (Vector<String>{"config:LoggerConfig"}));

        const ControlReply listed = Call("history", kSaveLogger);
        ASSERT_TRUE(listed.IsOk()) << listed.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(listed.Result(), "count"), Optional<int64_t>(1));
        EXPECT_EQ(StringOf(*MemberOf(listed.Result(), "steps").Items().begin(), "author"), "tool");
        const ControlReply undone = Call("undo", kSaveLogger);

        ASSERT_TRUE(undone.IsOk()) << undone.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(undone.Result(), "applied"), Optional<int64_t>(1));
        EXPECT_EQ(BoolOf(undone.Result(), "dirty"), Optional<bool>(false));
        EXPECT_EQ(Get(kGetLevel), "\"Debug\"");
        EXPECT_EQ(Position(), 0u);
        EXPECT_TRUE(DirtyRows().empty());
        const ControlReply redone = Call("redo", kSaveLogger);
        EXPECT_EQ(IntOf(redone.Result(), "applied"), Optional<int64_t>(1));
        EXPECT_EQ(Get(kGetLevel), "\"Warning\"");
        EXPECT_EQ(Position(), 1u);
        EXPECT_EQ(DirtyRows(), (Vector<String>{"config:LoggerConfig"}));
    }

    TEST_F(ConfigDocumentControlTest, AnEditorsUndoTakesBackAClientsStepAndAClientsRedoMakesItAgain) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _model->SelectConfig(kLoggerConfig);
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());

        ASSERT_EQ(Undo(), EditResult::Applied);
        const ControlReply listed = Call("history", kSaveLogger);
        EXPECT_EQ(IntOf(listed.Result(), "position"), Optional<int64_t>(0));
        EXPECT_EQ(IntOf(listed.Result(), "count"), Optional<int64_t>(1));
        const ControlReply redone = Call("redo", kSaveLogger);

        EXPECT_EQ(IntOf(redone.Result(), "applied"), Optional<int64_t>(1));
        EXPECT_EQ(Get(kGetLevel), "\"Warning\"");
    }

    TEST_F(ConfigDocumentControlTest, AConfigNoCookerClaimsIsOpenedAndASavedInsertIsWrittenWithTheNameOfItsFile) {
        const Path file = _root / "config" / "DocRows.xml";
        WriteFile(file, kRowsText);
        ASSERT_NO_FATAL_FAILURE(Start());
        const ControlReply opened = Call("doc_open", R"({"path":"config/DocRows.xml"})");
        ASSERT_TRUE(opened.IsOk()) << opened.ErrorMessage().c_str();

        const ControlReply added = Call("doc_list_insert", R"({"document":"config:DocRows","path":"list","value":{"width":7}})");
        ASSERT_TRUE(added.IsOk()) << added.ErrorMessage().c_str();
        EXPECT_EQ(ReadFile(file), kRowsText) << "an edit stays in memory";
        ASSERT_TRUE(Call("doc_save", R"({"document":"config:DocRows"})").IsOk());

        const String after = ReadFile(file);
        EXPECT_NE(after.find("<row width=\"7\""), String::npos) << after.c_str();
        EXPECT_EQ(after.find("<item"), String::npos) << "the file's own name, not the reflected one: " << after.c_str();
        EXPECT_NE(after.find("<!-- kept -->"), String::npos) << after.c_str();
        EXPECT_EQ(Get(R"({"document":"config:DocRows","path":"list[0].width"})"), "7");
    }

    TEST_F(ConfigDocumentControlTest, ASaveOverAChangeOnDiskIsRefusedAndTheDocumentStaysUnsaved) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());
        constexpr StringView kConflictText = "<<<<<<< ours\n<root/>\n=======\n<root/>\n>>>>>>> theirs\n";
        WriteFile(LoggerFile(), kConflictText);

        const ControlReply refused = Call("doc_save", kSaveLogger);

        EXPECT_EQ(refused.ErrorCode(), "save_failed");
        EXPECT_NE(refused.ErrorMessage().find("changed on disk since it was read"), String::npos) << refused.ErrorMessage().c_str();
        EXPECT_EQ(ReadFile(LoggerFile()), String(kConflictText));
        EXPECT_EQ(DirtyRows(), (Vector<String>{"config:LoggerConfig"}));
        EXPECT_EQ(Get(kGetLevel), "\"Warning\"") << "the edits stay";
    }

    TEST_F(ConfigDocumentControlTest, TheChoiceAfterARefusedSaveWritesOverTheChangeOnlyWhenAsked) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _model->SelectConfig(kLoggerConfig);
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());
        WriteFile(LoggerFile(), "<root/>\n");
        const auto run = [this](PoolString command) { return _model->RunCommand(command.ToStringView(), {}); };
        run(EditorCommandIds::kConfigEditorSaveOverDisk);
        EXPECT_EQ(ReadFile(LoggerFile()), "<root/>\n") << "no save was refused yet";

        run(EditorCommandIds::kConfigSave);
        EXPECT_TRUE(_model->GetView().saveRefusedOpen);
        EXPECT_EQ(ReadFile(LoggerFile()), "<root/>\n");
        run(EditorCommandIds::kConfigEditorSaveOverDisk);

        EXPECT_FALSE(_model->GetView().saveRefusedOpen);
        EXPECT_NE(ReadFile(LoggerFile()).find("minLevel=\"Warning\""), String::npos);
        EXPECT_TRUE(DirtyRows().empty());
    }

    TEST_F(ConfigDocumentControlTest, ASaveOfADeletedFileIsRefusedOnceAndThenWritesIt) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpenLogger).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLevel).IsOk());
        RemoveFileIfPresent(LoggerFile());

        const ControlReply refused = Call("doc_save", kSaveLogger);

        EXPECT_EQ(refused.ErrorCode(), "save_failed");
        EXPECT_NE(refused.ErrorMessage().find("deleted or moved on disk"), String::npos) << refused.ErrorMessage().c_str();
        EXPECT_FALSE(PathExists(LoggerFile()));
        EXPECT_EQ(DirtyRows(), (Vector<String>{"config:LoggerConfig"}));

        ASSERT_TRUE(Call("doc_save", kSaveLogger).IsOk());
        EXPECT_NE(ReadFile(LoggerFile()).find("minLevel=\"Warning\""), String::npos);
    }

}  // namespace BECore::Tests
