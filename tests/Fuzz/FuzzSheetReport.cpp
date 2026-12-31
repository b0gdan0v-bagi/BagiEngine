#include <BECore/Values/Notation/NotationLatex.h>
#include <BECore/Values/Notation/NotationSymbol.h>
#include <BECore/Values/Sheet/SheetReport.h>
#include <Fuzz/FuzzTargets.h>

namespace BECore::Fuzz {

    namespace {

        /// One sheet with every kind of row a form reads, and one with errors
        Vector<LoadedSheet> Sheets() {
            SheetDocument document;
            SheetInput force;
            force.name = "force";
            force.value = 6.0;
            force.unit = "kN";
            force.min = "1";
            document.inputs = {force};
            SheetFormula torque;
            torque.name = "torque";
            torque.expr = "force * 0.00105";
            torque.unit = "kN";
            torque.max = "11";
            document.formulas = {torque};

            LoadedSheet press{.name = "Press"_intern};
            auto computed = EvaluateSheet(document);
            FUZZ_CHECK(computed.has_value());
            press.rows = std::move(*computed);
            press.document = std::move(document);
            LoadedSheet broken{.name = "Broken"_intern, .errors = {{"a mistake", 0}}};
            return {std::move(broken), std::move(press)};
        }

    }  // namespace

    void FuzzSheetReport(const uint8_t* data, size_t size) {
        const StringView text(reinterpret_cast<const char*>(data), size);
        const Vector<LoadedSheet> sheets = Sheets();
        for (const SheetReportFormat format : {SheetReportFormat::Latex, SheetReportFormat::Markdown}) {
            const auto filled = FillSheetReport(text, format, Span<const LoadedSheet>(sheets.data(), sheets.size()));
            if (!filled.has_value()) {
                FUZZ_CHECK(!filled.error().empty() && filled.error().size() <= SheetReportLimits::kMaxProblems + 1);
                continue;
            }
            FUZZ_CHECK(filled->size() <= SheetReportLimits::kMaxOutputBytes);
            if (text.find("{{") == StringView::npos) {
                FUZZ_CHECK(StringView(*filled) == text);
            }
        }

        const auto symbol = ParseSymbol(text);
        if (!symbol.has_value()) {
            FUZZ_CHECK(!symbol.error().empty());
            return;
        }
        // Nothing of the text is a command: the writer's own are all a symbol has
        FUZZ_CHECK(text.size() <= SymbolLimits::kMaxTextBytes);
        FUZZ_CHECK(!WriteLatex(*symbol).empty());
    }

}  // namespace BECore::Fuzz
