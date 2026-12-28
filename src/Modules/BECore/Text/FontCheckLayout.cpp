#include <BECore/Text/FontCheckInternal.h>

namespace BECore::FontCheckDetail {

    namespace {

        // The 'kern' table as the parser reads it: the number of subtables, and of the first one its format and pairs
        constexpr size_t kKernTableCount = 2;
        constexpr size_t kKernCoverage = 8;
        constexpr size_t kKernPairCount = 10;
        constexpr size_t kKernPairs = 18;
        constexpr size_t kKernPairSize = 6;
        constexpr uint16_t kKernHorizontalPairs = 1;

        // The 'GPOS' table
        constexpr size_t kPositioningVersionSize = 4;
        constexpr size_t kPositioningLookupList = 8;
        constexpr size_t kLookupHeaderSize = 6;
        constexpr uint16_t kPairLookup = 2;
        constexpr uint16_t kAdvanceOnly = 4;  // the one value format the parser reads
        constexpr size_t kCoverageRangeSize = 6;
        constexpr size_t kPairSize = 4;
        constexpr size_t kClassPairsHeaderSize = 16;

        // What the parser does for one pair of glyphs: a step for each lookup and for each subtable of a pair lookup
        constexpr size_t kMaxPairSteps = 4096;
        // Subtables may share their records, so the work of the check needs a bound of its own
        constexpr size_t kMaxRecordReads = 1 << 20;

        // The 'name' table
        constexpr size_t kNameHeaderSize = 6;
        constexpr size_t kNameRecordSize = 12;

        class PositioningCheck {
        public:
            explicit PositioningCheck(const FontBytes& table) : _table(table) {}

            [[nodiscard]] bool Run() {
                if (!_table.Fits(0, kPositioningVersionSize)) {
                    return false;
                }
                // The parser reads nothing more of another version
                if (_table.U16(0) != 1 || _table.U16(2) != 0) {
                    return true;
                }
                if (!_table.Fits(kPositioningLookupList, 2)) {
                    return false;
                }
                const size_t list = _table.U16(kPositioningLookupList);
                if (!_table.Fits(list, 2)) {
                    return false;
                }
                const size_t lookupCount = _table.U16(list);
                _steps = lookupCount;
                if (_steps > kMaxPairSteps || !_table.Fits(list + 2, 2 * lookupCount)) {
                    return false;
                }
                for (size_t i = 0; i < lookupCount; ++i) {
                    if (!CheckLookup(list + _table.U16(list + 2 + 2 * i))) {
                        return false;
                    }
                }
                return true;
            }

        private:
            [[nodiscard]] bool CheckLookup(size_t lookup) {
                if (!_table.Fits(lookup, kLookupHeaderSize)) {
                    return false;
                }
                if (_table.U16(lookup) != kPairLookup) {
                    return true;
                }
                const size_t count = _table.U16(lookup + 4);
                _steps += count;
                if (_steps > kMaxPairSteps || !_table.Fits(lookup + kLookupHeaderSize, 2 * count)) {
                    return false;
                }
                for (size_t i = 0; i < count; ++i) {
                    if (!CheckPairs(lookup + _table.U16(lookup + kLookupHeaderSize + 2 * i))) {
                        return false;
                    }
                }
                return true;
            }

            [[nodiscard]] bool CheckPairs(size_t subtable) {
                if (!_table.Fits(subtable, 4)) {
                    return false;
                }
                const Optional<size_t> covered = CoverageSize(subtable + _table.U16(subtable + 2));
                if (!covered) {
                    return false;
                }
                const uint16_t format = _table.U16(subtable);
                if (*covered == 0 || (format != 1 && format != 2)) {
                    return true;
                }
                if (!_table.Fits(subtable + 4, 4)) {
                    return false;
                }
                if (_table.U16(subtable + 4) != kAdvanceOnly || _table.U16(subtable + 6) != 0) {
                    return true;
                }
                return format == 1 ? CheckPairSets(subtable, *covered) : CheckClassPairs(subtable);
            }

