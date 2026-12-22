#include <BECore/Cook/ContentCook.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommandAccess.h>
#include <Widgets/EditorLayout/PanelAccess.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A panel with the config name and the open command of a real one, and nothing else
        class FakePanel final : public IPanelControl {
        public:
            FakePanel(StringView id, StringView openCommand) : _id(id), _openCommand(openCommand) {}

            const String& GetPanelId() const override {
                return _id;
            }
            const String& GetPanelTitle() const override {
                return _id;
            }
            PanelWindowKind GetWindowKind() const override {
                return PanelWindowKind::Docked;
            }
            bool IsPanelOpen() const override {
                return true;
            }
            const String& GetOpenCommand() const override {
                return _openCommand;
            }
            Span<const String> GetPanelCommands() const override {
                return {};
            }
            const PanelAsset* GetPanelAsset() const override {
                return nullptr;
            }
            const PanelDataSources& GetPanelSources() const override {
                return _sources;
            }

        private:
            String _id;
            String _openCommand;
            PanelDataSources _sources;
        };

        bool Mentions(Optional<StringView> reason, StringView word) {
            return reason.has_value() && reason->find(word) != StringView::npos;
        }

        Path PanelFolder() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
        }

        String ShippedAsset(StringView panel) {
            return ReadFile(PanelFolder() / Format("{}.xml", panel));
        }

    }  // namespace

    TEST(PanelAccessTest, TheChatWindowsAreRefused) {
        EXPECT_TRUE(Mentions(FindPanelRefusal(FakePanel("NewChatPanel", "terminal.newChat")), "program"));
        EXPECT_TRUE(FindPanelRefusal(FakePanel("TerminalChatPanel", "")).has_value()) << "a chat window has no open command: its name finds it";
    }

    TEST(PanelAccessTest, ThePanelsShortOfTheBorderAreOpen) {
        EXPECT_FALSE(FindPanelRefusal(FakePanel("McpConnectPanel", "view.mcpConnect")).has_value());
        EXPECT_FALSE(FindPanelRefusal(FakePanel("AttachPanel", "view.attach")).has_value());
        EXPECT_FALSE(FindPanelRefusal(FakePanel("EditorDialogsPanel", "")).has_value());
    }

    TEST(PanelAccessTest, ThePreferencesFieldThatNamesAProgramIsRefusedAndTheRestIsNot) {
        const FakePanel preferences("PreferencesPanel", "view.preferences");
        EXPECT_FALSE(FindPanelRefusal(preferences).has_value());
        EXPECT_TRUE(Mentions(FindBindingRefusal("PreferencesPanel", "prefs.externalEditor"), "program"));
        EXPECT_FALSE(FindBindingRefusal("PreferencesPanel", "prefs.autostartMcp").has_value());
        EXPECT_FALSE(FindBindingRefusal("PreferencesPanel", "prefs.fontScale").has_value());
        EXPECT_FALSE(FindBindingRefusal("OtherPanel", "prefs.externalEditor").has_value()) << "an entry is per panel";
    }

    TEST(PanelAccessTest, APaidProviderIsRefusedAndAPathFieldIsNot) {
        EXPECT_TRUE(Mentions(FindBindingRefusal("GeneratePanel", "art.preset.providerIndex"), "price"));
        EXPECT_FALSE(FindBindingRefusal("ExportPanel", "export.outputDirectory").has_value());
        EXPECT_FALSE(FindBindingRefusal("ProfilerPanel", "profiler.tracePath").has_value());
        EXPECT_FALSE(FindBindingRefusal("GeneratePanel", "art.ref.typedPath").has_value());
        EXPECT_FALSE(FindBindingRefusal("GeneratePanel", "art.presetRef.image").has_value());
    }

    TEST(PanelAccessTest, TheInspectorBarsNameFieldIsRefusedBecauseItEditsTheSceneOutsideAGroup) {
        EXPECT_TRUE(Mentions(FindBindingRefusal("SceneInspectorPanel", "scene.name"), "scene tools"));
        EXPECT_FALSE(FindBindingRefusal("SceneEditorToolbarPanel", "scene.name").has_value());
    }

    TEST(PanelAccessTest, TheInspectorBarsLayerFieldIsRefusedBecauseItEditsTheSceneOutsideAGroup) {
        EXPECT_TRUE(Mentions(FindBindingRefusal("SceneInspectorPanel", "scene.layer"), "scene tools"));
        EXPECT_FALSE(FindBindingRefusal("SceneInspectorPanel", "scene.nameReadOnly").has_value());
    }

    TEST(PanelAccessTest, TheNewAppPanelIsRefused) {
        EXPECT_TRUE(FindPanelRefusal(FakePanel("NewAppPanel", "")).has_value()) << "found by its name too";
    }

    TEST(PanelAccessTest, APanelUnderADeniedCommandIsRefusedByDerivationAndOthersAreNot) {
        EXPECT_TRUE(FindPanelRefusal(FakePanel("FuturePanel", "project.future")).has_value());
        EXPECT_TRUE(FindPanelRefusal(FakePanel("FuturePanel", "terminal.future")).has_value());
        EXPECT_FALSE(FindPanelRefusal(FakePanel("FuturePanel", "view.future")).has_value());
        EXPECT_FALSE(FindPanelRefusal(FakePanel("StringTablePanel", "view.stringTable")).has_value());
        EXPECT_FALSE(FindPanelRefusal(FakePanel("Bar", "")).has_value());
    }

    TEST(PanelAccessTest, EveryEntryOfTheTablesNamesAShippedAssetAndABindingItHas) {
        for (const PanelDenial& denial : GetPanelDenials()) {
            EXPECT_FALSE(denial.reason.empty()) << String(denial.panel).c_str();
            EXPECT_TRUE(LoadPanelAsset(ShippedAsset(denial.panel)).asset) << String(denial.panel).c_str();
        }
        for (const BindingDenial& denial : GetBindingDenials()) {
            EXPECT_FALSE(denial.reason.empty()) << String(denial.bind).c_str();
            const String text = ShippedAsset(denial.panel);
            const String attribute = Format("bind=\"{}\"", denial.bind);
            EXPECT_NE(text.find(attribute.c_str()), String::npos) << String(denial.panel).c_str() << ": " << String(denial.bind).c_str();
        }
    }

}  // namespace BECore::Tests
