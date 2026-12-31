#include <BECore/Values/Notation/NotationLatex.h>
#include <BECore/Values/Sheet/SheetEquations.h>
#include <BECore/Values/Sheet/SheetLatex.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SheetSamples.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(SheetEquationsTest, TheScrewSheetIsWrittenAsADocument) {
        const LoadedSheet sheet = ComputedSheet("Press"_intern, ScrewSheet(6));
        EXPECT_EQ(SheetToLatex(sheet), R"tex(\documentclass{article}
\usepackage{iftex}
\ifPDFTeX
  \usepackage[utf8]{inputenc}
  \usepackage[T1,T2A]{fontenc}
\else
  \usepackage{fontspec}
  \setmainfont{cmunrm.otf}[BoldFont=cmunbx.otf]
\fi
\usepackage{amsmath}
\allowdisplaybreaks

\begin{document}

\section*{Press}

\subsection*{Inputs}
\begin{tabular}{lll}
$F$ & $6\,\mathrm{kN}$ & Force on the screw \\
$d$ & $10.5\,\mathrm{mm}$ &  \\
$\mathit{lead}$ & $3\,\mathrm{mm}$ &  \\
$\mu$ & $0.12$ &  \\
$\alpha$ & $15{}^{\circ}$ &  \\
\end{tabular}

\subsection*{Formulas}

\noindent Torque on the screw
\begin{align*}
M &= \frac{F \cdot d}{2} \cdot \tan\left(\arctan\left(\frac{\mathit{lead}}{\pi \cdot d}\right) + \arctan\left(\frac{\mu}{\cos\left(\alpha\right)}\right)\right) \\
  &= \frac{6\,\mathrm{kN} \cdot 10.5\,\mathrm{mm}}{2} \cdot \tan\left(\arctan\left(\frac{3\,\mathrm{mm}}{\pi \cdot 10.5\,\mathrm{mm}}\right) + \arctan\left(\frac{0.12}{\cos\left(15{}^{\circ}\right)}\right)\right) \\
  &= 6.856\,\mathrm{N} \cdot \mathrm{m}
\end{align*}

\subsection*{Limits}
\begin{gather*}
M \le 11\,\mathrm{N} \cdot \mathrm{m} \quad \text{margin } 4.144\,\mathrm{N} \cdot \mathrm{m},\ \text{factor } 1.605
\end{gather*}

\end{document}
)tex");
    }

    TEST(SheetEquationsTest, ABrokenLimitIsWrittenWithTheRelationThatHolds) {
        SheetDocument document = ScrewSheet(12);
        document.inputs[1].min = "20";
        const LoadedSheet sheet = ComputedSheet("Press"_intern, document);
        const Vector<SheetEquation> equations = BuildSheetEquations(sheet.document, Span<const SheetRow>(sheet.rows.data(), sheet.rows.size()));
        const SheetLimitEquation& max = Require(equations.back().max);
        EXPECT_FALSE(max.ok);
        EXPECT_EQ(WriteLatex(max.relation), R"(M > 11\,\mathrm{N} \cdot \mathrm{m})");
        const SheetLimitEquation& min = Require(equations[1].min);
        EXPECT_FALSE(min.ok);
        EXPECT_EQ(WriteLatex(min.relation), R"(d < 20\,\mathrm{mm})");
        EXPECT_TRUE(Contains(SheetToLatex(sheet), "\\text{margin }")) << SheetToLatex(sheet).c_str();
    }

    TEST(SheetEquationsTest, PercentAndDegreesAreSetAndNotReadAsCommands) {
        SheetDocument document;
        document.inputs = {SheetInputOf("loss", 5, "%"), SheetInputOf("angle", 30, "deg")};
        const String text = SheetToLatex(ComputedSheet("Units"_intern, document));
        EXPECT_TRUE(Contains(text, R"($\mathit{loss}$ & $5\,\%$)")) << text.c_str();
        EXPECT_TRUE(Contains(text, R"($\mathit{angle}$ & $30{}^{\circ}$)")) << text.c_str();
    }

    TEST(SheetEquationsTest, NoTextOfAFileIsReadAsACommand) {
        SheetDocument document;
        document.inputs = {SheetInputOf("a", 1)};
        document.inputs[0].title = "50% of #1 & $x_{2}^~ \\input{y}\nσ Привет";
        const String text = SheetToLatex(ComputedSheet("A_b"_intern, document));
        EXPECT_TRUE(Contains(text, R"(50\% of \#1 \& \$x\_\{2\}\textasciicircum{}\textasciitilde{} \textbackslash{}input\{y\} \ensuremath{\sigma} Привет)")) << text.c_str();
        EXPECT_TRUE(Contains(text, R"(\section*{A\_b})")) << text.c_str();
    }

    TEST(SheetEquationsTest, AComparisonIsFencedOnTheRightOfTheEquation) {
        SheetDocument document;
        document.inputs = {SheetInputOf("a", 1)};
        document.formulas = {SheetFormulaOf("x", "a < 2")};
        const Vector<SheetEquation> equations = BuildSheetEquations(document, {});
        EXPECT_EQ(WriteLatex(Require(equations[1].equation)), R"(x = \left(a < 2\right))");
    }

    TEST(SheetEquationsTest, ASheetWithErrorsKeepsItsSymbolsAndEquationsAndSaysWhichRowIsWrong) {
        SheetDocument document;
        document.inputs = {SheetInputOf("sigma_max", 1, "MPa")};
        document.inputs[0].symbol = "\\bad";
        document.formulas = {SheetFormulaOf("y", "sigma_max * 2", "N"), SheetFormulaOf("z", "nothing +")};
        const auto computed = EvaluateSheet(document);
        ASSERT_FALSE(computed.has_value());
        Vector<int32_t> rows;
        for (const SheetError& error : computed.error()) {
            rows.push_back(error.row);
        }
        EXPECT_EQ(rows, (Vector<int32_t>{0, 2, 1}));

        const Vector<SheetEquation> equations = BuildSheetEquations(document, {});
        ASSERT_EQ(equations.size(), 3U);
        EXPECT_EQ(WriteLatex(equations[0].symbol), R"(\sigma_{\mathrm{max}})");
        EXPECT_EQ(WriteLatex(Require(equations[1].equation)), R"(y = \sigma_{\mathrm{max}} \cdot 2)");
        EXPECT_FALSE(equations[1].numbers.has_value());
        EXPECT_FALSE(equations[2].equation.has_value());
    }

}  // namespace BECore::Tests
