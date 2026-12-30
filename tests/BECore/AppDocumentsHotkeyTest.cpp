#include <BECore/TestAppDocument.h>
#include <Common/EditorCommandRecorder.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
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

        class AppDocumentsHotkeyTest : public ::testing::Test, public ImGuiHarness {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                StartImGui({.displaySize = kDisplaySize, .fonts = ImGuiHarnessFonts::None, .itemIndex = false});
                ImGui::GetIO().ConfigMacOSXBehaviors = false;  // ImGuiMod_Ctrl of a key event stays Ctrl on every platform
            }

            void TearDown() override {
                StopImGui();
                AppDocuments::DestroyInstance();
            }

            void OnDraw() override {
                ImGui::Begin("Window");
                DispatchEditorHotkeys(_hotkeys);
                ImGui::End();
            }

            void PressSave() {
                for (const bool down : {true, false}) {
                    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, down);
                    ImGui::GetIO().AddKeyEvent(ImGuiKey_S, down);
                    Settle();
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
        EditorCommandRecorder commands;
        Settle();

        PressSave();
        EXPECT_EQ(commands.Ids(), Vector<PoolString>{EditorCommandIds::kDocumentSave});

        commands.recorded.clear();
        EditorUndoRegistry::GetInstance().FocusScene();
        PressSave();
        EXPECT_EQ(commands.Ids(), Vector<PoolString>{EditorCommandIds::kSceneSave});
    }

}  // namespace BECore::Tests
