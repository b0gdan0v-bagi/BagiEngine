#include <BECore/Rooms/FakeSeatedGame.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Games/SeatedGameRegistry.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        SeatedGameFactory MakeFakeFactory() {
            return [] { return MakeUnique<FakeSeatedGame>(); };
        }

        /// A rule that gives every entry the public number @p number
        SeatedRecordRule MakeNumberRule(int64_t number) {
            return [number](const SeatedMatch&, Span<SeatedRecord> records) {
                for (SeatedRecord& record : records) {
                    record.number = number;
                }
                return true;
            };
        }

        /// The number the rule of @p game leaves in one empty record
        Optional<int64_t> NumberOfTheRule(const SeatedGameRegistry& registry, StringView game) {
            const SeatedRecordRule& rule = Require(registry.FindRecordRule(game));
            Vector<SeatedRecord> records(1);
            EXPECT_TRUE(rule(SeatedMatch{}, records));
            return records[0].number;
        }

        String MatchResultText(const ISeatedGame& game) {
            String text;
            JsonWriter writer(text);
            EXPECT_TRUE(game.WriteMatchResult(writer));
            EXPECT_TRUE(writer.IsComplete());
            return text;
        }

        /// Four seats: an account, an account that left, a guest and a computer
        SeatedMatch MakeMatch(bool finished) {
            SeatedMatch match;
            match.id = "m1";
            match.finished = finished;
            match.seats.push_back(SeatedMatchSeat{true, "alice", SeatedSeatEnd::Present});
            match.seats.push_back(SeatedMatchSeat{true, "bob", SeatedSeatEnd::Left});
            match.seats.push_back(SeatedMatchSeat{true, "", SeatedSeatEnd::Left});
            match.seats.push_back(SeatedMatchSeat{false, "", SeatedSeatEnd::Present});
            return match;
        }

    }  // namespace

    TEST(SeatedRecordTest, OnlyAGameRegisteredWithARuleHasOne) {
        SeatedGameRegistry registry;
        ASSERT_TRUE(registry.Register({"Plain", 4}, MakeFakeFactory()));
        ASSERT_TRUE(registry.Register({"Rated", 4}, MakeFakeFactory(), MakeNumberRule(7)));
        EXPECT_EQ(registry.FindRecordRule("Plain"), nullptr);
        EXPECT_EQ(registry.FindRecordRule("Nope"), nullptr);
        EXPECT_EQ(NumberOfTheRule(registry, "Rated"), Optional<int64_t>(7));
    }

    TEST(SeatedRecordTest, AReplacedGameReplacesItsRuleAndARefusedRegistrationKeepsIt) {
        SeatedGameRegistry registry;
        ASSERT_TRUE(registry.Register({"G", 4}, MakeFakeFactory(), MakeNumberRule(1)));
        ASSERT_TRUE(registry.Register({"G", 4}, MakeFakeFactory(), MakeNumberRule(2)));
        EXPECT_EQ(NumberOfTheRule(registry, "G"), Optional<int64_t>(2));
        EXPECT_FALSE(registry.Register({"G", 0}, MakeFakeFactory(), MakeNumberRule(3)));
        EXPECT_EQ(NumberOfTheRule(registry, "G"), Optional<int64_t>(2));
        ASSERT_TRUE(registry.Register({"G", 4}, MakeFakeFactory()));
        EXPECT_EQ(registry.FindRecordRule("G"), nullptr);
    }

    TEST(SeatedRecordTest, TheDemoGameTellsHowFarTheMatchGot) {
        FakeSeatedGame game;
        ASSERT_TRUE(StartText(game, 3, "{}").has_value());
        EXPECT_EQ(MatchResultText(game), R"({"plays":0})");
        while (!game.IsFinished()) {
            const int seat = game.GetTurn();
            ASSERT_TRUE(PerformText(game, seat, Require(ChooseComputerText(game, seat))).has_value());
        }
        EXPECT_EQ(MatchResultText(game), R"({"plays":12})");
    }

    TEST(SeatedRecordTest, TheDemoRuleCountsTheMatchesOfEveryAccount) {
        Vector<SeatedRecord> records(4);
        ASSERT_TRUE(ApplyDemoCardRecords(MakeMatch(false), records));
        EXPECT_EQ(records[0].data, R"({"finished":0,"left":0,"matches":1})");
        EXPECT_EQ(records[1].data, R"({"finished":0,"left":1,"matches":1})");
        ASSERT_TRUE(ApplyDemoCardRecords(MakeMatch(true), records));
        EXPECT_EQ(records[0].data, R"({"finished":1,"left":0,"matches":2})");
        EXPECT_EQ(records[1].data, R"({"finished":1,"left":2,"matches":2})");
        EXPECT_EQ(records[0].number, Optional<int64_t>(2));
        EXPECT_EQ(records[1].number, Optional<int64_t>(2));
        for (const size_t seat : {size_t{2}, size_t{3}}) {
            EXPECT_TRUE(records[seat].data.empty()) << "seat " << seat;
            EXPECT_FALSE(records[seat].number.has_value()) << "seat " << seat;
        }
    }

    TEST(SeatedRecordTest, TheDemoRuleRefusesARecordItDidNotWrite) {
        for (const char* old : {"not json", "[1]", R"({"matches":1})", R"({"finished":0,"left":0,"matches":"1"})"}) {
            Vector<SeatedRecord> records(4);
            records[0].data = old;
            EXPECT_FALSE(ApplyDemoCardRecords(MakeMatch(true), records)) << old;
        }
    }

}  // namespace BECore::Tests
