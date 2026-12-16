#include <BECore/AssetFakePanel.h>
#include <BECore/Control/ControlService.h>
#include <BECore/EditorLongRowProbe.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/ScopedEditorHost.h>
#include <Common/ControlTestSupport.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Generated/EditorLongRowProbe.gen.hpp>
#include <Widgets/EditorLayout/EditorCommandAccess.h>
#include <Widgets/EditorLayout/EditorCommandControl.h>
#include <Widgets/PanelAssets/PanelControl.h>
#include <Widgets/PanelAssets/PanelRootControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kExportAsset = R"(<PanelAsset id="Export" title="Export" open="true">
  <sources><source name="export" model="Probe"/></sources>
  <elements>
    <element type="PanelButton" id="start" text="Export" command="export.start"/>
    <element type="PanelButton" id="cancel" text="Cancel" command="export.cancel" enableWhen="export.canCancel"/>
    <element type="PanelText" id="status" bind="export.status"/>
    <element type="PanelText" id="counts" bind="export.countsText"/>
  </elements>
</PanelAsset>)";

        Path ConfigPanels() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
        }

        /// The panel of a long row's watch, by the shipped asset of its owner
        StringView OwnerPanelOf(StringView rowId) {
            return rowId.starts_with("export.") ? "ExportPanel" : "GeneratePanel";
        }

        /// Takes the command the way a panel's model does: the probe says "running" once the build is started
        class StartListener : public SubscriptionHolder {
        public:
            explicit StartListener(EditorLongRowProbe& probe) : _probe(probe) {
                Subscribe<EditorCommandEvent, &StartListener::OnCommand>(this);
            }

        private:
            void OnCommand(const EditorCommandEvent& event) {
                if (event.commandId.ToStringView() == "export.start") {
                    _probe.status = "Building";
                    _probe.canCancel = true;
                }
            }

            EditorLongRowProbe& _probe;
        };

        class EditorLongRowTest : public ::testing::Test {
        protected:
            void SetUp() override {
                RegisterEditorCommandControl(service, [] { return GetEditorCommands(); });
            }

            void TearDown() override {
                UnregisterEditorCommandControl(service);
            }

            ControlReply Call(StringView method, StringView params) {
                ControlReply reply;
                service.Post(MakeRequestText(++lastId, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); });
                service.Drain();
                service.EndFrame();
                return reply;
            }

            ControlService service;
            int64_t lastId = 0;
        };

    }  // namespace

    TEST_F(EditorLongRowTest, EveryWatchedBindingIsNamedByTheShippedAssetOfItsPanel) {
        for (const EditorLongRow& row : GetLongCommands()) {
            const StringView panelId = OwnerPanelOf(row.id);
            AssetFakePanel panel(panelId, "", ReadFile(ConfigPanels() / Format("{}.xml", panelId)));
            ASSERT_NE(panel.GetPanelAsset(), nullptr) << String(panelId).c_str();
            const Span<const String> commands = panel.GetPanelCommands();
            EXPECT_TRUE(std::ranges::find(commands, String(row.id)) != commands.end()) << String(row.id).c_str();
            const Vector<PanelControlInfo> named = CollectAgentControls(panel);
            for (const StringView bind : row.watch) {
                const bool found = std::ranges::any_of(named, [bind](const PanelControlInfo& info) { return StringView(info.bindText) == bind; });
                EXPECT_TRUE(found) << String(row.id).c_str() << " watches " << String(bind).c_str() << ", which the asset of " << String(panelId).c_str() << " does not name";
            }
        }
    }

    TEST_F(EditorLongRowTest, ARowIsLongOnlyForTheArgumentsThatStartSomething) {
        EXPECT_NE(FindLongCommand("export.start", {}), nullptr);
        EXPECT_NE(FindLongCommand("artgen.run", "generate"), nullptr);
        EXPECT_EQ(FindLongCommand("artgen.run", "cancel"), nullptr);
        EXPECT_NE(FindLongCommand("artgen.setup", "install"), nullptr);
        EXPECT_NE(FindLongCommand("artgen.setup", "start"), nullptr);
        for (const StringView argument : {"plan", "stop", "cancel", "dismiss"}) {
            EXPECT_EQ(FindLongCommand("artgen.setup", argument), nullptr) << String(argument).c_str();
        }
        EXPECT_EQ(FindLongCommand("game.play", {}), nullptr);
    }

    TEST_F(EditorLongRowTest, ALongRowAnswersStartedWithTheValuesAfterTheFrame) {
        const ScopedEngineTools tools(true);
        EditorLongRowProbe probe;
        AssetFakePanel panel("ExportPanel", "view.export", kExportAsset);
        const PanelSourceHandle source = panel.sources.Register("export", [&probe] { return TypedRef::Of(probe); });
        const PanelControlHandle registered = PanelControlRegistry::GetInstance().Register(panel);
        const StartListener listener(probe);

        const ControlReply reply = Call("editor_command", R"({"id":"export.start"})");
        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(BoolOf(reply.Result(), "ran"), true);
        EXPECT_EQ(BoolOf(reply.Result(), "started"), true);
        EXPECT_EQ(StringOf(MemberOf(reply.Result(), "panel"), "id"), "ExportPanel");
        const JsonView watch = MemberOf(reply.Result(), "watch");
        ASSERT_TRUE(watch.IsValid());
        bool sawStatus = false;
        bool sawCancel = false;
        for (const JsonView entry : watch.Items()) {
            if (StringOf(entry, "bind") == "export.status") {
                sawStatus = true;
                EXPECT_EQ(StringOf(entry, "value"), "Building");
            } else if (StringOf(entry, "bind") == "export.canCancel") {
                sawCancel = true;
                EXPECT_EQ(BoolOf(entry, "value"), true) << "a bool stays a bool";
            }
        }
        EXPECT_TRUE(sawStatus);
        EXPECT_TRUE(sawCancel);
        EXPECT_EQ(watch.Size(), 3u) << "export.countsText is named, export.hasResult is not: only what the asset names is read";
    }

    TEST_F(EditorLongRowTest, AShortRowAnswersNeitherStartedNorWatch) {
        const ControlReply reply = Call("editor_command", R"({"id":"game.play"})");
        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(BoolOf(reply.Result(), "ran"), true);
        EXPECT_FALSE(MemberOf(reply.Result(), "started").IsValid());
        EXPECT_FALSE(MemberOf(reply.Result(), "watch").IsValid());
    }

    TEST_F(EditorLongRowTest, TheInfoOfARowSaysItsWatchOnlyForALongRow) {
        const ControlReply longRow = Call("editor_commands", R"({"id":"export.start"})");
        ASSERT_TRUE(longRow.IsOk()) << longRow.Text().data();
        const JsonView watch = MemberOf(longRow.Result(), "watch");
        ASSERT_TRUE(watch.IsValid());
        EXPECT_EQ(watch.Size(), FindLongCommand("export.start", {})->watch.size());
        EXPECT_TRUE(MemberOf(Call("editor_commands", R"({"id":"artgen.run"})").Result(), "watch").IsValid()) << "long for the argument generate";
        EXPECT_FALSE(MemberOf(Call("editor_commands", R"({"id":"game.play"})").Result(), "watch").IsValid());
    }

}  // namespace BECore::Tests
