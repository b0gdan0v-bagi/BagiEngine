#include "FindMatch.h"

#include <BECore/Utils/AsciiText.h>
#include <Widgets/EditorLayout/CommandFilter.h>

namespace BECore {

    namespace {

        constexpr char kWordSeparator = ' ';

        /// Calls @p matches with each word of @p words (one space between them) and answers whether all of them did
        template <typename TPredicate>
        bool EveryWord(StringView words, TPredicate&& matches) {
            while (!words.empty()) {
                const size_t space = words.find(kWordSeparator);
                if (!matches(words.substr(0, space))) {
                    return false;
                }
                words = space == StringView::npos ? StringView{} : words.substr(space + 1);
            }
            return true;
        }

        bool StartsAWord(StringView text, StringView word) {
            for (size_t start = 0; start + word.size() <= text.size(); ++start) {
                if (IsWordStart(text, start) && AsciiText::StartsWithIgnoreCase(text.substr(start), word)) {
                    return true;
                }
            }
            return false;
        }

        /// Negative, zero or positive as @p left stands before, with or after @p right, ASCII case ignored
        int CompareIgnoreCase(StringView left, StringView right) {
            const size_t common = eastl::min(left.size(), right.size());
            for (size_t i = 0; i < common; ++i) {
                const char a = AsciiText::ToLower(left[i]);
                const char b = AsciiText::ToLower(right[i]);
                if (a != b) {
                    return static_cast<uint8_t>(a) < static_cast<uint8_t>(b) ? -1 : 1;
                }
            }
            if (left.size() == right.size()) {
                return 0;
            }
            return left.size() < right.size() ? -1 : 1;
        }

    }  // namespace

    void FindQuery::Assign(StringView query) {
        _text.clear();
        bool separated = false;
        for (const char letter : query) {
            if (letter == kWordSeparator) {
                separated = !_text.empty();
                continue;
            }
            if (separated) {
                _text.push_back(kWordSeparator);
                separated = false;
            }
            _text.push_back(letter);
        }
    }

    Optional<FindTier> MatchFind(const FindQuery& query, const FindCandidate& candidate) {
        const StringView words = query.GetText();
        if (words.empty()) {
            return std::nullopt;
        }
        const StringView title = candidate.title;
        const StringView second = candidate.secondTitle;
        if (AsciiText::StartsWithIgnoreCase(title, words) || AsciiText::StartsWithIgnoreCase(second, words)) {
            return FindTier::Prefix;
        }
        if (EveryWord(words, [&](StringView word) { return StartsAWord(title, word) || StartsAWord(second, word); })) {
            return FindTier::WordStarts;
        }
        const auto inTitle = [&](StringView word) { return AsciiText::ContainsIgnoreCase(title, word) || AsciiText::ContainsIgnoreCase(second, word); };
        if (EveryWord(words, inTitle)) {
            return FindTier::Title;
        }
        if (EveryWord(words, [&](StringView word) { return inTitle(word) || AsciiText::ContainsIgnoreCase(candidate.detail, word); })) {
            return FindTier::Detail;
        }
        return std::nullopt;
    }

    bool FindHitBefore(const FindHit& left, const FindHit& right) {
        if (left.ending != right.ending) {
            return right.ending;
        }
        if (left.tier != right.tier) {
            return left.tier < right.tier;
        }
        if (left.kind != right.kind) {
            return left.kind < right.kind;
        }
        if (left.tier == FindTier::Fuzzy) {
            return left.fuzzyRank < right.fuzzyRank;
        }
        if (const int title = CompareIgnoreCase(left.title, right.title); title != 0) {
            return title < 0;
        }
        if (const int detail = CompareIgnoreCase(left.detail, right.detail); detail != 0) {
            return detail < 0;
        }
        return left.index < right.index;
    }

}  // namespace BECore
