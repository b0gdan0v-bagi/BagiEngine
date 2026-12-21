#include <BECore/TestAppDocument.h>
#include <Common/EngineEnvironment.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/EditorLayout/HotkeyDispatch.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{640.0f, 480.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;

        class SavedCommands : public SubscriptionHolder {
        public:
            SavedCommands() {
                Subscribe<EditorCommandEvent, &SavedCommands::OnCommand>(this);
            }

            Vector<PoolString> ids;

        private:
            void OnCommand(const EditorCommandEvent& event) {
                ids.push_back(event.commandId);
            }
        };

        class AppDocumentsHotkeyTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                io.ConfigMacOSXBehaviors = false;  // ImGuiMod_Ctrl of a key event stays Ctrl on every platform
            }

            void TearDown() override {
                ImGui::DestroyContext();
                AppDocuments::DestroyInstance();
            }

            void Frames() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    ImGui::GetIO().DeltaTime = kFrameSeconds;
                    ImGui::NewFrame();
                    ImGui::Begin("Window");
                    DispatchEditorHotkeys(_hotkeys);
                    ImGui::End();
                    ImGui::Render();
                }
            }

            void PressSave() {
                for (const bool down : {true, false}) {
                    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, down);
                    ImGui::GetIO().AddKeyEvent(ImGuiKey_S, down);
                    Frames();
                }
            }

            const HotkeyMap _hotkeys;
        };

    }  // namespace

    TEST_F(AppDocumentsHotkeyTest, TheChordOfSaveSceneSavesTheDocumentThePersonEdits) {
        IntrusivePtr<TestAppDocument> added = New<TestAppDocument>("number"_intern);
        TestAppDocument& document = *added;
        document.files[String("first")] = 1;
        ASSERT_TRUE(AppDocuments::GetInstance().Add(std::move(added)));
        ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen(document, "first").has_value());
        SavedCommands commands;
        Frames();

        PressSave();
        EXPECT_EQ(commands.ids, Vector<PoolString>{EditorCommandIds::kDocumentSave});

        commands.ids.clear();
        EditorUndoRegistry::GetInstance().FocusScene();
        PressSave();
        EXPECT_EQ(commands.ids, Vector<PoolString>{EditorCommandIds::kSceneSave});
    }

}  // namespace BECore::Tests
