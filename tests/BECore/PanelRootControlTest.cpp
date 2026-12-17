#include <BECore/AssetFakePanel.h>
#include <BECore/Control/ControlRoots.h>
#include <BECore/Control/ControlService.h>
#include <BECore/PanelBindingProbe.h>
#include <BECore/PanelRootProbe.h>
#include <BECore/Reflection/TypedRef.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Generated/PanelRootProbe.gen.hpp>
#include <Widgets/PanelAssets/PanelRootControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kPanelId = "RootPanel";
        constexpr StringView kOpener = "view.rootPanel";
        constexpr int32_t kRowCount = 60;
        constexpr size_t kLongText = 300;

        /// A control of each kind, a gated one, a hidden one, a read-out, a table and a state that only a condition names
        constexpr const char* kAsset = R"(<PanelAsset id="Root" title="Root" open="true">
  <sources><source name="p" model="Probe"/></sources>
  <elements>
    <element type="PanelInput" id="title" bind="p.title" text="Title" tooltip="The title" submitCommand="x.go"/>
    <element type="PanelCheckbox" id="flag" bind="p.flag" text="Flag"/>
    <element type="PanelNumber" id="count" bind="p.count" min="0" max="10" text="Count"/>
    <element type="PanelCombo" id="mode" bind="p.mode"/>
    <element type="PanelInput" id="gated" bind="p.inner.path" enableWhen="p.flag"/>
    <element type="PanelSection" id="hiding" visible="p.flag">
      <elements>
        <element type="PanelNumber" id="wide" bind="p.wide"/>
      </elements>
    </element>
    <element type="PanelField" id="ratio" bind="p.ratio" label="Ratio"/>
    <element type="PanelTable" id="rows" source="p.rows">
      <columns>
        <column type="Text" id="path" field="path"/>
        <column type="Text" id="size" field="size"/>
      </columns>
    </element>
    <element type="PanelText" id="note" text="Note" visible="p.inner.done"/>
  </elements>
</PanelAsset>)";

        /// The three bindings of the Preferences panel the table names, and the one it leaves
        constexpr const char* kPrefsAsset = R"(<PanelAsset id="Prefs" title="Prefs" open="true">
  <sources><source name="prefs" model="Probe"/></sources>
  <elements>
    <element type="PanelInput" id="editor" bind="prefs.externalEditor"/>
    <element type="PanelCheckbox" id="mcp" bind="prefs.autostartMcp" text="Autostart"/>
    <element type="PanelNumber" id="font" bind="prefs.fontScale" min="0.5" max="2"/>
  </elements>
</PanelAsset>)";

        constexpr const char* kPlainAsset = R"(<PanelAsset id="Plain" title="Plain" open="true">
  <sources><source name="p" model="Probe"/></sources>
  <elements>
    <element type="PanelInput" id="title" bind="p.title"/>
  </elements>
</PanelAsset>)";

        constexpr const char* kEmptyAsset = R"(<PanelAsset id="Bar" title="Bar" open="true" window="Bar">
  <sources><source name="p" model="Probe"/></sources>
  <elements>
    <element type="PanelButton" id="go" text="Go" command="x.go"/>
  </elements>
