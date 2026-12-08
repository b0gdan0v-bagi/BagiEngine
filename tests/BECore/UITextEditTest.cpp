#include <BECore/UI/UITextEdit.h>
#include <Common/Printers.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kZhe = "\xD0\x96";                     // U+0416, two bytes
        constexpr const char* kSmile = "\xF0\x9F\x98\x80";           // U+1F600, four bytes
        constexpr const char* kMixed = "a\xD0\x96\xF0\x9F\x98\x80";  // 'a', Zhe, smile

        UITextEdit EditOf(StringView text) {
            UITextEdit edit;
            edit.Insert(text);
            return edit;
        }

    }  // namespace

    TEST(UITextEditTest, TheCaretAndTheErasingKeysStepOverWholeCodePoints) {
        UITextEdit edit = EditOf(kMixed);
        EXPECT_EQ(edit.GetCaret(), 7u);

        edit.MoveLeft(false);
        EXPECT_EQ(edit.GetCaret(), 3u);
        edit.MoveLeft(false);
        EXPECT_EQ(edit.GetCaret(), 1u);
        edit.MoveRight(false);
        EXPECT_EQ(edit.GetCaret(), 3u);

        EXPECT_TRUE(edit.Delete());
        EXPECT_EQ(edit.GetText(), StringView("a\xD0\x96"));
        EXPECT_TRUE(edit.Backspace());
        EXPECT_EQ(edit.GetText(), StringView("a"));
        EXPECT_EQ(edit.GetCaret(), 1u);
    }

    TEST(UITextEditTest, EveryKeyAtTheEndItPointsToChangesNothing) {
        UITextEdit edit = EditOf(kMixed);

        const uint64_t atEnd = edit.GetVersion();
        EXPECT_FALSE(edit.Delete());
        edit.MoveRight(false);
        edit.MoveEnd(false);
        EXPECT_EQ(edit.GetVersion(), atEnd);

        edit.MoveHome(false);
        const uint64_t atStart = edit.GetVersion();
        EXPECT_NE(atStart, atEnd);
        EXPECT_FALSE(edit.Backspace());
        edit.MoveLeft(false);
        edit.MoveHome(false);
        EXPECT_EQ(edit.GetVersion(), atStart);

        EXPECT_TRUE(edit.Delete());
        EXPECT_EQ(edit.GetCaret(), 0u);
    }

    TEST(UITextEditTest, ASelectionGrowsFromItsAnchorAndIsWhatAnInsertReplaces) {
        UITextEdit edit = EditOf(kMixed);

        edit.MoveLeft(true);
        edit.MoveLeft(true);
        EXPECT_EQ(edit.GetSelectedText(), StringView("\xD0\x96\xF0\x9F\x98\x80"));
        EXPECT_EQ(edit.GetAnchor(), 7u);
        EXPECT_EQ(edit.GetCaret(), 1u);

        EXPECT_TRUE(edit.Insert("bc"));
        EXPECT_EQ(edit.GetText(), StringView("abc"));
        EXPECT_FALSE(edit.HasSelection());
        EXPECT_EQ(edit.GetCaret(), 3u);

        edit.MoveHome(true);
        EXPECT_TRUE(edit.Backspace());
        EXPECT_EQ(edit.GetText(), StringView(""));
    }

    TEST(UITextEditTest, AnArrowWithoutShiftCollapsesASelectionToItsSide) {
        UITextEdit edit = EditOf("abcd");
        edit.SetCaret(1, false);
        edit.SetCaret(3, true);

        edit.MoveLeft(false);
        EXPECT_EQ(edit.GetCaret(), 1u);
        EXPECT_FALSE(edit.HasSelection());

        edit.SetCaret(3, true);
        edit.MoveRight(false);
        EXPECT_EQ(edit.GetCaret(), 3u);
        EXPECT_FALSE(edit.HasSelection());
    }

    TEST(UITextEditTest, SelectAllTakesTheWholeValueAndDeleteSelectionOnlyASelection) {
        UITextEdit edit = EditOf(kMixed);
        EXPECT_FALSE(edit.DeleteSelection());

        edit.SelectAll();
        EXPECT_EQ(edit.GetSelectedText(), StringView(kMixed));
        EXPECT_TRUE(edit.DeleteSelection());
        EXPECT_EQ(edit.GetText(), StringView(""));
    }

    TEST(UITextEditTest, ACaretPlacedInsideACodePointGoesToItsStart) {
        UITextEdit edit = EditOf(kMixed);

        edit.SetCaret(5, false);
        EXPECT_EQ(edit.GetCaret(), 3u);
        edit.SetCaret(2, true);
        EXPECT_EQ(edit.GetCaret(), 1u);
        EXPECT_EQ(edit.GetAnchor(), 3u);
        edit.SetCaret(1000, false);
        EXPECT_EQ(edit.GetCaret(), 7u);
    }

    TEST(UITextEditTest, TheLimitCountsCodePointsAndAReplacedSelectionMakesRoom) {
        UITextEdit edit;
        edit.SetLimit(3);

        EXPECT_TRUE(edit.Insert("a\xF0\x9F\x98\x80\xD0\x96z"));
        EXPECT_EQ(edit.GetText(), StringView("a\xF0\x9F\x98\x80\xD0\x96"));
        EXPECT_FALSE(edit.Insert("z"));

        edit.MoveLeft(true);
        EXPECT_TRUE(edit.Insert("xy"));
        EXPECT_EQ(edit.GetText(), StringView("a\xF0\x9F\x98\x80x"));
    }

    TEST(UITextEditTest, TheByteCapNeverSplitsACodePoint) {
        String smiles;
        for (size_t i = 0; i < UITextEdit::kMaxBytes; i += 4) {
            smiles += kSmile;
        }
        UITextEdit edit = EditOf("a");

        EXPECT_TRUE(edit.Insert(smiles));

        EXPECT_LE(edit.GetText().size(), UITextEdit::kMaxBytes);
        EXPECT_GT(edit.GetText().size(), UITextEdit::kMaxBytes - 4);
        EXPECT_EQ((edit.GetText().size() - 1) % 4, 0u);
    }

    TEST(UITextEditTest, APasteLosesLineBreaksControlsAndMalformedBytes) {
        UITextEdit edit;

        // Newline, tab, DEL, the C1 control U+0085, the line separator U+2028, a stray byte, then a real U+FFFD
        EXPECT_TRUE(edit.Insert("a\nb\tc\x7F\xC2\x85\xE2\x80\xA8\xFF d\r\n\xEF\xBF\xBD"));

        EXPECT_EQ(edit.GetText(), StringView("abc d\xEF\xBF\xBD"));
    }

    TEST(UITextEditTest, TheFilterAndTheAllowedCharactersBothHaveToLetACharacterIn) {
        UITextEdit digits;
        digits.SetFilter(UITextFilter::Digits, {});
        digits.Insert("a1 b2-");
        EXPECT_EQ(digits.GetText(), StringView("12"));

        UITextEdit latin;
        latin.SetFilter(UITextFilter::Latin, {});
        latin.Insert("a1\xD0\x96Z");
        EXPECT_EQ(latin.GetText(), StringView("aZ"));

        UITextEdit both;
        both.SetFilter(UITextFilter::LatinDigits, {});
        both.Insert("a1_Z");
        EXPECT_EQ(both.GetText(), StringView("a1Z"));

        UITextEdit listed;
        listed.SetFilter(UITextFilter::Latin, "ab1\xD0\x96");
        listed.Insert("abc1\xD0\x96");
        EXPECT_EQ(listed.GetText(), StringView("ab"));

        UITextEdit onlyListed;
        onlyListed.SetFilter(UITextFilter::Any, kZhe);
        onlyListed.Insert(kMixed);
        EXPECT_EQ(onlyListed.GetText(), StringView(kZhe));
    }

    TEST(UITextEditTest, AnInsertThatLetsNothingInKeepsTheSelection) {
        UITextEdit edit;
        edit.SetFilter(UITextFilter::Digits, {});
        edit.Insert("12");
        edit.SelectAll();
        const uint64_t version = edit.GetVersion();

        EXPECT_FALSE(edit.Insert("x"));
        EXPECT_FALSE(edit.Insert(""));

        EXPECT_EQ(edit.GetSelectedText(), StringView("12"));
        EXPECT_EQ(edit.GetVersion(), version);
    }

    TEST(UITextEditTest, TheOwnersTextPullsTheCaretAndTheSelectionOntoItself) {
        UITextEdit edit = EditOf("abcdef");
        edit.SetCaret(1, false);
        edit.MoveEnd(true);

        edit.SetText(kZhe);  // the anchor at 1 is now inside the only code point

        EXPECT_EQ(edit.GetAnchor(), 0u);
        EXPECT_EQ(edit.GetCaret(), 2u);

        const uint64_t version = edit.GetVersion();
        edit.SetText(kZhe);
        EXPECT_EQ(edit.GetVersion(), version);
    }

    TEST(UITextEditTest, ATextPastTheLimitIsKeptAndEditingCannotGrowIt) {
        UITextEdit edit;
        edit.SetLimit(2);
        edit.SetFilter(UITextFilter::Digits, {});

        edit.SetText("abcd");
        edit.MoveEnd(false);
        EXPECT_EQ(edit.GetText(), StringView("abcd"));
        EXPECT_FALSE(edit.Insert("1"));

        EXPECT_TRUE(edit.Backspace());
        EXPECT_TRUE(edit.Backspace());
        EXPECT_TRUE(edit.Backspace());
        EXPECT_TRUE(edit.Insert("12"));
        EXPECT_EQ(edit.GetText(), StringView("a1"));
    }

    TEST(UITextEditTest, ACompositionIsNoPartOfTheValueUntilItIsInserted) {
        UITextEdit edit = EditOf("a");
        const uint64_t version = edit.GetVersion();

        edit.SetComposition("n\ni");
        EXPECT_EQ(edit.GetComposition(), StringView("ni"));
        EXPECT_EQ(edit.GetText(), StringView("a"));
        EXPECT_GT(edit.GetVersion(), version);

        // The commit may hand back the very text of the composition
        EXPECT_TRUE(edit.Insert(edit.GetComposition()));
        EXPECT_EQ(edit.GetText(), StringView("ani"));
        EXPECT_EQ(edit.GetComposition(), StringView(""));
    }

    TEST(UITextEditTest, AnInsertOfItsOwnSelectionIsNoChangeOfTheValue) {
        UITextEdit edit = EditOf("ab");
        edit.SelectAll();

        EXPECT_FALSE(edit.Insert(edit.GetSelectedText()));

        EXPECT_EQ(edit.GetText(), StringView("ab"));
        EXPECT_FALSE(edit.HasSelection());
        EXPECT_EQ(edit.GetCaret(), 2u);
    }

}  // namespace BECore::Tests
