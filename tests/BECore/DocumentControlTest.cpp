#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlFileTouches.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectNotes.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/sort.h>
#include <Fuzz/FuzzProbeAccess.h>
#include <Fuzz/MemoryDocuments.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using Fuzz::MemoryDocument;
        using Fuzz::MemoryDocumentSource;

        EditorDocumentState PanelRow(StringView id, EditorDocumentKind kind, StringView path, bool dirty) {
            return {.id = String(id), .kind = kind, .name = String(id), .dirty = dirty, .path = String(path), .file = Format("/panel/{}", path)};
        }

        /// A kind that overrides none of the new virtuals: what an existing kind answers until it learns them
        class BareDocument final : public ContentDocument {
        public:
            [[nodiscard]] EditorDocumentState GetInfo() const override {
                return {.id = "library:Bare", .kind = EditorDocumentKind::Library, .name = "Bare", .path = "config/Bare.xml", .file = "/memory/config/Bare.xml"};
            }

            [[nodiscard]] std::expected<PropertyValue, ControlError> Get(const ContentAddress& /*address*/) override {
                return std::unexpected(MakeControlError(ControlErrors::kNotEditable, "no"));
            }

            [[nodiscard]] std::expected<void, ControlError> Set(const ContentAddress& /*address*/, const PropertyValue& /*value*/) override {
                return std::unexpected(MakeControlError(ControlErrors::kNotEditable, "no"));
            }

            [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const ContentAddress& /*address*/, JsonWriter& /*writer*/) override {
                return std::unexpected(MakeControlError(ControlErrors::kNotEditable, "no"));
            }

            [[nodiscard]] std::expected<Vector<String>, ControlError> Save() override {
                return Vector<String>{};
            }
        };

        class BareSource final : public ContentDocumentSource {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Library;
            }

            void AppendFiles(Vector<EditorDocumentState>& out) override {
                out.push_back(_document.GetInfo());
            }

            void AppendNewKinds(Vector<NewContentKind>& /*out*/) override {}

            [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView path) override {
                return StringView(_document.GetInfo().path) == path ? &_document : nullptr;
            }

            [[nodiscard]] ContentDocument* Find(StringView id) override {
                return StringView(_document.GetInfo().id) == id ? &_document : nullptr;
            }

        private:
            BareDocument _document;
        };

        /// A source that declares a kind with choices and one with none made, and takes no path
        class DeclaringSource final : public ContentDocumentSource {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Material;
            }

            void AppendFiles(Vector<EditorDocumentState>& /*out*/) override {}

            [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView /*path*/) override {
                return nullptr;
            }

            [[nodiscard]] ContentDocument* Find(StringView /*id*/) override {
                return nullptr;
            }

            void AppendNewKinds(Vector<NewContentKind>& out) override {
                out.push_back({.create = "thing", .path = "assets/<name>.thing", .of = {"Lit"_intern}});
                out.push_back({.create = "plain", .path = "config/<name>.plain"});
                out.push_back({.path = "config/Hand.xml", .reason = "written by hand", .document = EditorDocumentKind::Config});
            }

            [[nodiscard]] std::expected<ContentDocument*, ControlError> Create(const NewContentRequest& request) override {
                lastOf = String(request.of);
                return nullptr;
            }

            String lastOf;
        };

        Vector<String> TextsOf(JsonView documents, StringView key) {
            Vector<String> texts;
            for (const JsonView item : documents.Items()) {
                texts.push_back(StringOf(item, key));
            }
            return texts;
        }

    }  // namespace

    /// The `doc_*` methods over a ControlService, sources and editor panels of the test's own
    class DocumentControlTest : public ::testing::Test {
    protected:
        void SetUp() override {
            RegisterDocumentControl(_service, _documents, _panels, [this] { return _editorRuns; }, &_files);
        }

        /// The config source with the closed document `config:App`
        MemoryDocument& AddConfig() {
            _configHandle = _documents.Add(_configs);
            return _configs.Add("App", Fuzz::MakeProbeRef(_state));
        }

        void AddPanelRow(EditorDocumentState row) {
            _rows.push_back(std::move(row));
            if (_rows.size() == 1) {
                _panelHandle = _panels.Add([this](Vector<EditorDocumentState>& out) {
                    for (const EditorDocumentState& each : _rows) {
                        out.push_back(each);
                    }
                });
            }
        }

        ControlReply Call(StringView method, StringView params = {}) {
            return CallControlText(_service, 1, method, params);
        }

        ControlReply CallAs(const IntrusivePtr<ControlClient>& client, StringView method, StringView params) {
            return CallControlText(_service, 1, method, params, client);
        }

        Fuzz::ProbeState _state = Fuzz::MakeFilledProbe();
        Vector<EditorDocumentState> _rows;
        bool _editorRuns = true;
        MemoryDocumentSource _configs{EditorDocumentKind::Config};
        // After the sources: a handle ends before its source
        ContentDocuments _documents;
        ContentDocumentsHandle _configHandle;
        EditorDocuments _panels;
        EditorDocumentsHandle _panelHandle;
        FileSystem _files;  // no project unless a test sets one
        ControlService _service;
    };

    TEST_F(DocumentControlTest, WithNoSourceEveryMethodAnswersCleanly) {
        EXPECT_EQ(Call("doc_list").Result().Raw(), R"({"documents":[]})");
        EXPECT_EQ(Call("doc_open", R"({"path":"config/App.xml"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_get", R"({"document":"config:App","path":"i32"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_set", R"({"document":"config:App","path":"i32","value":1})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_snapshot", R"({"document":"config:App"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_save", R"({"document":"config:App"})").ErrorCode(), "unknown_document");
    }

    TEST_F(DocumentControlTest, OutsideTheEditorEveryMethodAnswersNotEditor) {
        AddConfig().opened = true;
        _editorRuns = false;

        for (const StringView method : {"doc_list", "doc_open", "doc_get", "doc_set", "doc_put", "doc_list_insert", "doc_list_remove", "doc_snapshot", "doc_save"}) {
            EXPECT_EQ(Call(method, R"({"document":"config:App","path":"i32","value":1,"at":0})").ErrorCode(), "not_editor") << method.data();
        }
        EXPECT_NE(_state.i32, 1);
    }

    TEST_F(DocumentControlTest, TheListMergesThePanelRowsWithTheFilesById) {
        AddConfig();
        _configs.Add("Zed", Fuzz::MakeProbeRef(_state)).opened = true;
        AddPanelRow(PanelRow("scene:Main", EditorDocumentKind::Scene, "config/SceneConfig.xml", false));
        // The same document as the file `config:App`: the row of the panel stays
        AddPanelRow(PanelRow("config:App", EditorDocumentKind::Config, "config/App.xml", true));

        const ControlReply reply = Call("doc_list");

        const JsonView documents = MemberOf(reply.Result(), "documents");
        EXPECT_EQ(TextsOf(documents, "id"), (Vector<String>{"config:App", "config:Zed", "scene:Main"}));
        EXPECT_EQ(TextsOf(documents, "file"), (Vector<String>{"/panel/config/App.xml", "/memory/config/Zed.xml", "/panel/config/SceneConfig.xml"}));
        Vector<bool> open;
        Vector<bool> dirty;
        for (const JsonView item : documents.Items()) {
            open.push_back(BoolOf(item, "open").value_or(false));
            dirty.push_back(BoolOf(item, "dirty").value_or(false));
        }
        EXPECT_EQ(open, (Vector<bool>{false, true, false}));
        EXPECT_EQ(dirty, (Vector<bool>{true, false, false}));
    }

    TEST_F(DocumentControlTest, TheListOfAKindHoldsOnlyThatKind) {
        AddConfig();
        AddPanelRow(PanelRow("scene:Main", EditorDocumentKind::Scene, "config/SceneConfig.xml", false));

        EXPECT_EQ(TextsOf(MemberOf(Call("doc_list", R"({"kind":"scene"})").Result(), "documents"), "id"), (Vector<String>{"scene:Main"}));
        EXPECT_EQ(TextsOf(MemberOf(Call("doc_list", R"({"kind":"config"})").Result(), "documents"), "id"), (Vector<String>{"config:App"}));
        EXPECT_EQ(Call("doc_list", R"({"kind":"library"})").Result().Raw(), R"({"documents":[]})");
        EXPECT_EQ(Call("doc_list", R"({"kind":"Config"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("doc_list", R"({"kind":2})").ErrorCode(), "invalid_params");
    }

    TEST_F(DocumentControlTest, OpenAnswersTheRowAndMakesTheDocumentReachable) {
        AddConfig();
        ASSERT_EQ(Call("doc_set", R"({"document":"config:App","path":"i32","value":1})").ErrorCode(), "unknown_document");

        const ControlReply reply = Call("doc_open", R"({"path":"config/App.xml"})");

        EXPECT_EQ(reply.Result().Raw(), R"({"dirty":false,"file":"/memory/config/App.xml","id":"config:App","kind":"config","name":"App","open":true,"path":"config/App.xml","scope":"app"})");
        EXPECT_TRUE(Call("doc_get", R"({"document":"config:App","path":"i32"})").IsOk());
    }

    TEST_F(DocumentControlTest, AReadOpensAListedFileAndAWriteDoesNot) {
        MemoryDocument& document = AddConfig();
        MemoryDocument& other = _configs.Add("Other", Fuzz::MakeProbeRef(_state));
        _configs.Add("Text", Fuzz::MakeProbeRef(_state)).openRefusal = MakeControlError(ControlErrors::kNotEditable, "edited as text");

        EXPECT_EQ(Call("doc_set", R"({"document":"config:App","path":"i32","value":1})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_put", R"({"document":"config:App","path":"i32","value":1})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_list_insert", R"({"document":"config:App","path":"leaves"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_list_remove", R"({"document":"config:App","path":"leaves","at":0})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_save", R"({"document":"config:App"})").ErrorCode(), "unknown_document");
        EXPECT_FALSE(document.opened);

        EXPECT_EQ(IntOf(Call("doc_get", R"({"document":"config:App","path":"i32"})").Result(), "value"), Optional<int64_t>(_state.i32));
        EXPECT_TRUE(Call("doc_snapshot", R"({"document":"config:Other"})").IsOk());
        EXPECT_TRUE(document.opened && other.opened);

        const ControlReply text = Call("doc_get", R"({"document":"config:Text","path":"i32"})");
        EXPECT_EQ(text.ErrorCode(), "not_editable");
        EXPECT_EQ(text.ErrorMessage(), "edited as text");
        EXPECT_EQ(Call("doc_get", R"({"document":"config:Nowhere","path":"i32"})").ErrorCode(), "unknown_document");
    }

    // Every scene is listed with the file that opens the active one
    TEST_F(DocumentControlTest, AReadOpensNoScene) {
        MemoryDocumentSource scenes{EditorDocumentKind::Scene};
        MemoryDocument& other = scenes.Add("Other", Fuzz::MakeProbeRef(_state));
        const ContentDocumentsHandle handle = _documents.Add(scenes);

        EXPECT_EQ(Call("doc_get", R"({"document":"scene:Other","path":"i32"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_snapshot", R"({"document":"scene:Other"})").ErrorCode(), "unknown_document");
        EXPECT_FALSE(other.opened);
    }

    TEST_F(DocumentControlTest, ASetAnswersWhatTheDocumentHoldsAndASaveTheFileItWrote) {
        MemoryDocument& document = AddConfig();
        document.opened = true;
        document.savedFile = "/overlay/config/App.xml";
        document.saveNotes = {"a line the writer could not keep"};

        const ControlReply set = Call("doc_set", R"({"document":"config:App","path":"leaves[0].weight","value":2})");

        EXPECT_EQ(set.Result().Raw(), R"({"dirty":true,"document":"config:App","path":"leaves[0].weight","value":2.0})");
        EXPECT_EQ(Call("doc_get", R"({"document":"config:App","path":"leaves[0].weight"})").Result().Raw(), R"({"document":"config:App","path":"leaves[0].weight","value":2.0})");

        const ControlReply saved = Call("doc_save", R"({"document":"config:App"})");

        EXPECT_EQ(saved.Result().Raw(), R"({"document":"config:App","file":"/overlay/config/App.xml","notes":["a line the writer could not keep"],"persistent":true})");
        EXPECT_FALSE(document.info.dirty);
    }

    TEST_F(DocumentControlTest, ASaveSaysWhenTheProjectNotesAreStale) {
        AddConfig().opened = true;
        const TestTempFolder project{"DocumentControlNotes"};
        WriteFile(project.Root() / "project.xml", R"(<project name="K" startScene="main"/>)");
        ASSERT_TRUE(_files.SetProjectFolder(project.Root()).has_value());

        EXPECT_EQ(BoolOf(Call("doc_save", R"({"document":"config:App"})").Result(), "notesStale"), Optional<bool>(true));

        WriteFile(project.Root() / kProjectNotesFile, "## What it is\nA puzzle.\n");
        EXPECT_FALSE(Call("doc_save", R"({"document":"config:App"})").Result().Find("notesStale"));
    }

    TEST_F(DocumentControlTest, AWriteByAClientIsRecordedUnderTheFileOfTheDocumentAndARefusedOneIsNot) {
        MemoryDocument& document = AddConfig();
        document.opened = true;
        document.info.path = "config/App.xml";
        const IntrusivePtr<ControlClient> agent = _service.OpenLocalClient("agent");
        const auto written = [&] { return _service.FileTouches().GetVersion(); };
        uint64_t version = written();

        CallAs(agent, "doc_get", R"({"document":"config:App","path":"i32"})");
        CallAs(agent, "doc_set", R"({"document":"config:App","path":"missing","value":2})");
        CallAs(agent, "doc_list_remove", R"({"document":"config:App","path":"leaves","at":900})");
        CallAs(agent, "doc_put", Format(R"({{"document":"config:App","path":"i32","value":{}}})", _state.i32));
        EXPECT_EQ(written(), version);

        constexpr Array<Array<StringView, 2>, 5> kWrites = {{{"doc_set", R"({"document":"config:App","path":"leaves[0].weight","value":2})"},
                                                             {"doc_put", R"({"document":"config:App","path":"i32","value":41})"},
                                                             {"doc_list_insert", R"({"document":"config:App","path":"leaves"})"},
                                                             {"doc_list_remove", R"({"document":"config:App","path":"leaves","at":0})"},
                                                             {"doc_save", R"({"document":"config:App"})"}}};
        for (const auto& [method, params] : kWrites) {
            ASSERT_TRUE(CallAs(agent, method, params).IsOk()) << method.data();
            EXPECT_NE(written(), version) << method.data();
            version = written();
        }
        ASSERT_EQ(_service.FileTouches().Size(), 1u);
        EXPECT_EQ(_service.FileTouches().At(0).path, "config/App.xml");
    }

    TEST_F(DocumentControlTest, ASnapshotTakesTheWholeDocumentOrWhatThePathNames) {
        AddConfig().opened = true;

        const ControlReply whole = Call("doc_snapshot", R"({"document":"config:App"})");
        const ControlReply part = Call("doc_snapshot", R"({"document":"config:App","path":"i32"})");

        EXPECT_EQ(IntOf(MemberOf(whole.Result(), "value"), "i32"), Optional<int64_t>(_state.i32));
        EXPECT_EQ(IntOf(part.Result(), "value"), Optional<int64_t>(_state.i32));
        // Nothing of the answer that was begun reaches the client
        const ControlReply refused = Call("doc_snapshot", R"({"document":"config:App","path":"nowhere"})");
        EXPECT_EQ(refused.ErrorCode(), "not_found");
        EXPECT_FALSE(refused.Result().IsValid());
    }

    TEST_F(DocumentControlTest, TheCodesOfTheDocumentReachTheClient) {
        MemoryDocument& document = AddConfig();
        document.opened = true;
        document.saveRefusal = MakeControlError(ContentDocumentErrors::kSaveFailed, "the disk is full");
        _configs.Add("Text", Fuzz::MakeProbeRef(_state)).openRefusal = MakeControlError(ControlErrors::kNotEditable, "edited as text");

        const ControlReply refused = Call("doc_open", R"({"path":"config/Text.xml"})");
        EXPECT_EQ(refused.ErrorCode(), "not_editable");
        EXPECT_EQ(refused.ErrorMessage(), "edited as text");
        EXPECT_EQ(Call("doc_get", R"({"document":"config:App","path":"nowhere"})").ErrorCode(), "not_found");
        EXPECT_EQ(Call("doc_set", R"({"document":"config:App","path":"i32","value":"text"})").ErrorCode(), "type_mismatch");
        EXPECT_EQ(Call("doc_set", R"({"document":"config:App","path":"name","value":"a text no pool holds yet"})").ErrorCode(), "interning");
        EXPECT_FALSE(document.info.dirty);
        EXPECT_EQ(Call("doc_save", R"({"document":"config:App"})").ErrorCode(), "save_failed");
    }

    TEST_F(DocumentControlTest, TheCreatableListHasWhatIsMadeAndWhyTheRestIsNotSortedByPath) {
        DeclaringSource source;
        const ContentDocumentsHandle handle = _documents.Add(source);

        // The MCP server always sends a scope
        const ControlReply reply = Call("doc_list", R"({"creatable":true,"kind":"no kind","scope":"no scope"})");

        const JsonView kinds = MemberOf(reply.Result(), "kinds");
        const Vector<String> paths = TextsOf(kinds, "path");
        EXPECT_TRUE(eastl::is_sorted(paths.begin(), paths.end()));
        size_t fromSwitches = 0;
        for (const JsonView row : kinds.Items()) {
            EXPECT_NE(FindParam(row, "create").has_value(), FindParam(row, "reason").has_value()) << StringOf(row, "path").c_str();
            fromSwitches += StringOf(row, "reason").find("asset_import") != String::npos ? 1 : 0;
            if (StringOf(row, "create") == "thing") {
                EXPECT_EQ(RawOf(row, "of"), R"(["Lit"])");
            } else {
                EXPECT_FALSE(FindParam(row, "of").has_value());
            }
        }
        EXPECT_GT(fromSwitches, 0u) << "the kinds that are no document answer beside the sources";
        EXPECT_TRUE(MemberOf(Call("doc_list", R"({"creatable":false})").Result(), "documents").IsArray());
        EXPECT_EQ(Call("doc_list", R"({"creatable":"yes"})").ErrorCode(), "invalid_params");
    }

    TEST_F(DocumentControlTest, ACreateThatNothingMakesSaysWhatIsOrWhyNot) {
        DeclaringSource source;
        const ContentDocumentsHandle handle = _documents.Add(source);

        const ControlReply unknown = Call("doc_open", R"({"path":"config/a.plain","create":"nothing"})");
        EXPECT_EQ(unknown.ErrorCode(), "invalid_params");
        EXPECT_NE(unknown.ErrorMessage().find("plain, thing"), String::npos) << unknown.ErrorMessage().c_str();
        // By the name of the kind of a document and of an asset
        EXPECT_NE(Call("doc_open", R"({"path":"config/Hand.xml","create":"config"})").ErrorMessage().find("written by hand"), String::npos);
        EXPECT_NE(Call("doc_open", R"({"path":"assets/a.png","create":"texture"})").ErrorMessage().find("asset_make"), String::npos);
        EXPECT_EQ(Call("doc_open", R"({"path":"config/a.plain","create":"plain","of":"Lit"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("doc_open", R"({"path":"assets/a.thing","create":"thing","of":1})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("doc_open", R"({"path":"assets/a.thing","create":"thing","of":"Lit"})").ErrorCode(), "unsupported_kind");
        EXPECT_EQ(source.lastOf, "Lit");
    }

    TEST_F(DocumentControlTest, ADocumentOfAKindWithNoSourceIsUnsupported) {
        AddPanelRow(PanelRow("scene:Main", EditorDocumentKind::Scene, "config/SceneConfig.xml", false));
        // A row of a kind that has a source, which does not have the document
        AddPanelRow(PanelRow("config:Gone", EditorDocumentKind::Config, "config/Gone.xml", false));
        AddConfig();

        EXPECT_EQ(Call("doc_open", R"({"path":"config/SceneConfig.xml"})").ErrorCode(), "unsupported_kind");
        EXPECT_EQ(Call("doc_get", R"({"document":"scene:Main","path":"name"})").ErrorCode(), "unsupported_kind");
        EXPECT_EQ(Call("doc_set", R"({"document":"scene:Main","path":"name","value":""})").ErrorCode(), "unsupported_kind");
        EXPECT_EQ(Call("doc_snapshot", R"({"document":"scene:Main"})").ErrorCode(), "unsupported_kind");
        EXPECT_EQ(Call("doc_save", R"({"document":"scene:Main"})").ErrorCode(), "unsupported_kind");
        EXPECT_EQ(Call("doc_open", R"({"path":"config/Gone.xml"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_save", R"({"document":"config:Gone"})").ErrorCode(), "unknown_document");
    }

    TEST_F(DocumentControlTest, ParamsOfAWrongTypeOrMissingAreInvalid) {
        AddConfig().opened = true;
        const auto refuses = [this](StringView method, StringView params) { EXPECT_EQ(Call(method, params).ErrorCode(), "invalid_params") << method.data() << " " << params.data(); };

        refuses("doc_open", R"({})");
        refuses("doc_open", R"({"path":["config/App.xml"]})");
        refuses("doc_get", R"({"path":"i32"})");
        refuses("doc_get", R"({"document":"config:App"})");
        refuses("doc_get", R"({"document":7,"path":"i32"})");
        refuses("doc_set", R"({"document":"config:App","path":"i32"})");
        refuses("doc_set", R"({"document":"config:App","path":"i32","value":null})");
        refuses("doc_set", R"({"document":"config:App","path":3,"value":1})");
        refuses("doc_snapshot", R"({"document":"config:App","path":false})");
        refuses("doc_snapshot", R"({})");
        refuses("doc_save", R"({"document":{}})");
    }

    TEST_F(DocumentControlTest, TheNodeAndComponentOfAnAddressReachTheDocument) {
        MemoryDocument& document = AddConfig();
        document.opened = true;
        const int32_t before = _state.i32;

        // The fake takes a path alone, so every one of these is refused by the document after it saw the address
        EXPECT_EQ(Call("doc_get", R"({"document":"config:App","path":"x","node":"Board/Cell[1]","component":"TransformComponent","index":2})").ErrorCode(), "invalid_params");
        ASSERT_TRUE(document.asked.has_value());
        EXPECT_EQ(document.asked->path, "x");
        ASSERT_TRUE(document.asked->node.has_value());
        EXPECT_EQ(document.asked->node->path, "Board/Cell[1]");
        EXPECT_EQ(document.asked->node->id, 0u);
        EXPECT_EQ(document.asked->component, Optional<String>(String("TransformComponent")));
        EXPECT_EQ(document.asked->index, 2u);

        EXPECT_EQ(Call("doc_set", R"({"document":"config:App","path":"i32","value":5,"node":7})").ErrorCode(), "invalid_params");
        ASSERT_TRUE(document.asked->node.has_value());
        EXPECT_EQ(document.asked->node->id, 7u);
        EXPECT_FALSE(document.asked->component.has_value());
        EXPECT_EQ(_state.i32, before);

        EXPECT_EQ(Call("doc_snapshot", R"({"document":"config:App","component":"TransformComponent"})").ErrorCode(), "invalid_params");
        EXPECT_TRUE(document.asked->path.empty());
        EXPECT_FALSE(document.asked->node.has_value());
        EXPECT_EQ(document.asked->component, Optional<String>(String("TransformComponent")));
    }

    TEST_F(DocumentControlTest, AnAddressOfAWrongShapeNeverReachesTheDocument) {
        MemoryDocument& document = AddConfig();
        document.opened = true;

        for (const StringView member : {R"("node":true)", R"("node":0)", R"("node":-1)", R"("node":1.5)", R"("component":3)", R"("index":0)", R"("component":"A","index":-1)",
                                        R"("component":"A","index":"0")", R"("component":"A","index":18446744073709551615)"}) {
            const String params = Format(R"({{"document":"config:App","path":"i32","value":1,{}}})", member);
            for (const StringView method : {"doc_get", "doc_set", "doc_snapshot"}) {
                EXPECT_EQ(Call(method, params).ErrorCode(), "invalid_params") << method.data() << " " << params.c_str();
            }
        }

        EXPECT_FALSE(document.asked.has_value());
    }

    TEST_F(DocumentControlTest, EachSourceAnswersItsOwnAndEndsWithItsHandle) {
        AddConfig();
        Fuzz::ProbeState other;
        MemoryDocumentSource library(EditorDocumentKind::Library);
        library.Add("Sprites", Fuzz::MakeProbeRef(other));
        ContentDocumentsHandle libraryHandle = _documents.Add(library);

        ASSERT_TRUE(Call("doc_open", R"({"path":"config/Sprites.xml"})").IsOk());
        ASSERT_TRUE(Call("doc_open", R"({"path":"config/App.xml"})").IsOk());
        ASSERT_TRUE(Call("doc_set", R"({"document":"library:Sprites","path":"i32","value":5})").IsOk());
        EXPECT_EQ(other.i32, 5);
        EXPECT_NE(_state.i32, 5);

        ContentDocumentsHandle moved = std::move(libraryHandle);
        EXPECT_TRUE(Call("doc_get", R"({"document":"library:Sprites","path":"i32"})").IsOk());
        moved.Reset();

        EXPECT_EQ(Call("doc_get", R"({"document":"library:Sprites","path":"i32"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(TextsOf(MemberOf(Call("doc_list").Result(), "documents"), "id"), (Vector<String>{"config:App"}));
    }

    TEST_F(DocumentControlTest, APutWritesALeafOrAnObjectAsOneStepNamingItsClient) {
        MemoryDocument& document = AddConfig();
        document.opened = true;
        const IntrusivePtr<ControlClient> tool = _service.OpenLocalClient("tool");

        const ControlReply leaf = CallAs(tool, "doc_put", R"({"document":"config:App","path":"i32","value":5})");
        const ControlReply object = CallAs(tool, "doc_put", R"({"document":"config:App","path":"leaf","value":{"id":9,"weight":2,"label":"put"}})");

        EXPECT_EQ(leaf.Result().Raw(), R"({"changed":true,"dirty":true,"document":"config:App","path":"i32"})");
        EXPECT_EQ(object.Result().Raw(), R"({"changed":true,"dirty":true,"document":"config:App","path":"leaf"})");
        EXPECT_EQ(_state.i32, 5);
        EXPECT_EQ(_state.leaf.id, 9);
        EXPECT_EQ(_state.leaf.label, "put");
        ASSERT_EQ(document.history.GetPosition(), 2u);
        EXPECT_EQ(document.history.GetStep(0).author, "tool");
        EXPECT_EQ(document.history.GetStep(1).author, "tool");
        ASSERT_TRUE(document.history.GetStep(1).write.has_value());
        EXPECT_FALSE(document.history.GetStep(1).write->hasValues);
        ASSERT_EQ(_documents.GetClientDocuments().size(), 1u);
        EXPECT_EQ(_documents.GetClientDocuments()[0], "config:App");
    }

    TEST_F(DocumentControlTest, APutOfTheValueHeldOrOneThatIsRefusedLeavesNoStep) {
        MemoryDocument& document = AddConfig();
        document.opened = true;

        const ControlReply same = Call("doc_put", Format(R"({{"document":"config:App","path":"i32","value":{}}})", _state.i32));
        EXPECT_EQ(BoolOf(same.Result(), "changed"), false);
        EXPECT_EQ(BoolOf(same.Result(), "dirty"), false);

        EXPECT_EQ(Call("doc_put", R"({"document":"config:App","path":"i32","value":"text"})").ErrorCode(), "type_mismatch");
        EXPECT_EQ(Call("doc_put", R"({"document":"config:App","path":"leaf","value":{"id":"nine"}})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("doc_put", R"({"document":"config:App","path":"nowhere","value":1})").ErrorCode(), "not_found");

        EXPECT_EQ(document.history.GetPosition(), 0u);
        EXPECT_FALSE(document.info.dirty);
        EXPECT_EQ(_state.leaf.id, 7);
    }

    TEST_F(DocumentControlTest, AListInsertTakesALoadedElementOrADefaultOne) {
        MemoryDocument& document = AddConfig();
        document.opened = true;
        const IntrusivePtr<ControlClient> tool = _service.OpenLocalClient("tool");

        const ControlReply loaded = CallAs(tool, "doc_list_insert", R"({"document":"config:App","path":"leaves","at":1,"value":{"id":40,"label":"added"}})");
        const ControlReply defaulted = Call("doc_list_insert", R"({"document":"config:App","path":"leaves"})");

        EXPECT_TRUE(loaded.IsOk()) << loaded.ErrorCode().c_str() << ": " << loaded.ErrorMessage().c_str();
        EXPECT_EQ(loaded.Result().Raw(), R"({"at":1,"dirty":true,"document":"config:App","path":"leaves","size":4})");
        EXPECT_EQ(defaulted.Result().Raw(), R"({"at":4,"dirty":true,"document":"config:App","path":"leaves","size":5})");
        ASSERT_EQ(_state.leaves.size(), 5u);
        EXPECT_EQ(_state.leaves[1].id, 40);
        EXPECT_EQ(_state.leaves[1].label, "added");
        EXPECT_EQ(_state.leaves[4].id, 0);
        ASSERT_EQ(document.history.GetPosition(), 2u);
        EXPECT_EQ(document.history.GetStep(0).author, "tool");
    }

    TEST_F(DocumentControlTest, AListRemoveTakesTheElementOutAndARefusedOneChangesNothing) {
        MemoryDocument& document = AddConfig();
        document.opened = true;

        const ControlReply removed = Call("doc_list_remove", R"({"document":"config:App","path":"leaves","at":0})");

        EXPECT_EQ(removed.Result().Raw(), R"({"at":0,"dirty":true,"document":"config:App","path":"leaves","size":2})");
        EXPECT_EQ(_state.leaves.size(), 2u);
        EXPECT_EQ(Call("doc_list_remove", R"({"document":"config:App","path":"leaves","at":2})").ErrorCode(), "out_of_range");
        EXPECT_EQ(Call("doc_list_remove", R"({"document":"config:App","path":"i32","at":0})").ErrorCode(), "not_a_list");
        EXPECT_EQ(Call("doc_list_insert", R"({"document":"config:App","path":"leaves","type":"Leaf"})").ErrorCode(), "type_mismatch");
        EXPECT_EQ(Call("doc_list_insert", R"({"document":"config:App","path":"leaves","at":9})").ErrorCode(), "out_of_range");
        EXPECT_EQ(_state.leaves.size(), 2u);
        EXPECT_EQ(document.history.GetPosition(), 1u);
    }

    TEST_F(DocumentControlTest, TheStepsOfAPutAndOfTheListEditsAreUndoneByTheDocument) {
        MemoryDocument& document = AddConfig();
        document.opened = true;
        ASSERT_TRUE(Call("doc_put", R"({"document":"config:App","path":"leaf","value":{"id":9}})").IsOk());
        ASSERT_TRUE(Call("doc_list_remove", R"({"document":"config:App","path":"leaves","at":0})").IsOk());

        ASSERT_TRUE(document.JumpTo(0).has_value());

        EXPECT_EQ(_state.leaf.id, 7);
        EXPECT_EQ(_state.leaves.size(), 3u);
        EXPECT_EQ(_state.leaves[0].label, "first");
    }

    TEST_F(DocumentControlTest, TheNewMethodsRefuseWrongParams) {
        AddConfig().opened = true;
        const auto refuses = [this](StringView method, StringView params) { EXPECT_EQ(Call(method, params).ErrorCode(), "invalid_params") << method.data() << " " << params.data(); };

        refuses("doc_put", R"({"document":"config:App","path":"i32"})");
        refuses("doc_put", R"({"document":"config:App","value":1})");
        refuses("doc_put", R"({"path":"i32","value":1})");
        refuses("doc_put", R"({"document":"config:App","path":"i32","value":1,"node":true})");
        refuses("doc_list_remove", R"({"document":"config:App","path":"leaves"})");
        refuses("doc_list_remove", R"({"document":"config:App","path":"leaves","at":-1})");
        refuses("doc_list_remove", R"({"document":"config:App","path":"leaves","at":"0"})");
        refuses("doc_list_insert", R"({"document":"config:App","path":"leaves","at":1.5})");
        refuses("doc_list_insert", R"({"document":"config:App","path":"leaves","value":5})");
        refuses("doc_list_insert", R"({"document":"config:App","path":"leaves","value":[]})");
        refuses("doc_list_insert", R"({"document":"config:App","path":"leaves","type":3})");
        refuses("doc_list_insert", R"({"document":"config:App","value":{}})");
        EXPECT_EQ(_state.leaves.size(), 3u);
    }

    TEST_F(DocumentControlTest, AKindThatOverridesNoneOfTheNewMethodsIsNotEditableAndSaysWhatToUse) {
        BareSource bare;
        ContentDocumentsHandle handle = _documents.Add(bare);
        ASSERT_TRUE(Call("doc_open", R"({"path":"config/Bare.xml"})").IsOk());

        const ControlReply put = Call("doc_put", R"({"document":"library:Bare","path":"x","value":1})");
        const ControlReply insert = Call("doc_list_insert", R"({"document":"library:Bare","path":"x"})");
        const ControlReply remove = Call("doc_list_remove", R"({"document":"library:Bare","path":"x","at":0})");

        EXPECT_EQ(put.ErrorCode(), "not_editable");
        EXPECT_NE(put.ErrorMessage().find("doc_set"), String::npos) << put.ErrorMessage().c_str();
        EXPECT_EQ(insert.ErrorCode(), "not_editable");
        EXPECT_EQ(remove.ErrorCode(), "not_editable");
        EXPECT_NE(remove.ErrorMessage().find("library"), String::npos);
    }

    TEST_F(DocumentControlTest, TheNewMethodsOfADocumentThatIsUnknownAreUnknownDocument) {
        for (const StringView method : {"doc_put", "doc_list_insert", "doc_list_remove"}) {
            EXPECT_EQ(Call(method, R"({"document":"config:App","path":"i32","value":{},"at":0})").ErrorCode(), "unknown_document") << method.data();
        }
    }

    TEST_F(DocumentControlTest, OnlyTheReadsStayOutOfTheActivityJournal) {
        Vector<String> quiet;
        Vector<String> acting;
        for (const ControlMethodListing& method : _service.GetMethods()) {
            ASSERT_NE(method.info, nullptr) << method.name.c_str();
            (method.info->quiet ? quiet : acting).push_back(String(method.name));
        }

        EXPECT_EQ(quiet, (Vector<String>{"doc_get", "doc_list", "doc_snapshot"}));
        EXPECT_EQ(acting, (Vector<String>{"doc_list_insert", "doc_list_remove", "doc_open", "doc_put", "doc_save", "doc_set"}));
    }

    TEST_F(DocumentControlTest, ANullFilterOfTheListIsOneLeftOut) {
        const ControlReply reply = Call("doc_list", R"({"kind":null,"scope":null,"creatable":null})");

        EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
    }

}  // namespace BECore::Tests
