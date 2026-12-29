#include <BECore/Cook/ContentCook.h>
#include <BECore/PanelBindingProbe.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <BECore/Widgets/PanelAssets/PanelControlSurface.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr int32_t kProbeCount = 3;
        constexpr double kProbeRatio = 0.5;
        constexpr uint32_t kAllKinds = 0b1111111;
        constexpr size_t kPastTheInputLimit = kPanelInputMaxBytes + 1;

        /// One control of every kind the surface lists, a condition-gated one, a closed popup and the three radios of one enum
        constexpr const char* kAsset = R"(<PanelAsset id="Surface" title="Surface" open="true">
  <sources><source name="p" model="Probe"/></sources>
  <elements>
    <element type="PanelInput" id="title" bind="p.title" text="Title" tooltip="The title" submitCommand="x.go" commitCommand="x.commit"/>
    <element type="PanelInput" id="tag" bind="p.tag" hint="Tag"/>
    <element type="PanelInput" id="note" bind="p.title" lines="3"/>
    <element type="PanelCheckbox" id="flag" bind="p.flag" text="Flag"/>
    <element type="PanelNumber" id="count" bind="p.count" min="0" max="10" text="Count" commitCommand="x.commit"/>
    <element type="PanelNumber" id="ratio" bind="p.ratio"/>
    <element type="PanelCombo" id="mode" bind="p.mode"/>
    <element type="PanelRow" id="levels">
      <elements>
        <element type="PanelRadio" id="idle" bind="p.mode" value="Idle" text="Idle"/>
        <element type="PanelRadio" id="busy" bind="p.mode" value="Busy" text="Busy" enableWhen="p.flag"/>
        <element type="PanelRadio" id="failed" bind="p.mode" value="Failed" text="Failed"/>
      </elements>
    </element>
    <element type="PanelRow" id="sizes">
      <elements>
        <element type="PanelRadio" id="two" bind="p.small" value="2" text="Two"/>
        <element type="PanelRadio" id="nine" bind="p.small" value="9" text="Nine"/>
      </elements>
    </element>
    <element type="PanelCombo" id="byIndex" bind="p.count" items="p.names"/>
    <element type="PanelCombo" id="byText" bind="p.title" items="p.names"/>
    <element type="PanelCombo" id="byName" bind="p.mode" items="p.names"/>
    <element type="PanelCombo" id="rowText" bind="p.title" items="p.rows" itemField="path" separatorField="done"/>
    <element type="PanelCombo" id="rowEnabled" bind="p.title" items="p.rows" itemField="path" enableField="done"/>
    <element type="PanelText" id="status" bind="p.title"/>
    <element type="PanelText" id="literal" text="no binding"/>
    <element type="PanelField" id="field" bind="p.ratio" label="Ratio"/>
    <element type="PanelProgress" id="progress" bind="p.ratio"/>
    <element type="PanelTable" id="rows" source="p.rows">
      <columns>
        <column type="Text" id="path" field="path"/>
        <column type="Text" id="size" field="size"/>
        <column type="Button" id="go" icon="check" command="x.go" argument="path"/>
      </columns>
    </element>
    <element type="PanelInput" id="gated" bind="p.title" enableWhen="p.flag"/>
    <element type="PanelSection" id="hiding" visible="p.flag">
      <elements>
        <element type="PanelInput" id="inside" bind="p.title"/>
      </elements>
    </element>
    <element type="PanelPopup" id="pop" title="Pop" open="p.flag">
      <elements>
        <element type="PanelInput" id="inPopup" bind="p.title"/>
      </elements>
    </element>
    <element type="PanelDropdown" id="menu" text="Menu" enableWhen="p.flag">
      <elements>
        <element type="PanelInput" id="inMenu" bind="p.title"/>
      </elements>
    </element>
  </elements>
