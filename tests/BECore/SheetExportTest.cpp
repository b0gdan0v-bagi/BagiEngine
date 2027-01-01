#include <BECore/UI/UIVars.h>
#include <BECore/Values/Sheet/SheetExport.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <Common/ConfigReloadSupport.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kPress = R"(<Sheet><inputs><input name="force" value="6" unit="kN"/></inputs></Sheet>)";
        constexpr StringView kTemplate = "assets/reports/press.md";
        constexpr StringView kOutput = "assets/reports/press_filled.md";

    }  // namespace

    class SheetExportTest : public ConfigReloadFixture {
    protected:
        const char* TempPrefix() const override {
            return "sheet_export";
        }

        void WriteConfigFiles() override {
            WriteFile(_dir / "Press.xml", kPress);
        }

        void SetUp() override {
            ConfigReloadFixture::SetUp();
            _sheets.Initialize();
            MakeDirectory(_dir / "root" / "assets");
        }

        void Mount(bool overlay) {
            _files.AddContentRoot(_dir / "root");
            if (overlay) {
                ASSERT_TRUE(_files.SetContentOverlay(_dir / "overlay").has_value());
            }
            _files.Initialize();
        }

        std::expected<String, SheetExportError> Fill(StringView templatePath, Optional<StringView> text, Optional<StringView> out) {
            _written.clear();
            return FillSheetReportFile(_files, _sheets, templatePath, text, out, _written);
        }

        UIVars _variables;
        SheetLibrary _sheets{_manager, &_variables};
        FileSystem _files;
        Vector<String> _written;
    };

    TEST_F(SheetExportTest, ATemplateIsSavedFilledAndFilledAgain) {
        Mount(false);
        const auto first = Fill(kTemplate, "force {{Press.force}}\n", kOutput);
        ASSERT_TRUE(first.has_value()) << first.error().message.c_str();
        EXPECT_EQ(*first, "force 6\n");
        EXPECT_EQ(_written, (Vector<String>{String(kTemplate), String(kOutput)}));
        EXPECT_TRUE(StringView(ReadFile(_dir / "root" / kOutput)).starts_with("force 6\n<!-- ")) << "an export ends with its mark";
        EXPECT_EQ(ReadFile(_dir / "root" / kTemplate), "force {{Press.force}}\n");
        EXPECT_TRUE(IsSheetExport(_files, kOutput));
        EXPECT_FALSE(IsSheetExport(_files, kTemplate));
        const auto refill = Fill(kTemplate, std::nullopt, kOutput);
        ASSERT_TRUE(refill.has_value()) << "an earlier export is replaced: " << refill.error().message.c_str();

        const auto again = Fill(kTemplate, std::nullopt, std::nullopt);
        ASSERT_TRUE(again.has_value()) << again.error().message.c_str();
        EXPECT_EQ(*again, "force 6\n");
        EXPECT_TRUE(_written.empty());
    }

    TEST_F(SheetExportTest, AFailedFillWritesNoOutput) {
        Mount(false);
        const auto result = Fill(kTemplate, "{{Press.none}}", kOutput);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().failure, SheetExportFailure::Report);
        EXPECT_TRUE(Contains(result.error().message, "line 1: ")) << result.error().message.c_str();
        EXPECT_EQ(_written, (Vector<String>{String(kTemplate)}));
        EXPECT_FALSE(PathExists(_dir / "root" / kOutput));
    }

    TEST_F(SheetExportTest, APathOutsideTheReportsIsRefusedBeforeAnythingIsWritten) {
        Mount(false);
        const StringView refused[] = {"assets/press.md",          "config/reports/press.md",  "assets/reports/../press.md", "assets/reports\\press.md",
                                      "assets/reports/press.txt", "/assets/reports/press.md", "assets/reports/./press.md",  "assets/reports/sub./press.md"};
        for (const StringView path : refused) {
            const auto asTemplate = Fill(path, "x", std::nullopt);
            ASSERT_FALSE(asTemplate.has_value()) << String(path).c_str();
            EXPECT_EQ(asTemplate.error().failure, SheetExportFailure::InvalidParams) << String(path).c_str();
            const auto asOutput = Fill(kTemplate, "x", path);
            ASSERT_FALSE(asOutput.has_value()) << String(path).c_str();
            EXPECT_TRUE(_written.empty()) << String(path).c_str();
        }
        EXPECT_FALSE(Fill(kTemplate, "x", "assets/reports/PRESS.md").has_value());
        EXPECT_FALSE(Fill(kTemplate, "x", "assets/reports/press.tex").has_value());
        EXPECT_FALSE(PathExists(_dir / "root" / kTemplate));
        EXPECT_FALSE(Fill(kTemplate, std::nullopt, std::nullopt).has_value());
    }

    TEST_F(SheetExportTest, AFileThatIsNoExportIsNeverWrittenOver) {
        Mount(false);
        ASSERT_TRUE(Fill(kTemplate, "{{Press.force}}", kOutput).has_value());
        // A copy of an export with a placeholder added is a template again, though it keeps the mark
        const String copy = "{{Press.force}}\n" + ReadFile(_dir / "root" / kOutput);
        const StringView kept[] = {"my own notes\n", "force {{Press.force}}\n", copy};
        for (const StringView text : kept) {
            WriteFile(_dir / "root" / kOutput, text);
            const auto filled = Fill(kTemplate, "new {{Press.force}}", kOutput);
            ASSERT_FALSE(filled.has_value()) << String(text).c_str();
            EXPECT_EQ(filled.error().failure, SheetExportFailure::InvalidParams);
            EXPECT_TRUE(_written.empty()) << "a refused call saves no template either";
            EXPECT_EQ(ReadFile(_dir / "root" / kOutput), text);
        }

        const Path latex = _dir / "root" / "assets" / "reports" / "press.tex";
        WriteFile(latex, "a template of a person");
        EXPECT_FALSE(ExportSheetLatex(_files, _sheets, "Press", "assets/reports/press.tex", _written).has_value());
        EXPECT_EQ(ReadFile(latex), "a template of a person");
        // A file system that folds the case takes this spelling for the same file
        static_cast<void>(ExportSheetLatex(_files, _sheets, "Press", "assets/reports/Press.tex", _written));
        EXPECT_EQ(ReadFile(latex), "a template of a person");
    }

    TEST_F(SheetExportTest, TheOverlayTakesTheWrite) {
        WriteFile(_dir / "root" / "assets" / "reports" / "press.md", "{{Press.force}}");
        Mount(true);
        const auto result = Fill(kTemplate, "new {{Press.force}}", kOutput);
        ASSERT_TRUE(result.has_value()) << result.error().message.c_str();
        EXPECT_EQ(ReadFile(_dir / "root" / kTemplate), "{{Press.force}}");
        EXPECT_EQ(ReadFile(_dir / "overlay" / kTemplate), "new {{Press.force}}");
        EXPECT_TRUE(StringView(ReadFile(_dir / "overlay" / kOutput)).starts_with("new 6\n"));
    }

    TEST_F(SheetExportTest, ASheetIsWrittenAsLatex) {
        Mount(false);
        const auto result = ExportSheetLatex(_files, _sheets, "Press", "assets/reports/press.tex", _written);
        ASSERT_TRUE(result.has_value()) << result.error().message.c_str();
        EXPECT_TRUE(StringView(ReadFile(_dir / "root" / "assets" / "reports" / "press.tex")).starts_with(*result));
        const auto again = ExportSheetLatex(_files, _sheets, "Press", "assets/reports/press.tex", _written);
        ASSERT_TRUE(again.has_value()) << again.error().message.c_str();

        const auto unknown = ExportSheetLatex(_files, _sheets, "Pres", std::nullopt, _written);
        ASSERT_FALSE(unknown.has_value());
        EXPECT_EQ(unknown.error().failure, SheetExportFailure::UnknownSheet);
        EXPECT_FALSE(ExportSheetLatex(_files, _sheets, "Press", "assets/reports/press.md", _written).has_value());
    }

}  // namespace BECore::Tests
