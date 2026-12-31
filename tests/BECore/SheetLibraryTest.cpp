#include <BECore/ConfigDocumentClient.h>
#include <BECore/UI/UIVars.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <Common/ConfigReloadSupport.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kPress = R"(<Sheet>
  <inputs>
    <input name="force" value="1" unit="kN" title="Force on the screw" />
    <input name="arm" value="5" unit="mm" />
  </inputs>
  <formulas>
    <formula name="torque" unit="N*m" expr="force * arm" max="11" />
  </formulas>
</Sheet>
)";

        String PressWithForce(StringView force) {
            return Replaced(kPress, "value=\"1\"", Format("value=\"{}\"", force));
        }

        class SheetChanges : public SubscriptionHolder {
        public:
            SheetChanges() {
                Subscribe<SheetEvents::SheetChangedEvent, &SheetChanges::OnChanged>(this);
            }

            Vector<PoolString> names;

        private:
            void OnChanged(const SheetEvents::SheetChangedEvent& event) {
                names.push_back(event.sheet);
            }
        };

        double ValueOf(const SheetLibrary& sheets, StringView path) {
            const auto row = sheets.FindRow(path);
            if (!row.has_value()) {
                ADD_FAILURE() << row.error().c_str();
                return 0.0;
            }
            return (*row)->value;
        }

        String WhyNone(const SheetLibrary& sheets, StringView path) {
            const auto row = sheets.FindRow(path);
            return row.has_value() ? String() : row.error();
        }

    }  // namespace

    class SheetLibraryTest : public ConfigReloadFixture {
    protected:
        const char* TempPrefix() const override {
            return "sheet_library";
        }

        void WriteConfigFiles() override {
            WriteFile(_dir / "Press.xml", kPress);
            WriteFile(_dir / "Bad.xml", "<Sheet><inputs><input name=\"a\" value=\"1\" unti=\"mm\"/></inputs></Sheet>\n");
            WriteFile(_dir / "Old.Press.xml", kPress);
            WriteFile(_dir / "Other.xml", "<Other/>\n");
        }

        void SetUp() override {
            ConfigReloadFixture::SetUp();
            _sheets.Initialize();
            StartOnFake();
        }

        void Change(StringView file, StringView text) {
            WriteFile(_dir / file, text);
            PostAndSettle(_dir / file);
        }

        UIVars _variables;
        SheetLibrary _sheets{_manager, &_variables};
    };

    TEST_F(SheetLibraryTest, EveryConfigWithASheetElementIsASheetNamedByItsStem) {
        ASSERT_EQ(_sheets.All().size(), 2U);
        EXPECT_EQ(_sheets.All()[0].name, "Bad"_intern);
        EXPECT_EQ(_sheets.All()[1].name, "Press"_intern);

        const auto torque = _sheets.FindRow("Press.torque");
        ASSERT_TRUE(torque.has_value()) << torque.error().c_str();
        EXPECT_NEAR((*torque)->value, 5.0, 1e-12);
        EXPECT_EQ((*torque)->unit, "N*m");
        EXPECT_TRUE(Require((*torque)->max).ok);

        // A key the file does not have is an error, not a row read without it
        const LoadedSheet& bad = Require(_sheets.Find("Bad"));
        EXPECT_TRUE(bad.rows.empty());
        ASSERT_EQ(bad.errors.size(), 1U);
        EXPECT_TRUE(Contains(bad.errors[0].text, "unti")) << bad.errors[0].text.c_str();

        EXPECT_TRUE(Contains(WhyNone(_sheets, "Bad.a"), "unti")) << WhyNone(_sheets, "Bad.a").c_str();
        EXPECT_TRUE(Contains(WhyNone(_sheets, "Pres.torque"), "did you mean 'Press'")) << WhyNone(_sheets, "Pres.torque").c_str();
        EXPECT_TRUE(Contains(WhyNone(_sheets, "Press.torqe"), "did you mean 'torque'")) << WhyNone(_sheets, "Press.torqe").c_str();
        EXPECT_TRUE(Contains(WhyNone(_sheets, "Press"), "<Sheet>.<name>")) << WhyNone(_sheets, "Press").c_str();
    }

    TEST_F(SheetLibraryTest, AChangedANewAndARemovedFileAreFollowed) {
        const SheetChanges events;
        uint64_t version = _sheets.GetVersion();
        const auto moved = [this, &version] {
            const bool grew = _sheets.GetVersion() > version;
            version = _sheets.GetVersion();
            return grew;
        };

        Change("Press.xml", PressWithForce("6"));
        EXPECT_NEAR(ValueOf(_sheets, "Press.torque"), 30.0, 1e-12);
        EXPECT_TRUE(moved());

        Change("New.xml", kPress);
        EXPECT_NEAR(ValueOf(_sheets, "New.torque"), 5.0, 1e-12);
        EXPECT_TRUE(moved());

        ASSERT_TRUE(RemoveFile(_dir / "New.xml").has_value());
        PostAndSettle(_dir / "New.xml");
        EXPECT_EQ(_sheets.Find("New"), nullptr);
        EXPECT_TRUE(moved());

        Change("Press.xml", "<Other/>\n");
        EXPECT_EQ(_sheets.Find("Press"), nullptr);
        EXPECT_TRUE(moved());

        EXPECT_EQ(events.names, (Vector<PoolString>{"Press"_intern, "New"_intern, "New"_intern, "Press"_intern}));
    }

    TEST_F(SheetLibraryTest, AFailedReloadLeavesNoValuesUntilTheFileIsGoodAgain) {
        const LogRecorder log;
        // Each of the two ways a change can fail, and each time back to the very text that was computed before
        for (const String& broken : {String("<Sheet"), Replaced(kPress, "unit=\"mm\"", "unit=\"s\"")}) {
            Change("Press.xml", broken);
            const LoadedSheet& sheet = Require(_sheets.Find("Press"));
            EXPECT_TRUE(sheet.rows.empty());
            EXPECT_FALSE(sheet.errors.empty());
            EXPECT_FALSE(_sheets.FindRow("Press.torque").has_value());

            Change("Press.xml", kPress);
            EXPECT_NEAR(ValueOf(_sheets, "Press.torque"), 5.0, 1e-12);
        }
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"[Sheet] 'Press'"}), 2U);
    }

    /// The editor's side of a sheet: the `doc_*` calls over a manager of the test's own, and a library over the same
    TEST_F(SheetLibraryTest, ARowIsATextVariableRoundedToItsDigitsThatFollowsItsFile) {
        EXPECT_EQ(_variables.Expand("{sheet.Press.torque} N*m at {sheet.Press.force} kN"), "5 N*m at 1 kN");

        Change("Press.xml", PressWithForce("2469.2"));
        EXPECT_EQ(_variables.Expand("{sheet.Press.torque}"), "12350") << "four significant digits, written plainly";

        // The end of a Play drops the game's variables, not the sheet's
        _variables.Set("score"_intern, 1);
        _variables.Clear();
        EXPECT_EQ(_variables.GetSortedNames().size(), 3u);

        Change("Press.xml", Replaced(kPress, "<input name=\"arm\" value=\"5\" unit=\"mm\" />",
                                     "<input name=\"arm\" value=\"5\" unit=\"mm\" digits=\"2\" />\n    <input name=\"extra\" value=\"0.12345\" digits=\"2\" />"));
        EXPECT_EQ(_variables.Expand("{sheet.Press.extra}"), "0.12");

        Change("Press.xml", "<Sheet><formulas><formula name=\"torque\" expr=\"nothing\"/></formulas></Sheet>");
        EXPECT_EQ(_variables.GetCount(), 0u) << "a broken sheet has no value to show";

        Change("Press.xml", kPress);
        EXPECT_EQ(_variables.GetCount(), 3u);
        ASSERT_TRUE(RemoveFile(_dir / "Press.xml").has_value());
        PostAndSettle(_dir / "Press.xml");
        EXPECT_EQ(_variables.GetCount(), 0u);
    }

    class SheetDocumentEditTest : public ConfigDocumentClientTest {
    protected:
        void SetUp() override {
            ConfigDocumentClientTest::SetUp();
            WriteConfig("Press.xml", kPress);
            Start();
            _sheets.Initialize();
        }

        String File(StringView name) const {
            return ReadFile(_base / "config" / name);
        }

        UIVars _variables;
        SheetLibrary _sheets{_manager, &_variables};
    };

    TEST_F(SheetDocumentEditTest, AnUnchangedSaveKeepsTheFileAndASavedValueIsInTheLibraryAtOnce) {
        ASSERT_NO_FATAL_FAILURE(Open("Press.xml"));
        ASSERT_TRUE(Call("doc_save", R"({"document":"config:Press"})").IsOk());
        EXPECT_EQ(File("Press.xml"), kPress);

        ASSERT_TRUE(Set("config:Press", "inputs[0].value", "6").IsOk());
        const ControlReply saved = Call("doc_save", R"({"document":"config:Press"})");
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        EXPECT_EQ(File("Press.xml"), PressWithForce("6"));
        EXPECT_NEAR(ValueOf(_sheets, "Press.torque"), 30.0, 1e-12);
    }

    TEST_F(SheetDocumentEditTest, ASheetWithAUnitErrorIsNotSavedAndContentValidateSaysWhy) {
        ASSERT_NO_FATAL_FAILURE(Open("Press.xml"));
        ASSERT_TRUE(Set("config:Press", "formulas[0].unit", R"("N")").IsOk());

        const ControlReply refused = Call("doc_save", R"({"document":"config:Press"})");
        EXPECT_EQ(refused.ErrorCode(), "save_failed");
        EXPECT_TRUE(Contains(refused.ErrorMessage(), "formula 'torque', column 7: the formula gives N*m")) << refused.ErrorMessage().c_str();
        EXPECT_EQ(File("Press.xml"), kPress);

        const ControlReply checked = Call("content_validate", R"({"document":"config:Press"})");
        ASSERT_TRUE(checked.IsOk()) << checked.ErrorMessage().c_str();
        EXPECT_TRUE(Contains(RawOf(checked.Result(), "findings"), "the formula gives N*m")) << RawOf(checked.Result(), "findings").c_str();
    }

    TEST_F(SheetDocumentEditTest, ANewSheetIsMadeAndItsRowsAreNamedAsTheFileNamesThem) {
        const ControlReply created = Call("doc_open", R"({"path":"config/Calculation.xml","create":"sheet"})");
        ASSERT_TRUE(created.IsOk()) << created.ErrorMessage().c_str();
        ASSERT_TRUE(Call("doc_list_insert", R"({"document":"config:Calculation","path":"inputs","value":{"name":"side","value":2,"unit":"m"}})").IsOk());
        ASSERT_TRUE(Call("doc_list_insert", R"({"document":"config:Calculation","path":"formulas","value":{"name":"area","expr":"side * side","unit":"m^2"}})").IsOk());
        const ControlReply saved = Call("doc_save", R"({"document":"config:Calculation"})");
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();

        const String text = File("Calculation.xml");
        EXPECT_TRUE(Contains(text, "<input ")) << text.c_str();
        EXPECT_TRUE(Contains(text, "<formula ")) << text.c_str();
        EXPECT_FALSE(Contains(text, "<item")) << text.c_str();
        EXPECT_NEAR(ValueOf(_sheets, "Calculation.area"), 4.0, 1e-12);
    }

}  // namespace BECore::Tests
