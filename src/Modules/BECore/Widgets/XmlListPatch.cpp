#include "XmlListPatch.h"

namespace BECore {

    namespace {

        /// The pairs (position in @p now, position in @p was) of a longest run of elements of equal text, in order; none when the table would be too large
        Vector<Pair<size_t, size_t>> AlignEqual(Span<const String> now, size_t nowFrom, size_t nowTo, Span<const String> was, size_t wasFrom, size_t wasTo) {
            constexpr size_t kMaxTableCells = 1u << 20;
            const size_t rows = nowTo - nowFrom;
            const size_t columns = wasTo - wasFrom;
            Vector<Pair<size_t, size_t>> pairs;
            if ((rows + 1) * (columns + 1) > kMaxTableCells) {
                return pairs;
            }
            // longest[i][j]: the length of the longest run of the tails that start at i and j
            Vector<uint32_t> longest((rows + 1) * (columns + 1), 0);
            const auto cell = [&](size_t i, size_t j) -> uint32_t& { return longest[i * (columns + 1) + j]; };
            for (size_t i = rows; i-- > 0;) {
                for (size_t j = columns; j-- > 0;) {
                    cell(i, j) = now[nowFrom + i] == was[wasFrom + j] ? cell(i + 1, j + 1) + 1 : eastl::max(cell(i + 1, j), cell(i, j + 1));
                }
            }
            for (size_t i = 0, j = 0; i < rows && j < columns;) {
                if (now[nowFrom + i] == was[wasFrom + j]) {
                    pairs.push_back({nowFrom + i, wasFrom + j});
                    ++i;
                    ++j;
                } else if (cell(i + 1, j) >= cell(i, j + 1)) {
                    ++i;
                } else {
                    ++j;
                }
            }
            return pairs;
        }

    }  // namespace

    void PatchListRuns(const XmlListForms& forms, pugi::xml_node holder, FunctionRef<pugi::xml_node()> makeHolder, FunctionRef<void(size_t wasIndex, size_t nowIndex)> patchInPlace,
                       FunctionRef<void(pugi::xml_node piece, size_t nowIndex)> build) {
        const Span<const String> now = forms.now;
        const Span<const String> was = forms.was;
        const Span<const pugi::xml_node> files = forms.files;

        // What the two lists share at the head and at the tail is left as the file spells it
        const size_t common = eastl::min(now.size(), was.size());
        size_t head = 0;
        while (head < common && now[head] == was[head]) {
            ++head;
        }
        size_t tail = 0;
        while (tail < common - head && now[now.size() - 1 - tail] == was[was.size() - 1 - tail]) {
            ++tail;
        }
        const size_t nowEnd = now.size() - tail;
        const size_t wasEnd = was.size() - tail;
        if (head == nowEnd && head == wasEnd) {
            return;
        }
        if (files.size() != was.size()) {
            return;
        }

        // Takes the elements `was[wasFrom, wasTo)` out and makes `now[nowFrom, nowTo)` where they were; what stays at both ends of the run is the anchor
        const auto remake = [&](size_t nowFrom, size_t nowTo, size_t wasFrom, size_t wasTo) {
            const size_t nowCount = nowTo - nowFrom;
            const size_t wasCount = wasTo - wasFrom;
            // The element before the run is one that stays (the head, a cut or one patched in place); the one after it too
            pugi::xml_node after;
            pugi::xml_node before;
            bool atStart = false;
            if (wasFrom > 0) {
                after = files[wasFrom - 1];
            } else if (wasTo < files.size()) {
                before = files[wasTo];
            } else if (wasCount > 0) {
                after = files[0].previous_sibling();
                atStart = !after;
            }
            for (size_t k = 0; k < wasCount; ++k) {
                holder.remove_child(files[wasFrom + k]);
            }
            for (size_t k = 0; k < nowCount; ++k) {
                if (!holder) {
                    holder = makeHolder();
                }
                pugi::xml_document piece;
                build(piece, nowFrom + k);
                pugi::xml_node made;
                if (after) {
                    made = holder.insert_copy_after(piece.first_child(), after);
                } else if (before) {
                    made = holder.insert_copy_before(piece.first_child(), before);
                } else if (atStart) {
                    made = holder.prepend_copy(piece.first_child());
                } else {
                    made = holder.append_copy(piece.first_child());
                }
                after = made;
            }
        };

        // The middle is cut at the elements both forms hold; between two cuts, runs of one length are patched in place, the others taken out and
        // made again where they were, but for the ones of the same key, which are patched where they stand
        const bool hasKeys = forms.nowKeys.size() == now.size() && forms.wasKeys.size() == was.size() && !now.empty() && !was.empty();
        Vector<Pair<size_t, size_t>> cuts = AlignEqual(now, head, nowEnd, was, head, wasEnd);
        cuts.push_back({nowEnd, wasEnd});
        size_t nowFrom = head;
        size_t wasFrom = head;
        for (const Pair<size_t, size_t>& cut : cuts) {
            const size_t nowCount = cut.first - nowFrom;
            const size_t wasCount = cut.second - wasFrom;
            if (nowCount == wasCount) {
                for (size_t k = 0; k < nowCount; ++k) {
                    patchInPlace(wasFrom + k, nowFrom + k);
                }
            } else if (hasKeys) {
                size_t keyNow = nowFrom;
                size_t keyWas = wasFrom;
                for (const Pair<size_t, size_t>& same : AlignEqual(forms.nowKeys, nowFrom, cut.first, forms.wasKeys, wasFrom, cut.second)) {
                    remake(keyNow, same.first, keyWas, same.second);
                    patchInPlace(same.second, same.first);
                    keyNow = same.first + 1;
                    keyWas = same.second + 1;
                }
                remake(keyNow, cut.first, keyWas, cut.second);
            } else {
                remake(nowFrom, cut.first, wasFrom, cut.second);
            }
            nowFrom = cut.first + 1;
            wasFrom = cut.second + 1;
        }
    }

}  // namespace BECore
