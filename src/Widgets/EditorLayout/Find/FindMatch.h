#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// What the editor's search finds, in the order the kinds stand within one tier
    CORE_ENUM(FindKind, uint8_t, Panel, Scene, Command, Node, File)

    /// How well a candidate takes a query, best first
    CORE_ENUM(FindTier, uint8_t,
              Prefix,      // a title equals or starts with the query
              WordStarts,  // every word of the query starts a word of a title
              Title,       // every word is in a title
              Detail,      // every word is in a title or in the detail
              Fuzzy)       // the palette's subsequence match of a command (FilterCommandsInto); MatchFind never answers it

    /// The texts of one thing a query is matched against; a second title and a detail may be empty
    struct FindCandidate {
        StringView title;
        StringView secondTitle;
        StringView detail;
    };

    /**
     * @brief A query as it is matched: its words, split at spaces
     *
     * Keeps the memory it has, so a caller that keeps one allocates only while the longest query grows. No ImGui.
     */
    class FindQuery {
    public:
        void Assign(StringView query);

        /// No word: nothing matches, and the caller lists what it lists without a query
        [[nodiscard]] bool IsEmpty() const {
            return _text.empty();
        }

        /// The words joined by one space each
        [[nodiscard]] StringView GetText() const {
            return StringView(_text.data(), _text.size());
        }

    private:
        String _text;
    };

    /// The best tier every word of @p query takes @p candidate in, ASCII case ignored; nothing when a word is nowhere or the query is empty. Allocates nothing
    [[nodiscard]] Optional<FindTier> MatchFind(const FindQuery& query, const FindCandidate& candidate);

    /// One candidate that matched, as the results are ordered
    struct FindHit {
        FindTier tier = FindTier::Prefix;
        FindKind kind = FindKind::Panel;
        /// Its row ends the session, so it stands after every other one
        bool ending = false;
        /// Of a `Fuzzy` hit: its place in the palette's order
        uint32_t fuzzyRank = 0;
        /// Which candidate of its kind, for the caller
        uint32_t index = 0;
        StringView title;
        StringView detail;
    };

    /**
     * @brief Whether @p left stands before @p right
     *
     * A row that ends the session after every other one; then by tier, then by kind; `Fuzzy` hits keep the palette's order and the others go by title, then detail
     * (ASCII case ignored), then index, so the order is total and an unstable sort gives one answer.
     */
    [[nodiscard]] bool FindHitBefore(const FindHit& left, const FindHit& right);

}  // namespace BECore
