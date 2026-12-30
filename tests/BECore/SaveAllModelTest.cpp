// The model of the toolbar's Save button and what `file.saveAll` does, over documents the test reports itself. The causes of a read are the model's commands and the
// scene history; only the case of a key has an ImGui context.

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Widgets/EditorLayout/SaveAllModel.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr int kSettleUpdates = 10;  // past the delay between a cause and the read

        class SaveToasts : public SubscriptionHolder {
        public:
            SaveToasts() {
                Subscribe<EditorToastEvent, &SaveToasts::OnToast>(this);
            }

            Vector<String> texts;

        private:
            void OnToast(const EditorToastEvent& event) {
                texts.push_back(event.text);
            }
        };

        EditorDocumentState UnsavedFile(StringView path) {
            EditorDocumentState state = MakeDocumentRow(EditorDocumentKind::Config, path, true);
            state.path = String{path};
            return state;
        }

        bool Contains(const String& text, StringView part) {
            return StringView(text.c_str(), text.size()).find(part) != StringView::npos;
        }

    }  // namespace

    class SaveAllModelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetSceneEditHistory().Clear();
            _documents = CoreManager::GetEditorDocuments().Add(
                [this](Vector<EditorDocumentState>& out) {
                    ++_reads;
                    out.insert(out.end(), _rows.begin(), _rows.end());
                },
                [](StringView) {});
            _model = New<SaveAllModel>();
            Settle();
        }

        void TearDown() override {
            _model.Reset();
            _documents.Reset();
            CoreManager::GetSceneEditHistory().Clear();
        }

        void Settle() {
            for (int i = 0; i < kSettleUpdates; ++i) {
                _model->Update();
            }
        }

        /// The view after a command of the editor, which may have made or saved an edit
        const SaveAllView& AfterACommand() {
            _model->RunCommand("some.command", {});
            Settle();
            return _model->GetView();
        }

        Vector<EditorDocumentState> _rows;
        int _reads = 0;
        EditorDocumentsHandle _documents;
        IntrusivePtr<SaveAllModel> _model;
    };

    TEST_F(SaveAllModelTest, TheButtonCountsTheFilesItWritesAndNamesThem) {
        const SaveAllView& view = _model->GetView();
        EXPECT_EQ(view.label, "Saved");
        EXPECT_EQ(view.tooltip, "All saved");
        EXPECT_FALSE(view.canSave);

        _rows.push_back(UnsavedFile("config/A.xml"));
        AfterACommand();
        EXPECT_EQ(view.label, "Save");
        EXPECT_EQ(view.tooltip, "Save config/A.xml");
        EXPECT_TRUE(view.canSave);

        _rows.push_back(UnsavedFile("config/B.xml"));
        AfterACommand();
        EXPECT_EQ(view.label, "Save 2");
        EXPECT_TRUE(Contains(view.tooltip, "config/A.xml") && Contains(view.tooltip, "config/B.xml")) << view.tooltip.c_str();
    }

    TEST_F(SaveAllModelTest, WithOnlyWhatItCannotSaveTheButtonIsOffAndSaysWhy) {
        _rows.push_back(UnsavedFile("config/SceneConfig.xml"));
        _rows.back().blocked = true;
        const EditorDocumentsHandle noSaver = CoreManager::GetEditorDocuments().Add([](Vector<EditorDocumentState>& out) { out.push_back(UnsavedFile("assets/Lost.xml")); });

        const SaveAllView& view = AfterACommand();

        EXPECT_EQ(view.label, "Save");
        EXPECT_FALSE(view.canSave);
        EXPECT_TRUE(Contains(view.tooltip, "Stop the app first")) << view.tooltip.c_str();
        EXPECT_TRUE(Contains(view.tooltip, "config/SceneConfig.xml") && Contains(view.tooltip, "assets/Lost.xml")) << view.tooltip.c_str();
    }

    TEST_F(SaveAllModelTest, ALeftSceneIsNamedAndToBeOpenedNotStopped) {
        EditorDocumentState scene = MakeDocumentRow(EditorDocumentKind::Scene, "Main", true);
        scene.path = String{"config/SceneConfig.xml"};
        scene.blocked = true;
        _rows.push_back(scene);
        const SaveToasts toasts;

        const SaveAllView& view = AfterACommand();
        SaveAllDocuments(CoreManager::GetEditorDocuments());

        ASSERT_EQ(toasts.texts.size(), 1u);
        for (const String* text : {&view.tooltip, &toasts.texts.front()}) {
            EXPECT_TRUE(Contains(*text, "Main") && Contains(*text, "Open the scene to save it")) << text->c_str();
            EXPECT_FALSE(Contains(*text, "Stop the app first")) << text->c_str();
        }
    }

    TEST_F(SaveAllModelTest, TheDocumentsAreReadOnlyAfterACause) {
        const int readsBefore = _reads;
        Settle();
        EXPECT_EQ(_reads, readsBefore);

        CoreManager::GetSceneEditHistory().MarkChangedOutside();
        Settle();
        EXPECT_GT(_reads, readsBefore);
    }

    TEST_F(SaveAllModelTest, AValueLeftWithTabIsRead) {
        ImGuiContext* context = ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(640.0f, 480.0f);
        io.IniFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        _rows.push_back(UnsavedFile("config/A.xml"));

        io.AddKeyEvent(ImGuiKey_Tab, true);
        ImGui::NewFrame();
        Settle();
        ImGui::EndFrame();

        EXPECT_EQ(_model->GetView().label, "Save");
        ImGui::DestroyContext(context);
    }

    TEST_F(SaveAllModelTest, ASteadyUpdateAllocatesNothing) {
        _rows.push_back(UnsavedFile("config/A.xml"));
        AfterACommand();
        ExpectNoAllocations([this] { _model->Update(); });
    }

    TEST_F(SaveAllModelTest, SaveAllWritesWhatItCanAndAToastNamesWhatStays) {
        EditorDocuments documents;
        Vector<String> saved;
        bool dirty = true;
        const EditorDocumentsHandle written = documents.Add(
            [&dirty](Vector<EditorDocumentState>& out) {
                out.push_back(UnsavedFile("config/Written.xml"));
                out.back().dirty = dirty;
            },
            [&saved, &dirty](StringView id) {
                saved.emplace_back(id);
                dirty = false;
            });
        const SaveToasts toasts;

        SaveAllDocuments(documents);
        EXPECT_EQ(saved.size(), 1u);
        EXPECT_TRUE(toasts.texts.empty());

        const EditorDocumentsHandle noSaver = documents.Add([](Vector<EditorDocumentState>& out) {
            out.push_back(UnsavedFile("assets/Lost.xml"));
            out.push_back(UnsavedFile("config/SceneConfig.xml"));
        });
        const EditorDocumentsHandle stopped = documents.Add(
            [](Vector<EditorDocumentState>& out) {
                out.push_back(UnsavedFile("config/nodes/Hud.xml"));
                out.back().blocked = true;
            },
            [](StringView) {});
        SaveAllDocuments(documents);

        ASSERT_EQ(toasts.texts.size(), 1u);
        const String& text = toasts.texts.front();
        EXPECT_TRUE(Contains(text, "assets/Lost.xml") && Contains(text, "config/nodes/Hud.xml") && Contains(text, "Stop the app first")) << text.c_str();
        EXPECT_FALSE(Contains(text, "Written")) << text.c_str();
    }

    TEST_F(SaveAllModelTest, AToastNamesADocumentWhoseEditsTheSaveDroppedThoughNothingStaysUnsaved) {
        EditorDocuments documents;
        bool dirty = true;
        const EditorDocumentsHandle dropped = documents.Add(
            [&dirty](Vector<EditorDocumentState>& out) {
                out.push_back(UnsavedFile("config/Dropped.xml"));
                out.back().dirty = dirty;
            },
            [&documents, &dirty](StringView id) {
                dirty = false;
                documents.ReportLost(id);
            });
        const SaveToasts toasts;

        SaveAllDocuments(documents);

        ASSERT_EQ(toasts.texts.size(), 1u);
        EXPECT_TRUE(Contains(toasts.texts.front(), "config/Dropped.xml")) << toasts.texts.front().c_str();

        SaveAllDocuments(documents);
        EXPECT_EQ(toasts.texts.size(), 1u) << "the next save has lost nothing";
    }

}  // namespace BECore::Tests