</PanelAsset>)";

        class PanelRootControlTest : public ::testing::Test {
        protected:
            void SetUp() override {
                RegisterPanelRootControl(service);
                probe.title = "Files";
                probe.count = 3;
                probe.mode = PanelProbeMode::Busy;
                probe.ratio = 0.5f;
                for (int32_t i = 0; i < kRowCount; ++i) {
                    PanelProbeRow row;
                    row.path = Format("f{}.txt", i);
                    row.size = i;
                    probe.rows.push_back(row);
                }
                probeHandle = panel.sources.Register("p", [this] { return TypedRef::Of(probe); });
                panelHandle = PanelControlRegistry::GetInstance().Register(panel);
            }

            void TearDown() override {
                UnregisterPanelRootControl(service);
            }

            /// Posts a call and ticks frames until it is answered; @p frames gets how many it took
            ControlReply Call(StringView method, StringView params, int* frames = nullptr) {
                ControlReply reply;
                bool answered = false;
                service.Post(MakeRequestText(++lastId, method, params), [&](const String& text) {
                    reply = ControlReply(StringView(text.c_str(), text.size()));
                    answered = true;
                });
                service.Drain();
                int ticks = 0;
                while (!answered && ticks < static_cast<int>(kMaxPanelWaitFrames) + 5) {
                    service.EndFrame();
                    ++ticks;
                }
                if (frames != nullptr) {
                    *frames = ticks;
                }
                return reply;
            }

            ControlReply Read(StringView params = {}, int* frames = nullptr) {
                return Call("editor_panels", params, frames);
            }

            ControlReply Set(StringView bind, StringView valueJson, StringView id = kPanelId) {
                return Call("editor_panel_set", Format(R"({{"id":"{}","bind":"{}","value":{}}})", id, bind, valueJson));
            }

            static JsonView Control(JsonView panelResult, StringView bind) {
                for (const JsonView control : MemberOf(panelResult, "controls").Items()) {
                    if (StringOf(control, "bind") == bind) {
                        return control;
                    }
                }
                return JsonView();
            }

            String Version() {
                return StringOf(Read(Format(R"({{"id":"{}"}})", kPanelId)).Result(), "version");
            }

            ControlService service;
            int64_t lastId = 0;
            PanelProbe probe;
            AssetFakePanel panel{kPanelId, kOpener, kAsset};
            PanelSourceHandle probeHandle;
            PanelControlHandle panelHandle;
        };

        /// A refused panel of the engine's table, over the given asset, registered for one test
        struct DeniedPanel {
            DeniedPanel(StringView id, StringView openCommand, StringView asset) : panel(id, openCommand, asset) {
                handle = PanelControlRegistry::GetInstance().Register(panel);
                sourceHandle = panel.sources.Register("p", [this] { return TypedRef::Of(probe); });
            }

            PanelProbe probe;
            AssetFakePanel panel;
            PanelControlHandle handle;
            PanelSourceHandle sourceHandle;
        };

    }  // namespace

    TEST_F(PanelRootControlTest, TheListHoldsThePanelsAnAgentMayUseAndNoOther) {
        DeniedPanel chat("McpConnectPanel", "view.mcpConnect", kPlainAsset);
        DeniedPanel terminal("NewChatPanel", "terminal.newChat", kPlainAsset);
        DeniedPanel bar("BarPanel", "", kEmptyAsset);
        const ControlReply reply = Read();
        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        const JsonView panels = MemberOf(reply.Result(), "panels");
        ASSERT_EQ(NumberOf(reply.Result(), "total"), 1.0) << "a refused panel and a bar with no field are left out";
        const JsonView first = *panels.Items().begin();
        EXPECT_EQ(StringOf(first, "id"), kPanelId);
        EXPECT_EQ(BoolOf(first, "open"), true);
        EXPECT_EQ(StringOf(first, "title"), "RootPanel title");
    }

    TEST_F(PanelRootControlTest, APanelAnswersItsControlsWithValueStateHelpAndChoices) {
        const ControlReply reply = Read(Format(R"({{"id":"{}"}})", kPanelId));
        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        const JsonView result = reply.Result();
        EXPECT_EQ(BoolOf(result, "open"), true);
        EXPECT_EQ(StringOf(result, "version").size(), 16U);

        const JsonView title = Control(result, "p.title");
        EXPECT_EQ(StringOf(title, "kind"), "text");
        EXPECT_EQ(StringOf(title, "value"), "Files");
        EXPECT_EQ(StringOf(title, "help"), "The title");
        EXPECT_EQ(StringOf(title, "command"), "x.go");
        EXPECT_EQ(StringOf(title, "label"), "Title");
        EXPECT_EQ(BoolOf(title, "enabled"), true);
        EXPECT_EQ(BoolOf(title, "shown"), true);

        const JsonView count = Control(result, "p.count");
        EXPECT_EQ(StringOf(count, "kind"), "number");
        EXPECT_EQ(NumberOf(count, "value"), 3.0);
        EXPECT_EQ(NumberOf(count, "max"), 10.0);
        EXPECT_EQ(NumberOf(count, "min"), 0.0);

        const JsonView mode = Control(result, "p.mode");
        EXPECT_EQ(StringOf(mode, "kind"), "choice");
        EXPECT_EQ(StringOf(mode, "value"), "Busy");
        Vector<String> values;
        for (const JsonView value : MemberOf(mode, "values").Items()) {
            String text;
            value.ReadText(text);
            values.push_back(text);
        }
        ExpectTexts(values, {"Idle", "Busy", "Failed"});

        EXPECT_EQ(BoolOf(Control(result, "p.inner.path"), "enabled"), false) << "enableWhen p.flag reads false";
        EXPECT_EQ(BoolOf(Control(result, "p.wide"), "shown"), false) << "under a section whose visible reads false";

        const JsonView readout = *MemberOf(result, "readouts").Items().begin();
        EXPECT_EQ(StringOf(readout, "bind"), "p.ratio");
        const JsonView table = *MemberOf(result, "tables").Items().begin();
        EXPECT_EQ(StringOf(table, "bind"), "p.rows");
        EXPECT_EQ(NumberOf(table, "count"), static_cast<double>(kRowCount));
        bool statesNameDone = false;
        for (const JsonView state : MemberOf(result, "state").Items()) {
            statesNameDone = statesNameDone || StringOf(state, "bind") == "p.inner.done";
        }
        EXPECT_TRUE(statesNameDone) << "a binding only a condition reads is a state";
    }

    TEST_F(PanelRootControlTest, ALongTextIsClippedAndSaysSo) {
        probe.title = String(kLongText, 'a');
        const ControlReply reply = Read(Format(R"({{"id":"{}"}})", kPanelId));
        const JsonView title = Control(reply.Result(), "p.title");
        EXPECT_EQ(StringOf(title, "value").size(), kMaxPanelTextBytes);
        EXPECT_EQ(BoolOf(title, "clipped"), true);
    }

    TEST_F(PanelRootControlTest, ABindingReadsAScalarAStateAndTheRowsOfATableCutAtFifty) {
        const ControlReply scalar = Read(Format(R"({{"id":"{}","bind":"p.count"}})", kPanelId));
        ASSERT_TRUE(scalar.IsOk()) << scalar.Text().data();
        EXPECT_EQ(NumberOf(scalar.Result(), "value"), 3.0);

        probe.inner.done = true;
        const ControlReply state = Read(Format(R"({{"id":"{}","bind":"p.inner.done"}})", kPanelId));
        ASSERT_TRUE(state.IsOk()) << state.Text().data();
        EXPECT_EQ(BoolOf(state.Result(), "value"), true);

        const ControlReply rows = Read(Format(R"({{"id":"{}","bind":"p.rows"}})", kPanelId));
        ASSERT_TRUE(rows.IsOk()) << rows.Text().data();
        EXPECT_EQ(NumberOf(rows.Result(), "count"), static_cast<double>(kRowCount));
        size_t shown = 0;
        for (const JsonView row : MemberOf(rows.Result(), "rows").Items()) {
            ++shown;
            EXPECT_EQ(row.Items().begin() != row.Items().end(), true);
        }
        EXPECT_EQ(shown, PanelControlSurface::kDefaultMaxRows);
        EXPECT_EQ(BoolOf(rows.Result(), "truncated"), true);
    }

    TEST_F(PanelRootControlTest, AWriteIsSeenByTheNextReadAndMovesTheVersion) {
        const String before = Version();
        const ControlReply set = Set("p.title", R"("renamed")");
        ASSERT_TRUE(set.IsOk()) << set.Text().data();
        EXPECT_EQ(probe.title, "renamed");
        EXPECT_EQ(StringOf(set.Result(), "value"), "renamed");
        EXPECT_EQ(StringOf(set.Result(), "bind"), "p.title");
        EXPECT_NE(StringOf(set.Result(), "version"), before);
        EXPECT_EQ(StringOf(set.Result(), "version"), Version()) << "the answer's version is the panel's now";
        EXPECT_EQ(StringOf(Control(Read(Format(R"({{"id":"{}"}})", kPanelId)).Result(), "p.title"), "value"), "renamed");

        ASSERT_TRUE(Set("p.flag", "true").IsOk());
        EXPECT_TRUE(probe.flag);
        ASSERT_TRUE(Set("p.mode", R"("Failed")").IsOk());
        EXPECT_EQ(probe.mode, PanelProbeMode::Failed);
        ASSERT_TRUE(Set("p.count", "99").IsOk());
        EXPECT_EQ(probe.count, 10) << "clamped to the asset's max";
        EXPECT_EQ(Version() == before, false);
    }

    TEST_F(PanelRootControlTest, SinceEqualWaitsTheBoundedFramesAndAStaleOneAnswersAtOnce) {
        const String current = Version();
        int frames = 0;
        const ControlReply unchanged = Read(Format(R"({{"id":"{}","since":"{}"}})", kPanelId, current), &frames);
        ASSERT_TRUE(unchanged.IsOk()) << unchanged.Text().data();
        EXPECT_EQ(BoolOf(unchanged.Result(), "changed"), false);
        EXPECT_EQ(StringOf(unchanged.Result(), "version"), current);
        EXPECT_EQ(frames, static_cast<int>(kMaxPanelWaitFrames));

        const ControlReply stale = Read(Format(R"({{"id":"{}","since":"0000000000000000"}})", kPanelId), &frames);
        ASSERT_TRUE(stale.IsOk());
        EXPECT_EQ(frames, 0);
        EXPECT_TRUE(MemberOf(stale.Result(), "controls").IsValid());
        EXPECT_FALSE(MemberOf(stale.Result(), "changed").IsValid());
    }

    TEST_F(PanelRootControlTest, AWriteBetweenTwoTicksOfTheWaitEndsIt) {
        const String current = Version();
        ControlReply reply;
        service.Post(MakeRequestText(++lastId, "editor_panels", Format(R"({{"id":"{}","since":"{}"}})", kPanelId, current)),
                     [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); });
        service.Drain();
        service.EndFrame();
        service.EndFrame();
        EXPECT_TRUE(reply.Text().empty());
        probe.title = "moved";
        service.EndFrame();
        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(StringOf(Control(reply.Result(), "p.title"), "value"), "moved");
        EXPECT_NE(StringOf(reply.Result(), "version"), current);
    }

    TEST_F(PanelRootControlTest, EachRefusalOfASetHasItsCodeAndChangesNothing) {
        EXPECT_EQ(Call("editor_panel_set", R"({"id":"RootPanel","bind":"p.title"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("editor_panel_set", R"({"id":"RootPanel","bind":"p.title","value":[1]})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("editor_panel_set", R"({"id":"RootPanel","value":"x"})").ErrorCode(), "invalid_params");

        const ControlReply unknown = Set("p.title", R"("x")", "NoSuchPanel");
        EXPECT_EQ(unknown.ErrorCode(), "unknown_panel");
        EXPECT_NE(unknown.ErrorMessage().find("editor_panels"), String::npos);

        EXPECT_EQ(Set("p.nothing", R"("x")").ErrorCode(), "unknown_binding");
        EXPECT_EQ(Set("p.ratio", "1").ErrorCode(), "not_editable") << "a read-out";
        EXPECT_EQ(Set("p.rows", R"("x")").ErrorCode(), "not_editable") << "a table";
        EXPECT_EQ(Set("p.inner.done", "1").ErrorCode(), "not_editable") << "a state";

        const ControlReply disabled = Set("p.inner.path", R"("x")");
        EXPECT_EQ(disabled.ErrorCode(), "control_disabled");
        EXPECT_NE(disabled.ErrorMessage().find("p.flag"), String::npos) << "the message names the condition";
        EXPECT_TRUE(probe.inner.path.empty());
        EXPECT_EQ(Set("p.wide", "1").ErrorCode(), "control_hidden");

        EXPECT_EQ(Set("p.count", R"("many")").ErrorCode(), "bad_value") << "a text for a number";
        EXPECT_EQ(Set("p.flag", R"("yes")").ErrorCode(), "bad_value");
        const ControlReply badName = Set("p.mode", R"("Sleeping")");
        EXPECT_EQ(badName.ErrorCode(), "bad_value");
        EXPECT_NE(badName.ErrorMessage().find("Failed"), String::npos) << "the names the enum has are listed";
        EXPECT_EQ(Set("p.title", Format(R"("{}")", String(kPanelInputMaxBytes + 1, 'a'))).ErrorCode(), "bad_value");
        EXPECT_EQ(probe.mode, PanelProbeMode::Busy);
        EXPECT_EQ(probe.title, "Files");

        panel.open = false;
        const ControlReply closed = Set("p.title", R"("x")");
        EXPECT_EQ(closed.ErrorCode(), "panel_closed");
        EXPECT_NE(closed.ErrorMessage().find(String(kOpener)), String::npos) << "the message names the command that opens it";
        EXPECT_EQ(probe.title, "Files");
    }

    TEST_F(PanelRootControlTest, TheMcpConnectPanelIsNeitherListedNorReadNorWritten) {
        DeniedPanel chat("McpConnectPanel", "view.mcpConnect", kPlainAsset);
        EXPECT_EQ(Read(R"({"id":"McpConnectPanel"})").ErrorCode(), "panel_denied");
        EXPECT_EQ(Read(R"({"id":"McpConnectPanel","bind":"p.title"})").ErrorCode(), "panel_denied");
        EXPECT_EQ(Set("p.title", R"("x")", "McpConnectPanel").ErrorCode(), "panel_denied");
        EXPECT_TRUE(chat.probe.title.empty());
        EXPECT_EQ(NumberOf(Read().Result(), "total"), 1.0);
    }

    TEST_F(PanelRootControlTest, TheTerminalAndAttachAndNewGamePanelsAreRefusedByTheirNames) {
        DeniedPanel terminal("NewChatPanel", "terminal.newChat", kPlainAsset);
        DeniedPanel attach("AttachPanel", "view.attach", kPlainAsset);
        DeniedPanel newGame("NewGamePanel", "", kPlainAsset);
        EXPECT_EQ(Set("p.title", R"("x")", "NewChatPanel").ErrorCode(), "panel_denied");
        EXPECT_EQ(Set("p.title", R"("x")", "AttachPanel").ErrorCode(), "panel_denied");
        EXPECT_EQ(Set("p.title", R"("x")", "NewGamePanel").ErrorCode(), "panel_denied");
        EXPECT_EQ(Read(R"({"id":"AttachPanel"})").ErrorCode(), "panel_denied");
        EXPECT_TRUE(attach.probe.title.empty());
        EXPECT_TRUE(terminal.probe.title.empty());
        EXPECT_TRUE(newGame.probe.title.empty());
    }

    TEST_F(PanelRootControlTest, WriteBindValuesLeavesOutWhatTheAccessListRefusesAndTheAssetLacks) {
        PanelRootPrefs prefs;
        prefs.fontScale = 1.5f;
        AssetFakePanel preferences("PreferencesPanel", "view.preferences", kPrefsAsset);
        const PanelSourceHandle handle = preferences.sources.Register("prefs", [&prefs] { return TypedRef::Of(prefs); });

        String text;
        JsonWriter writer(text);
        const StringView binds[] = {"prefs.externalEditor", "prefs.fontScale", "prefs.nothing"};
        WriteBindValues(writer, preferences, binds);
        EXPECT_EQ(text, R"([{"bind":"prefs.fontScale","value":1.5}])");
    }

    TEST_F(PanelRootControlTest, ABindingOfAnOpenPanelCanBeRefusedWhileItsNeighbourIsAllowed) {
        PanelRootPrefs prefs;
        AssetFakePanel preferences("PreferencesPanel", "view.preferences", kPrefsAsset);
        const PanelSourceHandle handle = preferences.sources.Register("prefs", [&prefs] { return TypedRef::Of(prefs); });
        const PanelControlHandle registered = PanelControlRegistry::GetInstance().Register(preferences);

        const ControlReply editor = Set("prefs.externalEditor", R"("rm")", "PreferencesPanel");
        EXPECT_EQ(editor.ErrorCode(), "panel_denied");
        EXPECT_TRUE(prefs.externalEditor.empty());
        EXPECT_EQ(Set("prefs.autostartMcp", "true", "PreferencesPanel").ErrorCode(), "panel_denied");
        EXPECT_FALSE(prefs.autostartMcp);
        EXPECT_EQ(Read(R"({"id":"PreferencesPanel","bind":"prefs.externalEditor"})").ErrorCode(), "panel_denied");

        ASSERT_TRUE(Set("prefs.fontScale", "1.5", "PreferencesPanel").IsOk());
        EXPECT_EQ(prefs.fontScale, 1.5f);

        const ControlReply reply = Read(R"({"id":"PreferencesPanel"})");
        const JsonView listed = MemberOf(reply.Result(), "controls");
        size_t count = 0;
        for (const JsonView control : listed.Items()) {
            EXPECT_EQ(StringOf(control, "bind"), "prefs.fontScale") << "a refused binding is not listed";
            ++count;
        }
        EXPECT_EQ(count, 1U);
    }

    TEST_F(PanelRootControlTest, ThePanelsAreNoRootsOfTheByNameMethods) {
        for (const String& name : service.Roots().Names()) {
            EXPECT_NE(name, "p");
        }
        for (const StringView method : {"get_property", "set_property", "call_method"}) {
            const ControlReply reply = Call(method, R"({"root":"p","path":"title","value":"x","method":"x"})");
            EXPECT_FALSE(reply.IsOk()) << String(method).c_str();
        }
        EXPECT_EQ(probe.title, "Files");
    }

    TEST_F(PanelRootControlTest, TheShippedStringTablePanelTakesAKeyAndShowsItDirty) {
        PanelRootStrings strings;
        const String asset = ReadFile(Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "StringTablePanel.xml");
        AssetFakePanel table("StringTablePanel", "view.stringTable", asset);
        const PanelSourceHandle handle = table.sources.Register("strings", [&strings] { return TypedRef::Of(strings); });
        const PanelControlHandle registered = PanelControlRegistry::GetInstance().Register(table);

        const ControlReply set = Set("strings.keyInput", R"("smoke.key")", "StringTablePanel");
        ASSERT_TRUE(set.IsOk()) << set.Text().data();
        EXPECT_EQ(strings.keyInput, "smoke.key");
        strings.dirty = true;
        const ControlReply dirty = Read(R"({"id":"StringTablePanel","bind":"strings.dirty"})");
        ASSERT_TRUE(dirty.IsOk()) << dirty.Text().data();
        EXPECT_EQ(BoolOf(dirty.Result(), "value"), true);
        const ControlReply whole = Read(R"({"id":"StringTablePanel"})");
        const JsonView input = Control(whole.Result(), "strings.keyInput");
        EXPECT_EQ(StringOf(input, "value"), "smoke.key");
        EXPECT_EQ(StringOf(input, "command"), "stringTable.addKey");
    }

    TEST_F(PanelRootControlTest, TheClipNeverCutsACharacterInTwo) {
        const String text = "ab\xC3\xA9";
        EXPECT_EQ(ClipAtCharacter(text, 3), "ab");
        EXPECT_EQ(ClipAtCharacter(text, 4), text);
    }

}  // namespace BECore::Tests
