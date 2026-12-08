#include "ConsoleLogView.h"

namespace BECore {

    namespace {

        constexpr StringView kTitleBase = "Console";

        char ToLowerAscii(char c) {
            return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        }

        bool ContainsIgnoreCase(StringView text, StringView needle) {
            if (needle.size() > text.size()) {
                return false;
            }
            const size_t last = text.size() - needle.size();
            for (size_t start = 0; start <= last; ++start) {
                size_t i = 0;
                while (i < needle.size() && ToLowerAscii(text[start + i]) == ToLowerAscii(needle[i])) {
                    ++i;
                }
                if (i == needle.size()) {
                    return true;
                }
            }
            return false;
        }

        void AppendCount(String& out, uint32_t count, StringView singular, StringView plural, bool& first) {
            if (count == 0) {
                return;
            }
            out += first ? " (" : ", ";
            first = false;
            out += Format("{} ", count);
            const StringView noun = count == 1 ? singular : plural;
            out.append(noun.data(), noun.size());
        }

    }  // namespace

    bool ConsoleLogFilter::Matches(const LogRecord& record) const {
        if ((levelMask & LogLevelBit(record.level)) == 0) {
            return false;
        }
        if (category && *category != record.category) {
            return false;
        }
        return text.empty() || ContainsIgnoreCase({record.message.data(), record.message.size()}, {text.data(), text.size()});
    }

    void ConsoleLogView::Update(const LogHistory& history, const ConsoleLogFilter& filter, bool paused) {
        const uint64_t version = history.GetVersion();
        const bool sameView = &history == _history && filter.revision == _filterRevision && paused == _paused;
        if (sameView && version == _historyVersion) {
            return;
        }
        if (paused && !_paused) {
            _pauseSequence = history.GetNextSequence();
        }
        _history = &history;
        _historyVersion = version;
        _filterRevision = filter.revision;
        _paused = paused;

        // The records kept have consecutive sequences, also after a Clear, so an index is a sequence minus the first one
        const uint64_t firstSequence = history.GetNextSequence() - history.Size();
        if (sameView) {
            FollowHistory(firstSequence);
        } else {
            ++_rebuildCount;
            _rows.clear();
            _scannedEnd = firstSequence;
        }
        _firstSequence = firstSequence;

        const uint64_t end = paused ? std::min(_pauseSequence, history.GetNextSequence()) : history.GetNextSequence();
        for (uint64_t sequence = std::max(_scannedEnd, firstSequence); sequence < end; ++sequence) {
            const size_t index = static_cast<size_t>(sequence - firstSequence);
            if (filter.Matches(history.At(index))) {
                _rows.push_back(static_cast<uint32_t>(index));
            }
        }
        _scannedEnd = end;
    }

    void ConsoleLogView::FollowHistory(uint64_t firstSequence) {
        const uint64_t dropped = firstSequence - _firstSequence;
        if (dropped == 0) {
            return;
        }
        size_t kept = 0;
        for (const uint32_t row : _rows) {
            if (row >= dropped) {
                _rows[kept++] = static_cast<uint32_t>(row - dropped);
            }
        }
        _rows.resize(kept);
    }

    void FormatConsoleTitle(const LogHistory& history, String& out) {
        out.assign(kTitleBase.data(), kTitleBase.size());
        const uint32_t errors = history.GetCount(LogLevel::Error) + history.GetCount(LogLevel::Fatal);
        bool first = true;
        AppendCount(out, errors, "error", "errors", first);
        AppendCount(out, history.GetCount(LogLevel::Warning), "warning", "warnings", first);
        if (!first) {
            out += ")";
        }
    }

}  // namespace BECore
