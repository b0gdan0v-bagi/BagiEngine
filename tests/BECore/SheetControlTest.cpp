#include <BECore/Control/ControlService.h>
#include <BECore/UI/UIVars.h>
#include <BECore/Values/Sheet/SheetControl.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <Common/ConfigReloadSupport.h>
#include <Common/ControlTestSupport.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kPress = R"(<Sheet>
  <inputs>
    <input name="force" value="1" unit="kN" title="Force on the screw"/>
    <input name="arm" symbol="r" value="10" unit="mm" min="20"/>
  </inputs>
  <formulas>
    <formula name="torque" unit="N*m" expr="force * arm" max="20"/>
  </formulas>
</Sheet>)";

        constexpr const char* kBroken = R"(<Sheet><formulas><formula name="torque" unit="N" expr="nothing"/></formulas></Sheet>)";

    }  // namespace

    class SheetControlTest : public ConfigReloadFixture {
    protected:
        const char* TempPrefix() const override {
            return "sheet_control";
        }

        void WriteConfigFiles() override {
            WriteFile(_dir / "Press.xml", kPress);
            WriteFile(_dir / "Broken.xml", kBroken);
        }

        void SetUp() override {
            ConfigReloadFixture::SetUp();
            _sheets.Initialize();
            MakeDirectory(_dir / "root" / "assets");
            _files.AddContentRoot(_dir / "root");
            _files.Initialize();
            RegisterSheetControl(_service, &_sheets, &_files);
            _client = _service.OpenLocalClient("agent");
        }

        ControlReply Read(StringView params = {}) {
            return CallControlText(_service, ++_nextId, "sheet_read", params);
        }

        ControlReply Export(StringView params) {
            return CallControlText(_service, ++_nextId, "sheet_export", params, _client);
        }

        UIVars _variables;
        FileSystem _files;
        IntrusivePtr<ControlClient> _client;
        SheetLibrary _sheets{_manager, &_variables};
        ControlService _service;
        int64_t _nextId = 0;
    };

    TEST_F(SheetControlTest, WithoutASheetListsEveryOneWithItsState) {
        const ControlReply reply = Read();
        const JsonView sheets = MemberOf(reply.Result(), "sheets");

        Vector<String> listed;
        for (const JsonView sheet : sheets.Items()) {
            listed.push_back(Format("{} ok={} errors={} rows={} broken={}", StringOf(sheet, "name"), BoolOf(sheet, "ok").value_or(false), IntOf(sheet, "errors").value_or(-1),
                                    IntOf(sheet, "rows").value_or(-1), IntOf(sheet, "brokenLimits").value_or(-1)));
        }
        ExpectTexts(listed, {"Broken ok=false errors=1 rows=0 broken=0", "Press ok=true errors=0 rows=3 broken=1"});
    }

    TEST_F(SheetControlTest, ASheetAnswersItsRowsWithFormulasAndLimits) {
        const ControlReply reply = Read(R"({"sheet":"Press"})");
        const JsonView result = reply.Result();
        Vector<JsonView> rows;
        for (const JsonView row : MemberOf(result, "rows").Items()) {
            rows.push_back(row);
        }
        ASSERT_EQ(rows.size(), 3u);

        EXPECT_EQ(StringOf(rows[0], "title"), "Force on the screw");
        EXPECT_FALSE(MemberOf(rows[0], "expr").IsString());
        EXPECT_FALSE(MemberOf(rows[0], "symbol").IsString());
        EXPECT_EQ(StringOf(rows[1], "symbol"), "r");

        const JsonView low = MemberOf(rows[1], "min");
        EXPECT_EQ(BoolOf(low, "ok").value_or(true), false);
        EXPECT_DOUBLE_EQ(NumberOf(low, "bound"), 20.0);

        EXPECT_EQ(StringOf(rows[2], "expr"), "force * arm");
        EXPECT_EQ(StringOf(rows[2], "unit"), "N*m");
        EXPECT_DOUBLE_EQ(NumberOf(rows[2], "value"), 10.0);
        const JsonView high = MemberOf(rows[2], "max");
        EXPECT_EQ(BoolOf(high, "ok").value_or(false), true);
        EXPECT_DOUBLE_EQ(NumberOf(high, "margin"), 10.0);
        EXPECT_DOUBLE_EQ(NumberOf(high, "factor"), 2.0);
    }

    TEST_F(SheetControlTest, ABrokenSheetAnswersItsErrorsAndNoRows) {
        const ControlReply reply = Read(R"({"sheet":"Broken"})");
        const JsonView result = reply.Result();

        EXPECT_EQ(BoolOf(result, "ok").value_or(true), false);
        EXPECT_FALSE(MemberOf(result, "rows").IsArray());
        Vector<String> errors;
        for (const JsonView error : MemberOf(result, "errors").Items()) {
            String text;
            error.ReadText(text);
            errors.push_back(text);
        }
        ASSERT_EQ(errors.size(), 1u);
        EXPECT_NE(errors[0].find("torque"), String::npos) << errors[0].c_str();
    }

    TEST_F(SheetControlTest, AnUnknownSheetNamesTheCallThatListsThem) {
        const ControlReply reply = Read(R"({"sheet":"Pres"})");

        EXPECT_EQ(reply.ErrorCode(), SheetControlErrors::kUnknownSheet);
        EXPECT_NE(reply.ErrorMessage().find("sheet_read {}"), String::npos) << reply.ErrorMessage().c_str();
    }

    TEST_F(SheetControlTest, AnExportAnswersTheTextAndReportsTheFilesItWroteAsTouched) {
        const ControlReply latex = Export(R"({"sheet":"Press"})");
        ASSERT_TRUE(latex.IsOk()) << latex.Text().data();
        EXPECT_NE(StringOf(latex.Result(), "text").find("\\begin{document}"), String::npos);
        EXPECT_FALSE(MemberOf(latex.Result(), "path").IsValid());
        EXPECT_EQ(_service.FileTouches().Size(), 0U);

        const ControlReply filled = Export(R"({"template":"assets/reports/a.md","text":"{{Press.torque}}","out":"assets/reports/b.md"})");
        ASSERT_TRUE(filled.IsOk()) << filled.Text().data();
        EXPECT_EQ(StringOf(filled.Result(), "text"), "10");
        EXPECT_EQ(StringOf(filled.Result(), "path"), "assets/reports/b.md");
        EXPECT_TRUE(StringView(ReadFile(_dir / "root" / "assets" / "reports" / "b.md")).starts_with("10\n"));
        EXPECT_EQ(_service.FileTouches().Size(), 2U);
    }

    TEST_F(SheetControlTest, AnExportThatCannotBeDoneNamesWhy) {
        EXPECT_EQ(Export("{}").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Export(R"({"sheet":"Press","template":"assets/reports/a.md"})").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Export(R"({"sheet":"Press","text":"x"})").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Export(R"({"sheet":"Pres"})").ErrorCode(), SheetControlErrors::kUnknownSheet);
        EXPECT_EQ(Export(R"({"sheet":"Broken"})").ErrorCode(), SheetControlErrors::kReportFailed);
        EXPECT_EQ(Export(R"({"template":"assets/reports/a.md","text":"{{Press.none}}"})").ErrorCode(), SheetControlErrors::kReportFailed);
    }

}  // namespace BECore::Tests
