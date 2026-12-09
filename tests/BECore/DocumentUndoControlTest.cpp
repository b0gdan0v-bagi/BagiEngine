// `undo`, `redo` and `history` of an open document (the param `document`), and the author `doc_set` gives the step it records. The documents are fakes with
// a history of their own; each real kind has its own case next to its `doc_*` tests (`DocumentControl*Test.cpp`, `ConfigDocumentControlTest.cpp`,
// `SpriteLibraryDocumentTest.cpp`), and the scene's own path is in `SceneControlUndoTest.cpp`.

#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Fuzz/FuzzProbeAccess.h>
#include <Fuzz/MemoryDocuments.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using Fuzz::MemoryDocument;
        using Fuzz::MemoryDocumentSource;

        constexpr StringView kApp = R"("document":"config:App")";

        class DocumentUndoControlTest : public ::testing::Test {
        protected:
            void SetUp() override {
                RegisterDocumentControl(_service, _documents, _panels, [this] { return _editorRuns; });
                RegisterSceneUndoControl(_service, [] { return nullptr; }, _history, {&_documents, &_panels, [this] { return _editorRuns; }});
                _configHandle = _documents.Add(_configs);
                _app = &_configs.Add("App", Fuzz::MakeProbeRef(_state));
                _app->opened = true;
                _client = _service.OpenLocalClient("tool");
            }

            ControlReply CallAs(const IntrusivePtr<ControlClient>& client, StringView method, StringView params = {}) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, client);
                _service.Drain();
                return reply;
            }

            ControlReply Call(StringView method, StringView params = {}) {
                return CallAs(_client, method, params);
            }

            /// Writes `i32` of the document `config:App` as the client of the fixture, which is one step when the value changes
            void Write(int value, const IntrusivePtr<ControlClient>& client = {}) {
                const ControlReply reply = CallAs(client ? client : _client, "doc_set", Format(R"({{{},"path":"i32","value":{}}})", kApp, value));
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            }

            /// A step as the editor's own panel records one: it changes something and names no author
            void PushByHand() {
                EditStep step;
                step.label = "by hand";
                step.commands.push_back(MakeUnique<Fuzz::MemoryEdit>("i32", PropertyValue(int64_t{1}), PropertyValue(int64_t{2})));
                _app->history.Push(std::move(step));
            }

            /// The params of a call about `config:App`, with the member @p extra when it is not empty
            static String AppParams(StringView extra = {}) {
                return extra.empty() ? Format("{{{}}}", kApp) : Format("{{{},{}}}", kApp, extra);
            }

            Fuzz::ProbeState _state = Fuzz::MakeFilledProbe();
            const int32_t _initial = _state.i32;
            bool _editorRuns = true;
            MemoryDocumentSource _configs{EditorDocumentKind::Config};
            MemoryDocument* _app = nullptr;
            // After the sources: a handle ends before its source
            ContentDocuments _documents;
            ContentDocumentsHandle _configHandle;
            EditorDocuments _panels;
            SceneEditHistory _history;
            ControlService _service;
            IntrusivePtr<ControlClient> _client;
        };

    }  // namespace

    TEST_F(DocumentUndoControlTest, UndoTakesBackAWriteOfTheDocumentAndRedoMakesItAgain) {
        Write(7);
        ASSERT_EQ(_state.i32, 7);

        const ControlReply undone = Call("undo", AppParams());

        EXPECT_EQ(undone.Result().Raw(), R"({"applied":1,"canRedo":true,"canUndo":false,"count":1,"dirty":false,"document":"config:App","dropped":false,"position":0})");
        EXPECT_EQ(_state.i32, _initial);
        const ControlReply redone = Call("redo", AppParams());
        EXPECT_EQ(redone.Result().Raw(), R"({"applied":1,"canRedo":false,"canUndo":true,"count":1,"dirty":true,"document":"config:App","dropped":false,"position":1})");
        EXPECT_EQ(_state.i32, 7);
    }

    TEST_F(DocumentUndoControlTest, StepsMoveTheHistoryByThatManyAndNothingToDoIsNoError) {
        Write(1);
        Write(2);
        Write(3);

        EXPECT_EQ(IntOf(Call("undo", AppParams(R"("steps":2)")).Result(), "applied"), Optional<int64_t>(2));
        EXPECT_EQ(_state.i32, 1);
        const ControlReply more = Call("undo", AppParams(R"("steps":256)"));
        EXPECT_EQ(IntOf(more.Result(), "applied"), Optional<int64_t>(1)) << "only what is there";
        EXPECT_EQ(_state.i32, _initial);
        const ControlReply none = Call("undo", AppParams());
        ASSERT_TRUE(none.IsOk());
        EXPECT_EQ(IntOf(none.Result(), "applied"), Optional<int64_t>(0));
        EXPECT_EQ(BoolOf(none.Result(), "canUndo"), false);
        EXPECT_EQ(IntOf(Call("redo", AppParams(R"("steps":9)")).Result(), "applied"), Optional<int64_t>(3));
        EXPECT_EQ(_state.i32, 3);
        EXPECT_EQ(IntOf(Call("redo", AppParams()).Result(), "applied"), Optional<int64_t>(0));
    }

    TEST_F(DocumentUndoControlTest, ARefusedCallMovesNothing) {
        Write(1);

        for (const StringView method : {"undo", "redo"}) {
            for (const StringView steps : {R"("steps":0)", R"("steps":257)", R"("steps":"1")", R"("steps":1.5)"}) {
                EXPECT_EQ(Call(method, AppParams(steps)).ErrorCode(), "invalid_params") << method.data() << " " << steps.data();
            }
        }
        for (const StringView limit : {R"("limit":0)", R"("limit":257)", R"("limit":"3")"}) {
            EXPECT_EQ(Call("history", AppParams(limit)).ErrorCode(), "invalid_params") << limit.data();
        }
        EXPECT_EQ(_app->history.GetPosition(), 1u);
        EXPECT_EQ(_state.i32, 1);
    }

    TEST_F(DocumentUndoControlTest, ADocumentThatIsNoStringIsInvalid) {
        for (const StringView method : {"undo", "redo", "history"}) {
            for (const StringView document : {"5", "true", "null", "[]", "{}"}) {
                EXPECT_EQ(Call(method, Format(R"({{"document":{}}})", document)).ErrorCode(), "invalid_params") << method.data() << " " << document.data();
            }
        }
    }

    TEST_F(DocumentUndoControlTest, ADocumentThatCannotBeReachedIsRefusedWithTheCodeOfTheDocMethods) {
        const EditorDocumentsHandle panelHandle = _panels.Add([](Vector<EditorDocumentState>& out) {
            out.push_back({.id = "library:Sprites", .kind = EditorDocumentKind::Library, .name = "Sprites", .path = "config/TextureLibrary.xml", .file = "/panel/TextureLibrary.xml"});
        });
        _configs.Add("Closed", Fuzz::MakeProbeRef(_state));

        for (const StringView method : {"undo", "redo", "history"}) {
            EXPECT_EQ(Call(method, R"({"document":"config:Nowhere"})").ErrorCode(), "unknown_document") << method.data();
            EXPECT_EQ(Call(method, R"({"document":"config:Closed"})").ErrorCode(), "unknown_document") << method.data() << ": a closed one";
            EXPECT_EQ(Call(method, R"({"document":"nonsense"})").ErrorCode(), "unknown_document") << method.data();
            EXPECT_EQ(Call(method, R"({"document":"library:Sprites"})").ErrorCode(), "unsupported_kind") << method.data();
        }
        _app->keepsHistory = false;
        for (const StringView method : {"undo", "redo", "history"}) {
            const ControlReply reply = Call(method, AppParams());
            EXPECT_EQ(reply.ErrorCode(), "not_editable") << method.data();
            EXPECT_NE(reply.ErrorMessage().find("history"), String::npos);
        }
        _editorRuns = false;
        for (const StringView method : {"undo", "redo", "history"}) {
            EXPECT_EQ(Call(method, AppParams()).ErrorCode(), "not_editor") << method.data();
        }
    }

    TEST_F(DocumentUndoControlTest, WithNoDocumentsAtAllTheIdIsUnknown) {
        ControlService bare;
        SceneEditHistory history;
        RegisterSceneUndoControl(bare, [] { return nullptr; }, history);

        EXPECT_EQ(CallControlText(bare, 1, "undo", AppParams()).ErrorCode(), "not_editor");
        RegisterSceneUndoControl(bare, [] { return nullptr; }, history, {&_documents, nullptr, [] { return true; }});
        EXPECT_EQ(CallControlText(bare, 1, "history", AppParams()).ErrorCode(), "unknown_document");
    }

    TEST_F(DocumentUndoControlTest, HistoryListsTheNewestStepsOldestFirstWithTheirAuthors) {
        const IntrusivePtr<ControlClient> unnamed = _service.OpenLocalClient("");
        Write(1);
        Write(2, unnamed);
        // What the editor's own panel does: no call runs, and no author is set
        PushByHand();
        _app->info.dirty = true;

        const ControlReply reply = Call("history", AppParams());

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(reply.Result().Raw(), Format(R"({{"canRedo":false,"canUndo":true,"count":3,"dirty":true,"document":"config:App","position":3,"saved":0,"steps":[)"
                                               R"({{"applied":true,"author":"tool","index":0,"label":"i32"}},)"
                                               R"({{"applied":true,"author":"client {}","index":1,"label":"i32"}},)"
                                               R"({{"applied":true,"author":"editor","index":2,"label":"by hand"}}],"truncated":false}})",
                                               unnamed->GetId()));
    }

    TEST_F(DocumentUndoControlTest, TheLimitKeepsTheNewestStepsAndTheAppliedFlagFollowsThePosition) {
        for (int value = 1; value <= 5; ++value) {
            Write(value);
        }
        ASSERT_TRUE(Call("undo", AppParams(R"("steps":2)")).IsOk());

        const ControlReply reply = Call("history", AppParams(R"("limit":3)"));

        EXPECT_EQ(BoolOf(reply.Result(), "truncated"), true);
        EXPECT_EQ(IntOf(reply.Result(), "count"), Optional<int64_t>(5));
        EXPECT_EQ(IntOf(reply.Result(), "position"), Optional<int64_t>(3));
        Vector<int64_t> indexes;
        Vector<bool> applied;
        for (const JsonView item : MemberOf(reply.Result(), "steps").Items()) {
            indexes.push_back(IntOf(item, "index").value_or(-1));
            applied.push_back(BoolOf(item, "applied").value_or(false));
        }
        EXPECT_EQ(indexes, (Vector<int64_t>{2, 3, 4}));
        EXPECT_EQ(applied, (Vector<bool>{true, false, false}));
        const ControlReply all = Call("history", AppParams());
        EXPECT_EQ(BoolOf(all.Result(), "truncated"), false);
    }

    TEST_F(DocumentUndoControlTest, TheSavedPointFollowsTheSaveAndDirtyFollowsTheDistanceFromIt) {
        Write(1);
        ASSERT_TRUE(Call("doc_save", AppParams()).IsOk());
        Write(2);

        const ControlReply dirty = Call("history", AppParams());
        EXPECT_EQ(IntOf(dirty.Result(), "saved"), Optional<int64_t>(1));
        EXPECT_EQ(BoolOf(dirty.Result(), "dirty"), true);
        const ControlReply undone = Call("undo", AppParams());
        EXPECT_EQ(BoolOf(undone.Result(), "dirty"), false) << "back at the saved point";
        EXPECT_EQ(IntOf(Call("undo", AppParams()).Result(), "position"), Optional<int64_t>(0));
        EXPECT_EQ(BoolOf(Call("history", AppParams()).Result(), "dirty"), true);
    }

    TEST_F(DocumentUndoControlTest, AStepTheDocumentCannotApplyAnymoreIsDropped) {
        Write(1);
        _app->refuseSteps = true;

        const ControlReply reply = Call("undo", AppParams());

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(reply.Result(), "dropped"), true);
        EXPECT_EQ(IntOf(reply.Result(), "applied"), Optional<int64_t>(1));
        EXPECT_EQ(IntOf(reply.Result(), "count"), Optional<int64_t>(0));
        EXPECT_EQ(_state.i32, 1) << "a dropped step changed nothing";
    }

    TEST_F(DocumentUndoControlTest, HistoryIsQuietInTheJournalWhileUndoAndRedoAreNot) {
        Write(1);
        const size_t entries = _service.Activity().Size();
        const uint64_t version = _app->history.Version();

        ASSERT_TRUE(Call("history", AppParams()).IsOk());
        EXPECT_EQ(_service.Activity().Size(), entries);
        EXPECT_EQ(_app->history.Version(), version);

        ASSERT_TRUE(Call("undo", AppParams()).IsOk());
        ASSERT_TRUE(Call("redo", AppParams()).IsOk());
        ASSERT_EQ(_service.Activity().Size(), entries + 2);
        EXPECT_EQ(_service.Activity().At(entries).method, "undo");
    }

    TEST_F(DocumentUndoControlTest, ADocSetGivesTheStepTheNameOfItsClient) {
        const IntrusivePtr<ControlClient> other = _service.OpenLocalClient("other");
        const IntrusivePtr<ControlClient> unnamed = _service.OpenLocalClient("");
        Write(1);
        Write(2, other);
        Write(3, unnamed);
        _service.RenameClient(*_client, "renamed");
        Write(4);

        EXPECT_EQ(_app->history.GetStep(0).author, "tool");
        EXPECT_EQ(_app->history.GetStep(1).author, "other");
        EXPECT_EQ(_app->history.GetStep(2).author, Format("client {}", unnamed->GetId()));
        EXPECT_EQ(_app->history.GetStep(3).author, "renamed");
    }

    TEST_F(DocumentUndoControlTest, ADocSetThatChangesNothingNamesNoStep) {
        PushByHand();
        ASSERT_TRUE(CallAs(_client, "doc_set", Format(R"({{{},"path":"i32","value":{}}})", kApp, _initial)).IsOk());

        EXPECT_EQ(_app->history.GetStepCount(), 1u);
        EXPECT_TRUE(_app->history.GetStep(0).author.empty()) << "a step of the editor's own is not the client's";
    }

    TEST_F(DocumentUndoControlTest, ADocSetOfADocumentThatKeepsNoHistoryIsUnchanged) {
        _app->keepsHistory = false;

        EXPECT_TRUE(CallAs(_client, "doc_set", Format(R"({{{},"path":"i32","value":5}})", kApp)).IsOk());
        EXPECT_EQ(_state.i32, 5);
        EXPECT_EQ(_app->history.GetStepCount(), 0u);
    }

}  // namespace BECore::Tests
