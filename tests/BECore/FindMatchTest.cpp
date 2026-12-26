#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Widgets/EditorLayout/Find/FindMatch.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr FindCandidate kSceneEditor{"Scene Editor", "Hierarchy", "The nodes of the scene and the inspector of the selected one"};

        Optional<FindTier> Match(StringView text, const FindCandidate& candidate = kSceneEditor) {
            FindQuery query;
            query.Assign(text);
            return MatchFind(query, candidate);
        }

    }  // namespace

    TEST(FindMatchTest, TheTierSaysWhereTheWordsWereFound) {
        EXPECT_EQ(Match("scene ed"), Optional<FindTier>(FindTier::Prefix));
        EXPECT_EQ(Match("HIERA"), Optional<FindTier>(FindTier::Prefix)) << "the second title, in any case";
        EXPECT_EQ(Match("editor"), Optional<FindTier>(FindTier::WordStarts));
        EXPECT_EQ(Match("ed sc"), Optional<FindTier>(FindTier::WordStarts)) << "the words may stand in any order";
        EXPECT_EQ(Match("ditor"), Optional<FindTier>(FindTier::Title));
        EXPECT_EQ(Match("inspector"), Optional<FindTier>(FindTier::Detail));
        EXPECT_EQ(Match("scene inspector"), Optional<FindTier>(FindTier::Detail)) << "a word of the title and one of the detail";
    }

    TEST(FindMatchTest, AWordOfAnIdentifierStartsAtItsCapital) {
        EXPECT_EQ(Match("palette", {"commandPalette", {}, {}}), Optional<FindTier>(FindTier::WordStarts));
    }

    TEST(FindMatchTest, EveryWordHasToBeFound) {
        EXPECT_EQ(Match("scene zzz"), Optional<FindTier>());
        EXPECT_EQ(Match("sdtr"), Optional<FindTier>()) << "no subsequence match here";
        EXPECT_EQ(Match("   scene    editor  "), Optional<FindTier>(FindTier::Prefix)) << "spaces between words count once";
        EXPECT_EQ(Match(""), Optional<FindTier>());
        EXPECT_EQ(Match("   "), Optional<FindTier>());
    }

    TEST(FindMatchTest, HitsStandByTierThenKindThenText) {
        const FindHit panel{FindTier::Title, FindKind::Panel, false, 0, 0, "Zeta", {}};
        const FindHit file{FindTier::Prefix, FindKind::File, false, 0, 0, "alpha", {}};
        EXPECT_TRUE(FindHitBefore(file, panel)) << "a better tier wins over the kind";

        const FindHit scene{FindTier::Title, FindKind::Scene, false, 0, 0, "Alpha", {}};
        EXPECT_TRUE(FindHitBefore(panel, scene)) << "the kind wins over the title";

        const FindHit lower{FindTier::Prefix, FindKind::File, false, 0, 1, "Alpha", "b"};
        const FindHit upper{FindTier::Prefix, FindKind::File, false, 0, 2, "alpha", "A"};
        EXPECT_TRUE(FindHitBefore(upper, lower)) << "titles alike but for the case go by the detail";
        EXPECT_FALSE(FindHitBefore(lower, upper));

        const FindHit first{FindTier::Fuzzy, FindKind::Command, false, 0, 1, "Zeta", {}};
        const FindHit second{FindTier::Fuzzy, FindKind::Command, false, 1, 0, "Alpha", {}};
        EXPECT_TRUE(FindHitBefore(first, second)) << "fuzzy hits keep the palette's order";
    }

    TEST(FindMatchTest, ARowThatEndsTheSessionStandsLast) {
        const FindHit quit{FindTier::Prefix, FindKind::Command, true, 0, 0, "Quit", {}};
        const FindHit file{FindTier::Detail, FindKind::File, false, 0, 0, "quit.wav", {}};
        EXPECT_TRUE(FindHitBefore(file, quit));
        EXPECT_FALSE(FindHitBefore(quit, file));
    }

    TEST(FindMatchTest, MatchingAllocatesNothing) {
        FindQuery query;
        query.Assign("scene inspector");
        ExpectNoAllocations([&query] {
            query.Assign("ed sc");
            EXPECT_TRUE(MatchFind(query, kSceneEditor).has_value());
        });
    }

}  // namespace BECore::Tests
