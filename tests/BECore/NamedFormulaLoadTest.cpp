// The `<formulas>` element of a document (Values/Formulas) and the scope it lands in: the values and scripts that read its names, the load errors and the three formats.

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/NamedFormulaTestTypes.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Values/Effects/WriteTargets.h>
#include <BECore/Values/Programs/ProgramCompiler.h>
#include <BECore/Values/ValueLinkScope.h>
#include <Common/Printers.h>
#include <Common/TestText.h>
#include <Generated/NamedFormulaTestTypes.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace NamedFormulaData;

    namespace {

        constexpr StringView kState = "State";
        constexpr StringView kDocumentName = "rules/score.xml";
        constexpr StringView kDocumentSuffix = "(document 'rules/score.xml')";
        constexpr StringView kContext = R"(<context total="NamedFormulaTotal"/>)";
        constexpr StringView kCapped = R"x(<formulas><formula name="capped" expr="min(total.raw, total.cap)"/></formulas>)x";
        /// The score rounded up to tens, the capped value read by its name and written out
        constexpr StringView kScore = R"x(<score expr="select(capped % 10 == 0, capped, capped + 10 - capped % 10)"/>)x";
        constexpr StringView kRepeated = R"(<repeated expr="select(min(total.raw, total.cap) % 10 == 0, min(total.raw, total.cap), )"
                                         R"x(min(total.raw, total.cap) + 10 - min(total.raw, total.cap) % 10)"/>)x";

        String ReportsOf(const IDeserializer& reader) {
            String out;
            for (const Vector<DeserializeError>* list : {&reader.GetErrors(), &reader.GetWarnings()}) {
                for (const DeserializeError& report : *list) {
                    AppendFormat(out, "{}: {}\n", report.path, report.errorMessage);
                }
            }
            return out;
        }

        template <typename Struct>
        String Read(IDeserializer& reader, Struct& target) {
            EXPECT_TRUE(reader.BeginObject(kState));
            target.Deserialize(reader);
            reader.EndObject();
            return ReportsOf(reader);
        }

        /// Loads the whole text @p xml into @p target; the caller has the link scope open. Every error and warning, one text
        template <typename Struct>
        String LoadDocument(StringView xml, Struct& target) {
            XmlDeserializer reader;
            reader.SetDiagnostics(DiagnosticsMode::Warn);
            reader.SetStrictValues(true);
            EXPECT_TRUE(reader.LoadFromString(xml)) << String(xml).c_str();
            return Read(reader, target);
        }

        template <typename Struct>
        String LoadXml(StringView children, Struct& target) {
            return LoadDocument(Format("<root><State>{}</State></root>", children), target);
        }

        template <typename Struct>
        String SaveXml(const Struct& value) {
            XmlSerializer serializer;
            if (serializer.BeginObject(kState)) {
                value.Serialize(serializer);
                serializer.EndObject();
            }
            return serializer.SaveToString();
        }

        struct Totals {
            NamedFormulaTotal total;
            Context context;

            explicit Totals(const ContextDecl& declaration) : context(declaration) {
                context.SetMutable(0, total);
            }

            Totals(const Totals&) = delete;
            Totals& operator=(const Totals&) = delete;
        };

        /// `score` and `repeated` of a loaded document are the same numbers over every state, those of the C++ rule
        void ExpectTheScoreOfTheRule(const NamedFormulaDocument& document) {
            Totals totals(document.context);
            for (const auto& [raw, cap] : {Pair<int32_t, int32_t>{0, 0}, {37, 100}, {40, 100}, {137, 100}, {95, 95}, {-13, 5}, {2147483647, 2147483647}}) {
                totals.total.raw = raw;
                totals.total.cap = cap;
                EXPECT_EQ(document.score.Evaluate(totals.context), document.repeated.Evaluate(totals.context)) << raw << " capped at " << cap;
            }
            totals.total.raw = 137;
            totals.total.cap = 95;
            EXPECT_EQ(document.score.Evaluate(totals.context), 100);
        }

        /// A load whose `<formulas>` must be refused: one report holds @p path, @p part and the document's name, nothing is installed and no program is made
        void ExpectRefused(StringView formulas, StringView path, StringView part) {
            const ValueLinkScope scope(kDocumentName);
            NamedFormulaDocument document;
            const size_t pooled = ProgramPool::Count();
            const String reports = LoadXml(Format("{}{}", kContext, formulas), document);
            EXPECT_TRUE(Contains(reports, path)) << reports.c_str();
            EXPECT_TRUE(Contains(reports, part)) << reports.c_str();
            EXPECT_TRUE(Contains(reports, kDocumentSuffix)) << reports.c_str();
            EXPECT_TRUE(document.formulas.Entries().empty()) << reports.c_str();
            EXPECT_EQ(ValueLinkScope::Formulas(), nullptr) << reports.c_str();
            EXPECT_EQ(ProgramPool::Count(), pooled) << reports.c_str();
        }

    }  // namespace

    TEST(NamedFormulaLoadTest, AValueUsedTwiceComputesTheBitsOfTheRepeatedText) {
        const ValueLinkScope scope(kDocumentName);
        NamedFormulaDocument document;
        const String reports = LoadXml(Format("{}{}{}{}", kContext, kCapped, kScore, kRepeated), document);
        ASSERT_TRUE(reports.empty()) << reports.c_str();
        ASSERT_EQ(document.score.Kind(), ValueKind::Program);
        const Span<const Instruction> code = ProgramPool::Get(document.score.Id()).Code();
        EXPECT_EQ(std::count_if(code.begin(), code.end(), [](const Instruction& ins) { return ins.op == Opcode::MinInt32; }), 1);
        ExpectTheScoreOfTheRule(document);
    }

    TEST(NamedFormulaLoadTest, AFormulaMayReadALaterOne) {
        const ValueLinkScope scope(kDocumentName);
        NamedFormulaDocument document;
        const String reports = LoadXml(Format(R"({}<formulas><formula name="next" expr="base + 1"/><formula name="base" expr="total.raw"/></formulas><score expr="next"/>)", kContext), document);
        ASSERT_TRUE(reports.empty()) << reports.c_str();
        Totals totals(document.context);
        totals.total.raw = 4;
        EXPECT_EQ(document.score.Evaluate(totals.context), 5);
    }

    TEST(NamedFormulaLoadTest, ACycleAndAnUnknownNameAreLoadErrorsThatNameTheDocument) {
        // Nothing reads these formulas
        ExpectRefused(R"(<formulas><formula name="a" expr="b"/><formula name="b" expr="a"/></formulas>)", "formulas: ", "the named formulas make a cycle: a -> b -> a");
        ExpectRefused(R"(<formulas><formula name="a" expr="total.raw + nope"/></formulas>)", "formulas: ", "named formula 'a', column 13: unknown name 'nope'");

        const ValueLinkScope scope(kDocumentName);
        NamedFormulaDocument document;
        const String reports = LoadXml(Format(R"({}{}<score expr="capped + nope"/>)", kContext, kCapped), document);
        EXPECT_TRUE(Contains(reports, "score.expr: column 10: unknown name 'nope'")) << reports.c_str();
        EXPECT_TRUE(Contains(reports, kDocumentSuffix)) << reports.c_str();
        EXPECT_EQ(document.score, Value<int32_t>(-1));
    }

    TEST(NamedFormulaLoadTest, ARefusedElementInstallsNothing) {
        ExpectRefused(R"(<formulas><formula name="good" expr="total.raw"/><formula name="" expr="1"/></formulas>)", "formulas[1].name: ", "needs a name");
        ExpectRefused(R"(<formulas><formula name="a.b" expr="1"/></formulas>)", "formulas[0].name: ", "cannot name a formula");
        ExpectRefused(R"(<formulas><formula expr="1"/></formulas>)", "formulas[0].name: ", "needs a name");
        ExpectRefused(R"(<formulas><formula name="good" expr="total.raw"/><formula name="bare"/></formulas>)", "formulas[1].expr: ", "'bare' needs its text");
        ExpectRefused(R"(<formulas><formula name="twice" expr="1"/><formula name="twice" expr="2"/></formulas>)", "formulas[1].name: ", "already");
        ExpectRefused(R"(<formulas><formula name="total" expr="1"/></formulas>)", "formulas: ", "'total' is a level");
        ExpectRefused(R"(<formulas><formula name="good" expr="total.raw"/><formula name="bad" expr="good +"/></formulas>)", "formulas: ", "named formula 'bad', column 7: ");

        String many = "<formulas>";
        for (size_t i = 0; i <= kMaxNamedFormulas; ++i) {
            AppendFormat(many, R"(<formula name="f{}" expr="1"/>)", i);
        }
        many += "</formulas>";
        ExpectRefused(many, "formulas[64].name: ", "too many");

        // What a refused element declared is no name of the values after it
        const ValueLinkScope scope(kDocumentName);
        NamedFormulaDocument document;
        const size_t pooled = ProgramPool::Count();
        const String reports = LoadXml(Format(R"({}<formulas><formula name="good" expr="total.raw"/><formula name="bad" expr="nope"/></formulas><score expr="good + 1"/>)", kContext), document);
        EXPECT_TRUE(Contains(reports, "unknown name 'good'")) << reports.c_str();
        EXPECT_EQ(ProgramPool::Count(), pooled);
    }

    TEST(NamedFormulaLoadTest, TheElementComesAfterTheContextAndOnce) {
        {
            const ValueLinkScope scope(kDocumentName);
            NamedFormulaEarlyDocument early;
            const String reports = LoadXml(Format("{}{}", kContext, kCapped), early);
            EXPECT_TRUE(Contains(reports, "formulas: No context is declared")) << reports.c_str();
            EXPECT_TRUE(Contains(reports, kDocumentSuffix)) << reports.c_str();
            EXPECT_TRUE(early.formulas.Entries().empty());
            EXPECT_EQ(ValueLinkScope::Formulas(), nullptr);
        }
        {
            NamedFormulaDocument unscoped;
            const String reports = LoadXml(Format("{}{}", kContext, kCapped), unscoped);
            EXPECT_TRUE(Contains(reports, "formulas: ")) << reports.c_str();
            EXPECT_TRUE(unscoped.formulas.Entries().empty());
        }
        const ValueLinkScope scope(kDocumentName);
        NamedFormulaDocument first;
        ASSERT_TRUE(LoadXml(Format("{}{}", kContext, kCapped), first).empty());
        NamedFormulaDocument second;
        const String reports = LoadXml(R"(<formulas><formula name="other" expr="1"/></formulas>)", second);
        EXPECT_TRUE(Contains(reports, "already declares named formulas")) << reports.c_str();
        EXPECT_TRUE(second.formulas.Entries().empty());
        ASSERT_NE(ValueLinkScope::Formulas(), nullptr);
        EXPECT_NE(ValueLinkScope::Formulas()->Find("capped"), nullptr);
        EXPECT_EQ(ValueLinkScope::Formulas()->Find("other"), nullptr);
    }

    TEST(NamedFormulaLoadTest, ALoadedDocumentSavesAndLoadsAgainInXmlAndBinary) {
        NamedFormulaDocument first;
        {
            const ValueLinkScope scope(kDocumentName);
            const String reports = LoadXml(
                Format(R"x({}<formulas><formula name="capped" expr="min(total.raw, total.cap)"/><formula name="raw" expr="total.raw"/></formulas>{}<repeated expr="raw"/>)x", kContext, kScore), first);
            ASSERT_TRUE(reports.empty()) << reports.c_str();
        }
        // A name that is one field is saved as the read of it, a program as the text that names the formula
        const String saved = SaveXml(first);
        EXPECT_TRUE(Contains(saved, R"x(<formula name="capped" expr="min(total.raw, total.cap)" />)x")) << saved.c_str();
        EXPECT_TRUE(Contains(saved, R"(<repeated from="total.raw" />)")) << saved.c_str();
        EXPECT_TRUE(Contains(saved, R"(<score expr="select(capped)")) << saved.c_str();

        {
            const ValueLinkScope scope(kDocumentName);
            NamedFormulaDocument again;
            const String reports = LoadDocument(saved, again);
            ASSERT_TRUE(reports.empty()) << reports.c_str();
            EXPECT_EQ(again.score, first.score);
            EXPECT_EQ(again.repeated, first.repeated);
            EXPECT_EQ(again.formulas.Entries().size(), 2U);
        }

        BinarySerializer serializer;
        if (serializer.BeginObject(kState)) {
            first.Serialize(serializer);
            serializer.EndObject();
        }
        const ValueLinkScope scope(kDocumentName);
        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromBuffer(serializer.GetData()));
        NamedFormulaDocument binary;
        const String reports = Read(reader, binary);
        ASSERT_TRUE(reports.empty()) << reports.c_str();
        EXPECT_EQ(binary.score, first.score);
        EXPECT_EQ(binary.repeated, first.repeated);
        EXPECT_EQ(binary.formulas.Entries().size(), 2U);
    }

    TEST(NamedFormulaLoadTest, JsonReadsTheListForm) {
        const StringView text(R"x({"context": [{"name": "total", "type": "NamedFormulaTotal"}], "formulas": [{"name": "capped", "expr": "min(total.raw, total.cap)"}],
                                          "score": {"expr": "capped + 1"}})x");
        const ValueLinkScope scope(kDocumentName);
        NamedFormulaDocument document;
        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(text));
        document.Deserialize(reader);
        ASSERT_FALSE(reader.HasErrors()) << ReportsOf(reader).c_str();
        Totals totals(document.context);
        totals.total.raw = 8;
        totals.total.cap = 5;
        EXPECT_EQ(document.score.Evaluate(totals.context), 6);
    }

    TEST(NamedFormulaLoadTest, ASetWithNoFormulaSavesNothing) {
        const NamedFormulaDocument document;
        const String saved = SaveXml(document);
        EXPECT_FALSE(Contains(saved, "formulas")) << saved.c_str();
    }

    TEST(NamedFormulaLoadTest, AScriptReadsANameAndSeesAWriteOfAnEarlierStatement) {
        WriteTargets targets;
        ASSERT_TRUE(targets.Allow("total"));
        ValueLinkScope scope(kDocumentName);
        scope.UseWriteTargets(targets);
        NamedFormulaScriptDocument document;
        const String reports =
            LoadXml(Format(R"({}<formulas><formula name="doubled" expr="total.raw * 2"/></formulas><onScore script="total.raw = 5; total.result = doubled + 1;"/>)", kContext), document);
        ASSERT_TRUE(reports.empty()) << reports.c_str();
        Totals totals(document.context);
        totals.total.raw = 100;
        EmitBufferStorage<1> storage;
        static_cast<void>(document.onScore.Run(totals.context, storage.Buffer()));
        EXPECT_EQ(totals.total.result, 11);
    }

    TEST(NamedFormulaLoadTest, TheFormulasAreSeenWhereTheirContextIs) {
        const ValueLinkScope document(kDocumentName);
        NamedFormulaDocument loaded;
        ASSERT_TRUE(LoadXml(Format("{}{}", kContext, kCapped), loaded).empty());
        const NamedFormulas* const declared = ValueLinkScope::Formulas();
        ASSERT_NE(declared, nullptr);
        {
            // A scope around one field, as an editor opens it
            const ValueLinkScope field(kDocumentName);
            EXPECT_EQ(ValueLinkScope::Formulas(), declared);
            NamedFormulaDocument changed;
            const String reports = LoadXml(R"(<score expr="capped + 1"/>)", changed);
            EXPECT_TRUE(reports.empty()) << reports.c_str();
            EXPECT_EQ(changed.score.Kind(), ValueKind::Program);
        }
        {
            const ValueLinkScope code(loaded.context);
            EXPECT_EQ(ValueLinkScope::Formulas(), nullptr);
        }
        {
            const ValueLinkScope other(kDocumentName);
            ASSERT_TRUE(ValueLinkScope::Declare(loaded.context).has_value());
            EXPECT_EQ(ValueLinkScope::Formulas(), nullptr);
        }
        EXPECT_EQ(ValueLinkScope::Formulas(), declared);
    }

}  // namespace BECore::Tests