            /// One past the highest index the coverage table answers, none when it does not fit
            [[nodiscard]] Optional<size_t> CoverageSize(size_t coverage) {
                if (!_table.Fits(coverage, 2)) {
                    return std::nullopt;
                }
                const uint16_t format = _table.U16(coverage);
                if (format != 1 && format != 2) {
                    return size_t{0};
                }
                if (!_table.Fits(coverage + 2, 2)) {
                    return std::nullopt;
                }
                const size_t count = _table.U16(coverage + 2);
                if (format == 1) {
                    return _table.Fits(coverage + 4, 2 * count) ? Optional<size_t>(count) : std::nullopt;
                }
                if (!_table.Fits(coverage + 4, kCoverageRangeSize * count) || !Spend(count)) {
                    return std::nullopt;
                }
                size_t size = 0;
                for (size_t i = 0; i < count; ++i) {
                    const size_t range = coverage + 4 + kCoverageRangeSize * i;
                    const uint16_t first = _table.U16(range);
                    const uint16_t last = _table.U16(range + 2);
                    if (first <= last) {
                        size = std::max(size, size_t{_table.U16(range + 4)} + (last - first) + 1);
                    }
                }
                return size;
            }

            [[nodiscard]] bool CheckPairSets(size_t subtable, size_t covered) {
                // The parser reads the set of a covered index before it compares the index with the number of sets
                if (!_table.Fits(subtable + 8, 2) || covered > _table.U16(subtable + 8) || !_table.Fits(subtable + 10, 2 * covered) || !Spend(covered)) {
                    return false;
                }
                for (size_t i = 0; i < covered; ++i) {
                    const size_t set = subtable + _table.U16(subtable + 10 + 2 * i);
                    if (!_table.Fits(set, 2) || !_table.Fits(set + 2, kPairSize * _table.U16(set))) {
                        return false;
                    }
                }
                return true;
            }

            [[nodiscard]] bool CheckClassPairs(size_t subtable) const {
                if (!_table.Fits(subtable + 8, 8)) {
                    return false;
                }
                if (!IsClassTableReadable(subtable + _table.U16(subtable + 8)) || !IsClassTableReadable(subtable + _table.U16(subtable + 10))) {
                    return false;
                }
                const size_t records = size_t{_table.U16(subtable + 12)} * _table.U16(subtable + 14);
                return _table.Fits(subtable + kClassPairsHeaderSize, 2 * records);
            }

            [[nodiscard]] bool IsClassTableReadable(size_t classes) const {
                if (!_table.Fits(classes, 2)) {
                    return false;
                }
                switch (_table.U16(classes)) {
                    case 1:
                        return _table.Fits(classes + 2, 4) && _table.Fits(classes + 6, size_t{2} * _table.U16(classes + 4));
                    case 2:
                        return _table.Fits(classes + 2, 2) && _table.Fits(classes + 4, kCoverageRangeSize * _table.U16(classes + 2));
                    default:
                        return true;
                }
            }

            [[nodiscard]] bool Spend(size_t records) {
                _reads += records;
                return _reads <= kMaxRecordReads;
            }

            const FontBytes& _table;
            size_t _steps = 0;
            size_t _reads = 0;
        };

    }  // namespace

    bool IsKerningReadable(const FontBytes& table) {
        if (!table.Fits(kKernTableCount, 2)) {
            return false;
        }
        // The parser stops at a table with no subtable and at a first subtable of another kind
        if (table.U16(kKernTableCount) == 0) {
            return true;
        }
        if (!table.Fits(kKernCoverage, 2)) {
            return false;
        }
        if (table.U16(kKernCoverage) != kKernHorizontalPairs) {
            return true;
        }
        if (!table.Fits(kKernPairCount, 2)) {
            return false;
        }
        const size_t pairCount = table.U16(kKernPairCount);
        return pairCount == 0 || table.Fits(kKernPairs, pairCount * kKernPairSize);
    }

    bool IsPositioningReadable(const FontBytes& table) {
        return PositioningCheck(table).Run();
    }

    bool IsNameReadable(const FontBytes& table) {
        if (!table.Fits(0, kNameHeaderSize)) {
            return false;
        }
        const size_t count = table.U16(2);
        const size_t strings = table.U16(4);
        if (!table.Fits(kNameHeaderSize, count * kNameRecordSize)) {
            return false;
        }
        for (size_t i = 0; i < count; ++i) {
            const size_t record = kNameHeaderSize + i * kNameRecordSize;
            if (!table.Fits(strings + table.U16(record + 10), table.U16(record + 8))) {
                return false;
            }
        }
        return true;
    }

}  // namespace BECore::FontCheckDetail
