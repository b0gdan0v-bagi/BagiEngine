#include <BECore/Control/ControlService.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Games/ReplayFile.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kHeaderLine = R"({"replay":1,"app":"Dice","engine":"0.1.5"})";
        constexpr StringView kResetLine = R"({"op":"reset","params":{"seed":7},"gap":{"frames":0,"seconds":0.0}})";

        String Lines(std::initializer_list<StringView> lines) {
            String text;
            for (const StringView line : lines) {
                AppendFormat(text, "{}\n", line);
            }
            return text;
        }

        /// The error of a text that has to be refused
        ReplayError Refused(StringView text) {
            const auto parsed = ParseReplay(text);
            EXPECT_FALSE(parsed.has_value()) << "the text was accepted";
            return parsed ? ReplayError{} : parsed.error();
        }

        ReplayEntry MakeEntry(ReplayOp op, StringView params, Optional<StringView> outcome, uint64_t frames, double seconds) {
            ReplayEntry entry;
            entry.op = op;
            entry.params = String(params);
            if (outcome) {
                entry.outcome = String(*outcome);
            }
            entry.gap = ReplayGap{frames, seconds};
            return entry;
        }

    }  // namespace

    TEST(ReplayFileTest, ARecordedSessionReadsBackAsWritten) {
        const ReplayHeader header{"Dice", "0.1.5", "a short game"};
        const Vector<ReplayEntry> entries = {
            MakeEntry(ReplayOp::Reset, R"({"seed":42})", std::nullopt, 0, 0.0),
            MakeEntry(ReplayOp::Action, R"({"type":"roll"})", StringView(R"({"value":4})"), 3, 0.05),
            MakeEntry(ReplayOp::State, R"({"counter":9})", std::nullopt, 120, 2.0),
        };
        String text;
        AppendFormat(text, "{}\n", FormatReplayHeader(header));
        for (const ReplayEntry& entry : entries) {
            AppendFormat(text, "{}\n", FormatReplayEntry(entry));
        }

        const auto parsed = ParseReplay(text);

        ASSERT_TRUE(parsed.has_value()) << DescribeReplayError(parsed.error()).c_str();
        EXPECT_EQ(parsed->header.app, header.app);
        EXPECT_EQ(parsed->header.engine, header.engine);
        EXPECT_EQ(parsed->header.title, header.title);
        ASSERT_EQ(parsed->entries.size(), entries.size());
        for (size_t i = 0; i < entries.size(); ++i) {
            EXPECT_EQ(parsed->entries[i].op, entries[i].op) << i;
            EXPECT_EQ(parsed->entries[i].params, entries[i].params) << i;
            EXPECT_EQ(parsed->entries[i].outcome, entries[i].outcome) << i;
            EXPECT_EQ(parsed->entries[i].gap, entries[i].gap) << i;
            EXPECT_EQ(parsed->entries[i].line, i + 2) << i;
        }
    }

    TEST(ReplayFileTest, LinesAreWrittenInAFixedOrderWithoutANewline) {
        const ReplayEntry entry = MakeEntry(ReplayOp::Action, R"({"a":1,"type":"roll"})", StringView(R"({"value":4})"), 3, 0.5);

        EXPECT_EQ(FormatReplayEntry(entry), R"({"op":"action","params":{"a":1,"type":"roll"},"outcome":{"value":4},"gap":{"frames":3,"seconds":0.5}})");
        EXPECT_EQ(FormatReplayHeader(ReplayHeader{"Dice", "0.1.5", ""}), kHeaderLine);
        EXPECT_EQ(FormatReplayHeader(ReplayHeader{"Dice", "0.1.5", "x"}), R"({"replay":1,"app":"Dice","engine":"0.1.5","title":"x"})");
    }

    TEST(ReplayFileTest, EveryShapeOfALineIsTheBytesTheFormatHasAlwaysHad) {
        const ReplayHeader titled{"Di\"ce", "0.1.5", "caf\xC3\xA9 \\ \xFF end\n"};
        const ReplayEntry nested = MakeEntry(ReplayOp::Action, R"({"type":"roll","z":[1,2.5,{"a":"x\ty","b":null}]})", StringView(R"({"big":9223372036854775808,"value":-4})"), 120, 2.0);

        const Vector<String> lines = {FormatReplayHeader(titled), FormatReplayEntry(MakeEntry(ReplayOp::Reset, R"({"seed":8})", std::nullopt, 0, 0.0)),
                                      FormatReplayEntry(MakeEntry(ReplayOp::State, R"({})", std::nullopt, 7, 0.1)),
                                      FormatReplayEntry(MakeEntry(ReplayOp::Action, R"({"type":"roll"})", StringView(R"({})"), 3, 0.30000000000000004)), FormatReplayEntry(nested)};

        ExpectTexts(lines,
                    {R"json({"replay":1,"app":"Di\"ce","engine":"0.1.5","title":"café \\ � end\n"})json", R"json({"op":"reset","params":{"seed":8},"gap":{"frames":0,"seconds":0.0}})json",
                     R"json({"op":"state","params":{},"gap":{"frames":7,"seconds":0.1}})json",
                     R"json({"op":"action","params":{"type":"roll"},"outcome":{},"gap":{"frames":3,"seconds":0.30000000000000004}})json",
                     R"json({"op":"action","params":{"type":"roll","z":[1,2.5,{"a":"x\ty","b":null}]},"outcome":{"big":9223372036854775808,"value":-4},"gap":{"frames":120,"seconds":2.0}})json"});
    }

    TEST(ReplayFileTest, ASecondEntryAppendedToAKeptScratchAllocatesNothing) {
        const ReplayEntry entry = MakeEntry(ReplayOp::Action, R"({"type":"roll","a":[1,2]})", StringView(R"({"value":4})"), 3, 0.5);
        String scratch;
        AppendReplayEntry(scratch, entry);  // grows the scratch
        const String first = scratch;
        scratch.clear();

        ExpectNoAllocations([&] { AppendReplayEntry(scratch, entry); });

        EXPECT_EQ(scratch, first);
    }

    TEST(ReplayFileTest, TheLineWrittenFromAViewIsTheLineOfTheTexts) {
        const JsonDoc params(R"({"type":"roll","a":[1,2]})");
        const ReplayEntry entry = MakeEntry(ReplayOp::Action, R"({"type":"roll","a":[1,2]})", StringView(R"({"value":4})"), 3, 0.5);
        String scratch;
        AppendReplayEntry(scratch, ReplayOp::Action, params.Root(), StringView(R"({"value":4})"), entry.gap);  // grows the scratch
        const String first = scratch;
        scratch.clear();

        ExpectNoAllocations([&] { AppendReplayEntry(scratch, ReplayOp::Action, params.Root(), StringView(R"({"value":4})"), entry.gap); });

        EXPECT_EQ(first, FormatReplayEntry(entry));
        EXPECT_EQ(scratch, first);
    }

    TEST(ReplayFileTest, ATextWithNewlinesAndQuotesStaysOnOneLine) {
        const ReplayHeader header{"Di\"ce", "0.1.5", "two\nlines"};

        const String line = FormatReplayHeader(header);

        EXPECT_EQ(line.find('\n'), String::npos);
        const auto parsed = ParseReplay(Lines({StringView(line.c_str(), line.size()), kResetLine}));
        ASSERT_TRUE(parsed.has_value());
        EXPECT_EQ(parsed->header.app, header.app);
        EXPECT_EQ(parsed->header.title, header.title);
    }

    TEST(ReplayFileTest, BlankLinesAreSkippedAndKeepTheirNumbers) {
        const auto parsed = ParseReplay(Lines({"", kHeaderLine, "   ", kResetLine, ""}));

        ASSERT_TRUE(parsed.has_value());
        ASSERT_EQ(parsed->entries.size(), 1u);
        EXPECT_EQ(parsed->entries[0].line, 4u);
    }

    TEST(ReplayFileTest, AFileFromWindowsAndWithoutAFinalNewlineReads) {
        String text;
        AppendFormat(text, "{}\r\n{}", kHeaderLine, kResetLine);

        const auto parsed = ParseReplay(text);

        ASSERT_TRUE(parsed.has_value());
        EXPECT_EQ(parsed->entries.size(), 1u);
    }

    TEST(ReplayFileTest, AFileWithOnlyAHeaderHasNoEntries) {
        const auto parsed = ParseReplay(Lines({kHeaderLine}));

        ASSERT_TRUE(parsed.has_value());
        EXPECT_TRUE(parsed->entries.empty());
    }

    TEST(ReplayFileTest, AnUnknownVersionIsRefusedAtLineOne) {
        const ReplayError error = Refused(Lines({R"({"replay":2,"app":"Dice","engine":"9.9.9"})", kResetLine}));

        EXPECT_EQ(error.line, 1u);
        EXPECT_NE(error.message.find("unknown replay version 2"), String::npos) << error.message.c_str();
    }

    TEST(ReplayFileTest, AnEmptyFileAndAFileWithoutAHeaderAreRefused) {
        EXPECT_EQ(Refused("").line, 1u);
        EXPECT_EQ(Refused("\n\n").line, 1u);
        const ReplayError error = Refused(Lines({kResetLine}));
        EXPECT_EQ(error.line, 1u);
        EXPECT_NE(error.message.find("header"), String::npos) << error.message.c_str();
    }

    TEST(ReplayFileTest, EveryBadHeaderNamesItsLine) {
        EXPECT_EQ(Refused(Lines({"", R"({"replay":"1","app":"Dice","engine":"0"})"})).line, 2u);
        EXPECT_EQ(Refused(Lines({R"({"replay":1,"engine":"0"})"})).line, 1u);
        EXPECT_EQ(Refused(Lines({R"({"replay":1,"app":"Dice"})"})).line, 1u);
        EXPECT_EQ(Refused(Lines({R"({"replay":1,"app":"Dice","engine":"0","title":5})"})).line, 1u);
        EXPECT_EQ(Refused(Lines({R"({"replay":1,"app":"Dice","engine":"0","extra":5})"})).line, 1u);
    }

    TEST(ReplayFileTest, TheHeaderKeyOfAnEarlierEngineIsRefused) {
        const ReplayError error = Refused(Lines({R"({"replay":1,"engine":"0","game":"Dice"})"}));

        EXPECT_EQ(error.line, 1u);
        EXPECT_NE(error.message.find("'game'"), String::npos) << error.message.c_str();
    }

    TEST(ReplayFileTest, ALineThatIsNotAnObjectIsRefused) {
        EXPECT_EQ(Refused(Lines({kHeaderLine, "[1,2]"})).line, 2u);
        EXPECT_EQ(Refused(Lines({kHeaderLine, "7"})).line, 2u);
        EXPECT_EQ(Refused(Lines({kHeaderLine, kResetLine, "{not json"})).line, 3u);
        EXPECT_EQ(Refused(Lines({"[]"})).line, 1u);
    }

    TEST(ReplayFileTest, ATextThatIsNotJsonCarriesTheMessageOfTheTape) {
        const ReplayError error = Refused(Lines({kHeaderLine, kResetLine, "{not json"}));

        EXPECT_EQ(error.line, 3u);
        EXPECT_EQ(error.message.find("not JSON: "), 0u) << error.message.c_str();
    }

    TEST(ReplayFileTest, ALineWithBlanksReadsAndIsWrittenBackCompact) {
        constexpr StringView kSpaced = R"( { "op" : "action" , "params" : { "type" : "roll" , "n" : [ 1 , 2 ] } , "outcome" : { "v" : 4 } , "gap" : { "frames" : 3 , "seconds" : 0.5 } } )";

        const auto parsed = ParseReplay(Lines({kHeaderLine, kResetLine, kSpaced}));

        ASSERT_TRUE(parsed.has_value()) << DescribeReplayError(parsed.error()).c_str();
        const ReplayEntry& entry = parsed->entries[1];
        EXPECT_EQ(entry.params, R"({"type":"roll","n":[1,2]})");
        EXPECT_EQ(entry.outcome, String(R"({"v":4})"));
        EXPECT_EQ(FormatReplayEntry(entry), R"({"op":"action","params":{"type":"roll","n":[1,2]},"outcome":{"v":4},"gap":{"frames":3,"seconds":0.5}})");
    }

    TEST(ReplayFileTest, OfTwoEqualKeysTheFirstCountsWhenTheParamsAreRead) {
        const auto parsed = ParseReplay(Lines({kHeaderLine, R"({"op":"reset","params":{"seed":1,"seed":2},"gap":{"frames":0,"seconds":0}})"}));

        ASSERT_TRUE(parsed.has_value()) << DescribeReplayError(parsed.error()).c_str();
        const JsonDoc params(StringView(parsed->entries[0].params.c_str(), parsed->entries[0].params.size()));
        const Optional<JsonView> seed = params.Root().Find("seed");
        ASSERT_TRUE(seed.has_value());
        EXPECT_EQ(seed->AsInt64(), 1);
    }

    TEST(ReplayFileTest, AnEscapeInParamsIsWrittenBackAsTheWriterEscapesIt) {
        const auto parsed = ParseReplay(Lines({kHeaderLine, R"({"op":"reset","params":{"k\u0041":"a\u0062\n"},"gap":{"frames":0,"seconds":0}})"}));

        ASSERT_TRUE(parsed.has_value()) << DescribeReplayError(parsed.error()).c_str();
        EXPECT_EQ(parsed->entries[0].params, R"({"kA":"ab\n"})");
    }

    TEST(ReplayFileTest, AnUnknownOpIsRefusedWithItsName) {
        const ReplayError error = Refused(Lines({kHeaderLine, kResetLine, R"({"op":"undo","params":{},"gap":{"frames":0,"seconds":0}})"}));

        EXPECT_EQ(error.line, 3u);
        EXPECT_NE(error.message.find("undo"), String::npos) << error.message.c_str();
    }

    TEST(ReplayFileTest, AMissingOrMistypedMemberIsRefusedAtItsLine) {
        constexpr StringView kBadEntries[] = {
            R"({"params":{},"gap":{"frames":0,"seconds":0}})",
            R"({"op":1,"params":{},"gap":{"frames":0,"seconds":0}})",
            R"({"op":"action","gap":{"frames":0,"seconds":0}})",
            R"({"op":"action","params":[],"gap":{"frames":0,"seconds":0}})",
            R"({"op":"action","params":{}})",
            R"({"op":"action","params":{},"gap":5})",
            R"({"op":"action","params":{},"gap":{"seconds":0}})",
            R"({"op":"action","params":{},"gap":{"frames":1.5,"seconds":0}})",
            R"({"op":"action","params":{},"gap":{"frames":"1","seconds":0}})",
            R"({"op":"action","params":{},"gap":{"frames":1}})",
            R"({"op":"action","params":{},"gap":{"frames":1,"seconds":"0"}})",
            R"({"op":"action","params":{},"gap":{"frames":0,"seconds":0},"note":"x"})",
        };
        for (const StringView bad : kBadEntries) {
            const ReplayError error = Refused(Lines({kHeaderLine, kResetLine, bad}));
            EXPECT_EQ(error.line, 3u) << String(bad).c_str();
        }
    }

    TEST(ReplayFileTest, ANegativeOrImpossibleGapIsRefused) {
        constexpr StringView kBadGaps[] = {
            R"({"frames":-1,"seconds":0})",
            R"({"frames":1,"seconds":-0.5})",
            R"({"frames":0,"seconds":0.5})",
            R"({"frames":1,"seconds":1e999})",
        };
        for (const StringView gap : kBadGaps) {
            String entry;
            AppendFormat(entry, R"({{"op":"action","params":{{}},"gap":{}}})", gap);
            const auto parsed = ParseReplay(Lines({kHeaderLine, kResetLine, StringView(entry.c_str(), entry.size())}));
            ASSERT_FALSE(parsed.has_value()) << String(gap).c_str();
            EXPECT_EQ(parsed.error().line, 3u) << String(gap).c_str();
        }
    }

    TEST(ReplayFileTest, TheFirstEntryHasToBeAReset) {
        const ReplayError error = Refused(Lines({kHeaderLine, R"({"op":"action","params":{"type":"roll"},"gap":{"frames":0,"seconds":0}})", kResetLine}));

        EXPECT_EQ(error.line, 2u);
        EXPECT_NE(error.message.find("reset"), String::npos) << error.message.c_str();
    }

    TEST(ReplayFileTest, ALineOverTheRequestLimitIsRefused) {
        String params(ControlService::kMaxRequestBytes, 'a');
        String entry;
        AppendFormat(entry, R"({{"op":"reset","params":{{"x":"{}"}},"gap":{{"frames":0,"seconds":0}}}})", params);

        const ReplayError error = Refused(Lines({kHeaderLine, StringView(entry.c_str(), entry.size())}));

        EXPECT_EQ(error.line, 2u);
    }

    TEST(ReplayFileTest, ALineNestedTooDeepIsRefusedWithoutRecursing) {
        String deep;
        for (size_t i = 0; i < ControlService::kMaxRequestDepth + 10; ++i) {
            deep.push_back('[');
        }
        const ReplayError error = Refused(Lines({kHeaderLine, StringView(deep.c_str(), deep.size())}));

        EXPECT_EQ(error.line, 2u);
    }

    TEST(ReplayFileTest, EveryOpHasAWireName) {
        for (const ReplayOp op : {ReplayOp::Reset, ReplayOp::Action, ReplayOp::State}) {
            EXPECT_EQ(FindReplayOp(ReplayOpName(op)), op);
        }
        EXPECT_FALSE(FindReplayOp("Reset").has_value());
        EXPECT_EQ(DescribeReplayError(ReplayError{3, "x"}), "line 3: x");
    }

}  // namespace BECore::Tests