</PanelAsset>)";

        PanelProbeRow MakeRow(StringView path, int32_t size, bool done) {
            PanelProbeRow row;
            row.path = String(path);
            row.size = size;
            row.done = done;
            return row;
        }

        class PanelControlSurfaceTest : public ::testing::Test {
        protected:
            void SetUp() override {
                probe.count = kProbeCount;
                probe.ratio = static_cast<float>(kProbeRatio);
                probe.title = "Files";
                probe.tag = "tag-text"_intern;
                probe.mode = PanelProbeMode::Busy;
                probe.small = 2;
                probe.rows = {MakeRow("a.txt", 10, true), MakeRow("b.txt", 40, false)};
                probe.names = {"x", "y", "z", "w"};
                handle = sources.Register("p", [this] { return TypedRef::Of(probe); });

                const PanelLoadResult loaded = LoadPanelAsset(kAsset);
                EXPECT_TRUE(loaded.issues.empty());
                asset = loaded.asset;
                ASSERT_TRUE(asset);
                controls = CollectPanelControls(*asset);
            }

            const PanelControlInfo& Control(StringView id) const {
                for (const PanelControlInfo& info : controls) {
                    if (StringView(info.id) == id) {
                        return info;
                    }
                }
                ADD_FAILURE() << "no control " << String(id).c_str();
                return controls.front();
            }

            bool Has(StringView id) const {
                for (const PanelControlInfo& info : controls) {
                    if (StringView(info.id) == id) {
                        return true;
                    }
                }
                return false;
            }

            PanelWriteStatus Set(StringView id, const PanelValue& value) {
                return surface.Write(Control(id), sources, value).status;
            }

            String ReadText(StringView id) {
                const PanelValue value = surface.Read(Control(id), sources);
                EXPECT_EQ(value.kind, PanelValueKind::Text) << String(id).c_str();
                return value.text;
            }

            PanelDataSources sources;
            PanelProbe probe;
            PanelSourceHandle handle;
            IntrusivePtr<PanelAsset> asset;
            Vector<PanelControlInfo> controls;
            PanelControlSurface surface;
        };

    }  // namespace

    TEST_F(PanelControlSurfaceTest, EveryKindOfControlIsListedWithItsBindAndLabel) {
        const PanelControlInfo& title = Control("title");
        EXPECT_EQ(title.kind, PanelControlKind::Text);
        EXPECT_EQ(title.bindText, "p.title");
        EXPECT_EQ(title.bind.source, "p");
        EXPECT_EQ(title.label, "Title");
        EXPECT_EQ(title.tooltip, "The title");
        EXPECT_EQ(title.submitCommand, "x.go");
        EXPECT_EQ(title.commitCommand, "x.commit");

        EXPECT_EQ(Control("tag").label, "Tag") << "the hint names an input with no text";
        EXPECT_EQ(Control("note").lines, 3U);
        EXPECT_EQ(Control("flag").kind, PanelControlKind::Bool);
        EXPECT_EQ(Control("count").kind, PanelControlKind::Number);
        EXPECT_EQ(Control("count").max, 10.0);
        EXPECT_EQ(Control("count").commitCommand, "x.commit");
        EXPECT_EQ(Control("ratio").label, "ratio") << "the id names a control with no label";
        EXPECT_EQ(Control("mode").kind, PanelControlKind::Choice);
        EXPECT_EQ(Control("byIndex").kind, PanelControlKind::Choice);
        EXPECT_TRUE(Control("byIndex").hasItems);
        EXPECT_EQ(Control("byIndex").items.path, "names");

        EXPECT_EQ(Control("status").kind, PanelControlKind::Readout);
        EXPECT_EQ(Control("field").kind, PanelControlKind::Readout);
        EXPECT_EQ(Control("field").label, "Ratio");
        EXPECT_EQ(Control("progress").kind, PanelControlKind::Readout);
        EXPECT_FALSE(Has("literal")) << "a text with no binding shows nothing a caller reads";

        const PanelControlInfo& rows = Control("rows");
        EXPECT_EQ(rows.kind, PanelControlKind::Table);
        ASSERT_EQ(rows.columns.size(), 2U) << "a button column with no field has no value";
        EXPECT_EQ(rows.columns[1].field, "size");
    }

    TEST_F(PanelControlSurfaceTest, TheBindingOfAConditionFollowsOnceAsAStateThatIsReadAndNeverWritten) {
        size_t states = 0;
        for (const PanelControlInfo& info : controls) {
            states += info.kind == PanelControlKind::State && info.bindText == "p.flag" ? 1 : 0;
        }
        EXPECT_EQ(states, 1U) << "p.flag is read by several conditions and named once";
        const PanelControlInfo& state = Control("p.flag");
        EXPECT_EQ(state.kind, PanelControlKind::State);
        EXPECT_EQ(controls.back().kind, PanelControlKind::State) << "the states come after the controls";

        probe.flag = true;
        const PanelValue value = surface.Read(state, sources);
        EXPECT_EQ(value.kind, PanelValueKind::Bool);
        EXPECT_TRUE(value.flag);
        EXPECT_EQ(surface.Write(state, sources, PanelValue::OfBool(false)).status, PanelWriteStatus::NotWritable);
        EXPECT_TRUE(probe.flag);
    }

    TEST_F(PanelControlSurfaceTest, TheStateOfAListIsWhetherItHoldsRowsAndTheStateOfATextIsItsText) {
        const PanelLoadResult loaded = LoadPanelAsset(R"(<PanelAsset id="States" title="States" open="true">
  <sources><source name="p" model="Probe"/></sources>
  <elements><element type="PanelText" id="note" text="x" visible="p.rows and p.title and !p.hasNumbers"/></elements>
</PanelAsset>)");
        ASSERT_TRUE(loaded.asset && loaded.issues.empty());
        controls = CollectPanelControls(*loaded.asset);

        EXPECT_EQ(ReadText("p.title"), "Files");
        for (const bool full : {true, false}) {
            if (!full) {
                probe.rows.clear();
                probe.numbers.clear();
            } else {
                probe.numbers = {1};
            }
            const PanelValue rows = surface.Read(Control("p.rows"), sources);
            ASSERT_EQ(rows.kind, PanelValueKind::Bool);
            EXPECT_EQ(rows.flag, full);
            const PanelValue numbers = surface.Read(Control("p.hasNumbers"), sources);
            ASSERT_EQ(numbers.kind, PanelValueKind::Bool) << "a flag name the view has no field of reads as the flag did";
            EXPECT_EQ(numbers.flag, full);
        }
    }

    TEST_F(PanelControlSurfaceTest, ControlsComeInTreeOrder) {
        Vector<String> ids;
        for (const PanelControlInfo& info : controls) {
            ids.push_back(info.id);
        }
        ASSERT_GE(ids.size(), 4U);
        EXPECT_EQ(ids[0], "title");
        EXPECT_EQ(ids[1], "tag");
        EXPECT_EQ(ids[2], "note");
        EXPECT_EQ(ids[3], "flag");
    }

    TEST_F(PanelControlSurfaceTest, RadiosOnOneBindingAreOneChoiceWithTheirLiterals) {
        const PanelControlInfo& group = Control("idle");
        EXPECT_EQ(group.kind, PanelControlKind::Choice);
        ASSERT_EQ(group.values.size(), 3U);
        EXPECT_EQ(group.values[0].literal, "Idle");
        EXPECT_EQ(group.values[1].literal, "Busy");
        EXPECT_EQ(group.values[2].literal, "Failed");
        EXPECT_FALSE(Has("busy"));
        EXPECT_FALSE(Has("failed"));
        EXPECT_EQ(ReadText("idle"), "Busy") << "the radio whose value the field holds";
        EXPECT_EQ(Control("two").values.size(), 2U);

        Vector<String> choices;
        EXPECT_EQ(surface.Choices(group, sources, 2, choices), 3U) << "the count is the whole list, the vector the cap";
        EXPECT_EQ(choices.size(), 2U);
    }

    TEST_F(PanelControlSurfaceTest, AControlUnderAHiddenAncestorIsNotShown) {
        EXPECT_TRUE(surface.IsShown(Control("title"), sources));
        StringView blockedBy;
        EXPECT_FALSE(surface.IsShown(Control("inside"), sources, &blockedBy));
        EXPECT_EQ(blockedBy, "p.flag");
        EXPECT_EQ(Set("inside", PanelValue::OfText("x")), PanelWriteStatus::NotShown);
        EXPECT_EQ(probe.title, "Files");

        probe.flag = true;
        EXPECT_TRUE(surface.IsShown(Control("inside"), sources));
        EXPECT_EQ(Set("inside", PanelValue::OfText("x")), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.title, "x");
    }

    TEST_F(PanelControlSurfaceTest, AControlInAClosedPopupIsNotShown) {
        EXPECT_FALSE(surface.IsShown(Control("inPopup"), sources));
        EXPECT_EQ(Set("inPopup", PanelValue::OfText("x")), PanelWriteStatus::NotShown);
        probe.flag = true;
        EXPECT_TRUE(surface.IsShown(Control("inPopup"), sources));
    }

    TEST_F(PanelControlSurfaceTest, AnUnreadableConditionCountsAsTheInterpreterReadsIt) {
        PanelDataSources empty;
        EXPECT_TRUE(surface.IsShown(Control("inside"), empty)) << "visible: an unreadable term is true, so a broken binding is seen";
        EXPECT_TRUE(surface.IsEnabled(Control("gated"), empty));
        EXPECT_FALSE(surface.IsShown(Control("inPopup"), empty)) << "a popup's open: an unreadable term leaves it closed";
    }

    TEST_F(PanelControlSurfaceTest, EnableWhenFalseRefusesTheWriteAndChangesNothing) {
        StringView blockedBy;
        EXPECT_FALSE(surface.IsEnabled(Control("gated"), sources, &blockedBy));
        EXPECT_EQ(blockedBy, "p.flag");
        EXPECT_EQ(Set("gated", PanelValue::OfText("x")), PanelWriteStatus::NotEnabled);
        EXPECT_EQ(probe.title, "Files");

        EXPECT_FALSE(surface.IsEnabled(Control("inMenu"), sources)) << "a dropdown's enableWhen disables what it holds";
        EXPECT_EQ(Set("inMenu", PanelValue::OfText("x")), PanelWriteStatus::NotEnabled);

        probe.flag = true;
        EXPECT_EQ(Set("gated", PanelValue::OfText("x")), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.title, "x");
    }

    TEST_F(PanelControlSurfaceTest, ARadioThatIsDisabledRefusesItsOwnLiteralOnly) {
        EXPECT_TRUE(surface.IsEnabled(Control("idle"), sources)) << "the group is enabled while a radio of it is";
        EXPECT_EQ(Set("idle", PanelValue::OfText("Busy")), PanelWriteStatus::NotEnabled);
        EXPECT_EQ(Set("idle", PanelValue::OfText("Idle")), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.mode, PanelProbeMode::Idle);
    }

    TEST_F(PanelControlSurfaceTest, ANumberIsClampedToTheBoundsOfTheAssetAndNanIsRefused) {
        EXPECT_EQ(Set("count", PanelValue::OfNumber(50.0)), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.count, 10);
        EXPECT_EQ(Set("count", PanelValue::OfNumber(-4.0)), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.count, 0);
        EXPECT_EQ(Set("count", PanelValue::OfNumber(7.0)), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.count, 7);

        EXPECT_EQ(Set("count", PanelValue::OfNumber(std::numeric_limits<double>::quiet_NaN())), PanelWriteStatus::BadValue);
        EXPECT_EQ(Set("count", PanelValue::OfNumber(std::numeric_limits<double>::infinity())), PanelWriteStatus::BadValue);
        EXPECT_EQ(probe.count, 7);

        EXPECT_EQ(Set("ratio", PanelValue::OfNumber(1000.0)), PanelWriteStatus::Ok) << "no min and max: the field's own type is the only bound";
        EXPECT_EQ(probe.ratio, 1000.0f);
    }

    TEST_F(PanelControlSurfaceTest, ANumberReadsAsANumberAndSaysWhetherTheFieldIsAnInteger) {
        const PanelValue count = surface.Read(Control("count"), sources);
        EXPECT_EQ(count.kind, PanelValueKind::Number);
        EXPECT_EQ(count.number, kProbeCount);
        EXPECT_TRUE(count.integer);
        EXPECT_FALSE(surface.Read(Control("ratio"), sources).integer);
    }

    TEST_F(PanelControlSurfaceTest, AnEnumIsSetByNameAndAWrongNameIsRefused) {
        EXPECT_EQ(ReadText("mode"), "Busy");
        EXPECT_EQ(Set("mode", PanelValue::OfText("Failed")), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.mode, PanelProbeMode::Failed);
        EXPECT_EQ(Set("mode", PanelValue::OfText("failed")), PanelWriteStatus::BadValue);
        EXPECT_EQ(Set("mode", PanelValue::OfText("2")), PanelWriteStatus::BadValue) << "an index is no name";
        EXPECT_EQ(probe.mode, PanelProbeMode::Failed);

        Vector<String> names;
        EXPECT_EQ(surface.Choices(Control("mode"), sources, 8, names), 3U);
        EXPECT_EQ(names[0], "Idle");
    }

    TEST_F(PanelControlSurfaceTest, ARadioWritesItsWordAsAnEnumNameAndItsNumberAsANumber) {
        probe.flag = true;
        EXPECT_EQ(Set("idle", PanelValue::OfText("Failed")), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.mode, PanelProbeMode::Failed);
        EXPECT_EQ(Set("idle", PanelValue::OfText("Nope")), PanelWriteStatus::BadValue);
        EXPECT_EQ(Set("idle", PanelValue::OfText("")), PanelWriteStatus::BadValue);

        EXPECT_EQ(ReadText("two"), "2");
        EXPECT_EQ(Set("two", PanelValue::OfText("9")), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.small, 9);
        EXPECT_EQ(ReadText("two"), "9");
        EXPECT_EQ(Set("two", PanelValue::OfText("5")), PanelWriteStatus::BadValue) << "only the literals of the group";
        EXPECT_EQ(probe.small, 9);
    }

    TEST_F(PanelControlSurfaceTest, AListComboWritesTheRowIndexForANumberAndTheRowTextForAText) {
        EXPECT_EQ(ReadText("byIndex"), "w") << "an index reads as the row's text";
        EXPECT_EQ(Set("byIndex", PanelValue::OfText("y")), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.count, 1);
        EXPECT_EQ(Set("byIndex", PanelValue::OfText("nowhere")), PanelWriteStatus::BadValue);
        EXPECT_EQ(Set("byIndex", PanelValue::OfText("1")), PanelWriteStatus::BadValue) << "a row is chosen by its text, not by its index";
        EXPECT_EQ(probe.count, 1);

        EXPECT_EQ(Set("byText", PanelValue::OfText("z")), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.title, "z");
        EXPECT_EQ(ReadText("byText"), "z");
    }

    TEST_F(PanelControlSurfaceTest, AListComboOverAnEnumWritesTheEnumeratorTheRowNames) {
        probe.names = {"Failed", "nowhere"};
        EXPECT_EQ(Set("byName", PanelValue::OfText("Failed")), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.mode, PanelProbeMode::Failed);
        EXPECT_EQ(Set("byName", PanelValue::OfText("nowhere")), PanelWriteStatus::BadValue) << "a row that names no enumerator";
        EXPECT_EQ(probe.mode, PanelProbeMode::Failed);
    }

    TEST_F(PanelControlSurfaceTest, AListComboNeverTakesASeparatorOrADisabledRow) {
        EXPECT_EQ(Set("rowText", PanelValue::OfText("a.txt")), PanelWriteStatus::BadValue) << "its flag makes it a separator";
        EXPECT_EQ(Set("rowText", PanelValue::OfText("b.txt")), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.title, "b.txt");
        EXPECT_EQ(Set("rowEnabled", PanelValue::OfText("b.txt")), PanelWriteStatus::BadValue) << "its flag is false: a disabled row";
        EXPECT_EQ(Set("rowEnabled", PanelValue::OfText("a.txt")), PanelWriteStatus::Ok);

        Vector<String> choices;
        EXPECT_EQ(surface.Choices(Control("rowText"), sources, 8, choices), 1U);
        EXPECT_EQ(choices.front(), "b.txt");
    }

    TEST_F(PanelControlSurfaceTest, APoolStringFieldIsWrongTypeAndNeverInterned) {
        const String fresh = FreshText("surface_write");
        EXPECT_EQ(Set("tag", PanelValue::OfText(fresh)), PanelWriteStatus::WrongType);
        EXPECT_EQ(probe.tag.ToStringView(), "tag-text");
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());
    }

    TEST_F(PanelControlSurfaceTest, AConstSourceIsRefused) {
        const PanelProbe& frozen = probe;
        const PanelSourceHandle constHandle = sources.Register("p", [&frozen] { return TypedRef::Of(frozen); });
        EXPECT_EQ(Set("title", PanelValue::OfText("x")), PanelWriteStatus::WrongType);
        EXPECT_EQ(Set("flag", PanelValue::OfBool(true)), PanelWriteStatus::WrongType);
        EXPECT_FALSE(probe.flag);
        EXPECT_EQ(probe.title, "Files");
        EXPECT_EQ(ReadText("title"), "Files") << "a const object is still read";
    }

    TEST_F(PanelControlSurfaceTest, AReadoutAndATableCannotBeWritten) {
        EXPECT_EQ(Set("status", PanelValue::OfText("x")), PanelWriteStatus::NotWritable);
        EXPECT_EQ(Set("progress", PanelValue::OfNumber(1.0)), PanelWriteStatus::NotWritable);
        EXPECT_EQ(Set("rows", PanelValue::OfText("x")), PanelWriteStatus::NotWritable);
        EXPECT_EQ(probe.title, "Files");
        EXPECT_EQ(probe.rows.size(), 2U);
    }

    TEST_F(PanelControlSurfaceTest, AValueOfAnotherKindIsWrongType) {
        EXPECT_EQ(Set("title", PanelValue::OfNumber(1.0)), PanelWriteStatus::WrongType);
        EXPECT_EQ(Set("flag", PanelValue::OfText("true")), PanelWriteStatus::WrongType);
        EXPECT_EQ(Set("count", PanelValue::OfBool(true)), PanelWriteStatus::WrongType);
        EXPECT_EQ(Set("mode", PanelValue::OfNumber(1.0)), PanelWriteStatus::WrongType);
        EXPECT_EQ(probe.mode, PanelProbeMode::Busy);
        EXPECT_EQ(probe.count, kProbeCount);
    }

    TEST_F(PanelControlSurfaceTest, ATextWritesAndAFieldThatIsNoTextRefuses) {
        EXPECT_EQ(Set("title", PanelValue::OfText("renamed")), PanelWriteStatus::Ok);
        EXPECT_EQ(probe.title, "renamed");
        EXPECT_EQ(Set("flag", PanelValue::OfBool(true)), PanelWriteStatus::Ok);
        EXPECT_TRUE(probe.flag);
    }

    TEST_F(PanelControlSurfaceTest, ATextTooLongOrWithAControlCharacterIsBadValue) {
        EXPECT_EQ(Set("title", PanelValue::OfText(String(kPastTheInputLimit, 'a'))), PanelWriteStatus::BadValue);
        EXPECT_EQ(Set("title", PanelValue::OfText(String(kPanelInputMaxBytes, 'a'))), PanelWriteStatus::Ok);
        EXPECT_EQ(Set("title", PanelValue::OfText("two\nlines")), PanelWriteStatus::BadValue) << "a single line field has no line break";
        EXPECT_EQ(Set("note", PanelValue::OfText("two\nlines")), PanelWriteStatus::Ok) << "a multiline field has";
        EXPECT_EQ(Set("note", PanelValue::OfText(String("bell\a"))), PanelWriteStatus::BadValue);
    }

    TEST_F(PanelControlSurfaceTest, AnUnreadableSourceIsUnreadableWithTheReadersReason) {
        PanelDataSources empty;
        const PanelWriteResult result = surface.Write(Control("title"), empty, PanelValue::OfText("x"));
        EXPECT_EQ(result.status, PanelWriteStatus::Unreadable);
        EXPECT_EQ(result.read, PanelReadStatus::UnknownSource);
        EXPECT_EQ(surface.Read(Control("title"), empty).status, PanelReadStatus::UnknownSource);
        EXPECT_EQ(surface.Read(Control("title"), empty).kind, PanelValueKind::None);
    }

    TEST_F(PanelControlSurfaceTest, ATableReadsItsRowsThroughItsColumnsUpToTheCap) {
        const PanelValue all = surface.Read(Control("rows"), sources);
        ASSERT_EQ(all.kind, PanelValueKind::Rows);
        EXPECT_EQ(all.count, 2U);
        ASSERT_EQ(all.rows.size(), 2U);
        EXPECT_EQ(all.rows[0][0], "a.txt");
        EXPECT_EQ(all.rows[1][1], "40");

        const PanelValue one = surface.Read(Control("rows"), sources, 1);
        EXPECT_EQ(one.count, 2U);
        EXPECT_EQ(one.rows.size(), 1U);
    }

    TEST_F(PanelControlSurfaceTest, ABoolAndAReadoutReadTheirValues) {
        probe.flag = true;
        const PanelValue flag = surface.Read(Control("flag"), sources);
        EXPECT_EQ(flag.kind, PanelValueKind::Bool);
        EXPECT_TRUE(flag.flag);
        EXPECT_EQ(ReadText("status"), "Files");
        EXPECT_EQ(ReadText("progress"), "0.5");
    }

    /// A shipped asset is walked whole: what the loader accepted yields controls whose conditions all parsed, and every kind is in use
    TEST(PanelControlSurfaceShippedTest, EveryShippedPanelIsWalkedAndItsConditionsParse) {
        String error;
        const Path folder = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
        const Vector<Path> files = ListContentFiles(folder, error);
        ASSERT_TRUE(error.empty()) << error.c_str();
        ASSERT_FALSE(files.empty());

        uint32_t seen = 0;
        for (const Path& file : files) {
            const String name(file.View());
            const PanelLoadResult loaded = LoadPanelAsset(ReadFile(folder / file.View()));
            ASSERT_TRUE(loaded.asset) << name.c_str();
            for (const PanelControlInfo& info : CollectPanelControls(*loaded.asset)) {
                seen |= 1U << static_cast<uint32_t>(info.kind);
                EXPECT_FALSE(info.id.empty()) << name.c_str();
                for (const PanelChainTerm& term : info.visibleChain) {
                    EXPECT_TRUE(term.parsed) << name.c_str() << ": " << term.text.c_str();
                }
                for (const PanelChainTerm& term : info.enableChain) {
                    EXPECT_TRUE(term.parsed) << name.c_str() << ": " << term.text.c_str();
                }
                for (const PanelChoiceValue& value : info.values) {
                    for (const PanelChainTerm& term : value.enableChain) {
                        EXPECT_TRUE(term.parsed) << name.c_str() << ": " << term.text.c_str();
                    }
                }
            }
        }
        EXPECT_EQ(seen, kAllKinds) << "no shipped asset has a control or read-out of some kind";
    }

    namespace {

        /// Every place a command can be named in, each under a condition of its own; `p.flag` and `p.mode` drive them
        constexpr const char* kPressAsset = R"(<PanelAsset id="Press" title="Press" open="true">
  <sources><source name="p" model="Probe"/></sources>
  <elements>
    <element type="PanelButton" id="plain" text="Plain" command="x.plain"/>
    <element type="PanelSection" id="hiding" visible="p.flag">
      <elements>
        <element type="PanelButton" id="hidden" text="Hidden" command="x.hidden"/>
      </elements>
    </element>
    <element type="PanelButton" id="disabled" text="Disabled" command="x.disabled" enableWhen="p.flag"/>
    <element type="PanelButton" id="twiceOff" text="Twice" command="x.twice" visible="p.flag"/>
    <element type="PanelButton" id="twiceOn" text="Twice" command="x.twice"/>
    <element type="PanelPopup" id="pop" title="Pop" open="p.flag" closeCommand="x.close">
      <elements>
        <element type="PanelButton" id="inPopup" text="Ok" command="x.inPopup"/>
        <element type="PanelInput" id="field" bind="p.title" submitCommand="x.submit" commitCommand="x.commit"/>
      </elements>
    </element>
    <element type="PanelDropdown" id="menu" text="Menu" openCommand="x.opened">
      <elements>
        <element type="PanelButton" id="inDropdown" text="Item" command="x.inDropdown"/>
      </elements>
    </element>
    <element type="PanelDropdown" id="off" text="Off" enableWhen="p.flag">
      <elements>
        <element type="PanelButton" id="inOff" text="Item" command="x.inOff"/>
      </elements>
    </element>
    <element type="PanelTable" id="rows" source="p.rows">
      <columns>
        <column type="Button" id="go" icon="check" command="x.row" argument="path"/>
        <column type="Selectable" id="pick" field="path" command="x.pick" argument="path"/>
      </columns>
    </element>
  </elements>
</PanelAsset>)";

        class PanelPressTest : public ::testing::Test {
        protected:
            void SetUp() override {
                handle = sources.Register("p", [this] { return TypedRef::Of(probe); });
                const PanelLoadResult loaded = LoadPanelAsset(kPressAsset);
                ASSERT_TRUE(loaded.issues.empty());
                asset = loaded.asset;
            }

            bool CanPress(StringView commandId) {
                return surface.CanPress(*asset, sources, commandId);
            }

            PanelDataSources sources;
            PanelProbe probe;
            PanelSourceHandle handle;
            IntrusivePtr<PanelAsset> asset;
            PanelControlSurface surface;
        };

    }  // namespace

    TEST_F(PanelPressTest, AButtonTakesAPressOnlyWhileItAndWhatIsAboveItAreShownAndEnabled) {
        probe.flag = false;
        EXPECT_TRUE(CanPress("x.plain"));
        EXPECT_FALSE(CanPress("x.hidden"));
        EXPECT_FALSE(CanPress("x.disabled"));
        EXPECT_TRUE(CanPress("x.twice")) << "a second button of the command is shown";
        EXPECT_FALSE(CanPress("x.nobody"));

        probe.flag = true;
        EXPECT_TRUE(CanPress("x.hidden"));
        EXPECT_TRUE(CanPress("x.disabled"));
    }

    TEST_F(PanelPressTest, APopupMustBeOpenWhileADropdownCountsAsReachableUnlessItIsOff) {
        probe.flag = false;
        EXPECT_FALSE(CanPress("x.inPopup"));
        EXPECT_TRUE(CanPress("x.inDropdown"));
        EXPECT_FALSE(CanPress("x.inOff"));

        probe.flag = true;
        EXPECT_TRUE(CanPress("x.inPopup"));
        EXPECT_TRUE(CanPress("x.inOff"));
    }

    TEST_F(PanelPressTest, ATableCellTakesAPressAndTheCommandsOfAKeyOrAnOpeningDoNot) {
        probe.flag = true;
        EXPECT_TRUE(CanPress("x.row"));
        EXPECT_TRUE(CanPress("x.pick"));
        for (const StringView command : {"x.opened", "x.close", "x.submit", "x.commit"}) {
            EXPECT_FALSE(CanPress(command)) << String(command).c_str();
        }
    }

    TEST_F(PanelPressTest, AMenuThatIsOffTakesItsItemsWithIt) {
        constexpr StringView kBar = R"(<PanelAsset id="Menus" title="Menus" open="true" window="Bar">
  <sources><source name="p" model="Probe"/></sources>
  <elements>
    <element type="PanelMenu" id="file" title="File" enableWhen="p.flag">
      <elements>
        <element type="PanelMenuItem" id="item" text="Item" command="x.item"/>
        <element type="PanelMenuItems" id="names" source="p.names" command="x.named"/>
      </elements>
    </element>
  </elements>
</PanelAsset>)";
        const PanelLoadResult loaded = LoadPanelAsset(kBar);
        ASSERT_TRUE(loaded.issues.empty());
        asset = loaded.asset;

        probe.flag = false;
        EXPECT_FALSE(CanPress("x.item"));
        EXPECT_FALSE(CanPress("x.named"));
        probe.flag = true;
        EXPECT_TRUE(CanPress("x.item"));
        EXPECT_TRUE(CanPress("x.named"));
    }

}  // namespace BECore::Tests
