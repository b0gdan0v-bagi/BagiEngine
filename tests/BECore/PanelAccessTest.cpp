#include <BECore/Cook/ContentCook.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <BECore/Widgets/PanelAssets/PanelControlSurface.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommandAccess.h>
#include <Widgets/EditorLayout/PanelAccess.h>
#include <cctype>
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

    TEST(PanelAccessTest, TheAgentChatPanelIsRefusedWholeAndTheReasonNamesTokens) {
        const FakePanel chat("AgentChatPanel", "view.agentChat");
        EXPECT_TRUE(Mentions(FindPanelRefusal(chat), "tokens"));
        // Its field is the text the person sends to an agent: an agent never writes it, whichever way the panel is found
        const FakePanel byNameOnly("AgentChatPanel", "");
        EXPECT_TRUE(FindPanelRefusal(byNameOnly).has_value());
    }

    TEST(PanelAccessTest, TheTerminalPanelIsRefused) {
        EXPECT_TRUE(Mentions(FindPanelRefusal(FakePanel("TerminalPanel", "view.terminal")), "shell"));
        EXPECT_TRUE(FindPanelRefusal(FakePanel("TerminalPanel", "")).has_value()) << "by its name too";
    }

    TEST(PanelAccessTest, ShortcutsAreRefusedAsRowsAndThePreferencesPanelOffersNoControlForThem) {
        for (const StringView id : {"preferences.rebind", "preferences.clear", "preferences.reset", "preferences.resetAll", "preferences.swap", "preferences.cancelRebind"}) {
            EXPECT_TRUE(FindAgentRefusal(id).has_value()) << String(id).c_str();
        }
        const PanelLoadResult loaded = LoadPanelAsset(ShippedAsset("PreferencesPanel"));
        ASSERT_TRUE(loaded.asset);
        for (const PanelControlInfo& info : CollectPanelControls(*loaded.asset)) {
            if (info.kind == PanelControlKind::Readout || info.kind == PanelControlKind::Table || info.kind == PanelControlKind::State) {
                continue;
            }
            String lower = info.bindText;
            for (char& c : lower) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            for (const StringView word : {"hotkey", "rebind", "chord", "shortcut", "conflict"}) {
                EXPECT_EQ(StringView(lower).find(word), StringView::npos) << "a control of the Preferences panel binds a shortcut field: " << info.bindText.c_str();
            }
        }
    }

    TEST(PanelAccessTest, ThePreferencesFieldsThatStartAProgramOrTheServerAreRefusedAndTheRestIsNot) {
        const FakePanel preferences("PreferencesPanel", "view.preferences");
        EXPECT_FALSE(FindPanelRefusal(preferences).has_value());
        EXPECT_TRUE(Mentions(FindBindingRefusal("PreferencesPanel", "prefs.externalEditor"), "program"));
        EXPECT_TRUE(Mentions(FindBindingRefusal("PreferencesPanel", "prefs.autostartMcp"), "MCP server"));
        EXPECT_FALSE(FindBindingRefusal("PreferencesPanel", "prefs.fontScale").has_value());
        EXPECT_FALSE(FindBindingRefusal("PreferencesPanel", "prefs.layout").has_value());
        EXPECT_FALSE(FindBindingRefusal("OtherPanel", "prefs.externalEditor").has_value()) << "an entry is per panel";
    }

    TEST(PanelAccessTest, TheFieldsThatNameAFileOrPickAPaidProviderAreRefused) {
        EXPECT_TRUE(FindBindingRefusal("ExportPanel", "export.outputDirectory").has_value());
        EXPECT_TRUE(FindBindingRefusal("ProfilerPanel", "profiler.tracePath").has_value());
        EXPECT_TRUE(FindBindingRefusal("GeneratePanel", "art.ref.typedPath").has_value());
        EXPECT_TRUE(FindBindingRefusal("GeneratePanel", "art.presetRef.image").has_value());
        EXPECT_TRUE(Mentions(FindBindingRefusal("GeneratePanel", "art.preset.providerIndex"), "price"));
        EXPECT_FALSE(FindBindingRefusal("GeneratePanel", "art.run.subject").has_value());
        EXPECT_FALSE(FindBindingRefusal("ExportPanel", "export.platform").has_value());
    }

    TEST(PanelAccessTest, TheInspectorBarsNameFieldIsRefusedBecauseItEditsTheSceneOutsideAGroup) {
        EXPECT_TRUE(Mentions(FindBindingRefusal("SceneInspectorPanel", "scene.name"), "scene tools"));
        EXPECT_FALSE(FindBindingRefusal("SceneEditorToolbarPanel", "scene.name").has_value());
    }

    TEST(PanelAccessTest, TheInspectorBarsLayerFieldIsRefusedBecauseItEditsTheSceneOutsideAGroup) {
        EXPECT_TRUE(Mentions(FindBindingRefusal("SceneInspectorPanel", "scene.layer"), "scene tools"));
        EXPECT_FALSE(FindBindingRefusal("SceneInspectorPanel", "scene.nameReadOnly").has_value());
    }

    TEST(PanelAccessTest, TheAttachPanelIsRefusedByNameWhileItsOpenRowStaysAllowed) {
        EXPECT_FALSE(FindAgentRefusal("view.attach").has_value());
        EXPECT_TRUE(FindPanelRefusal(FakePanel("AttachPanel", "view.attach")).has_value());
        EXPECT_TRUE(FindAgentRefusal("remote.attach").has_value());
        EXPECT_TRUE(FindAgentRefusal("remote.detach").has_value());
    }

    TEST(PanelAccessTest, TheNewGamePanelAndTheLayoutDialogsAreRefused) {
        EXPECT_TRUE(FindPanelRefusal(FakePanel("NewGamePanel", "project.new")).has_value());
        EXPECT_TRUE(FindPanelRefusal(FakePanel("EditorDialogsPanel", "")).has_value()) << "a host of dialogs has no open command: only its name finds it";
    }

    TEST(PanelAccessTest, APanelUnderADeniedCommandIsRefusedByDerivationAndOthersAreNot) {
        EXPECT_TRUE(FindPanelRefusal(FakePanel("FuturePanel", "agentChat.future")).has_value());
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
