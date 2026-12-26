#include "ControlScriptErrors.h"

#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlLog.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Logger/LogEvent.h>

namespace BECore {

    namespace {

        /// How a successful answer ends when its result is an object: the result's brace and the envelope's
        constexpr StringView kObjectResultEnd = "}}";

        [[nodiscard]] bool IsScriptError(const LogHistory& history, const LogRecord& record, StringView category) {
            return record.level >= LogLevel::Error && history.GetCategoryName(record.category) == category;
        }

        [[nodiscard]] bool IsScriptWarning(const LogHistory& history, const LogRecord& record, StringView category) {
            return record.level == LogLevel::Warning && history.GetCategoryName(record.category) == category;
        }

        /// A script error is its message and a stack trace; the message alone says what failed and where
        StringView FirstLine(StringView message) {
            return CutControlText(message.substr(0, message.find_first_of("\r\n")), kMaxScriptErrorBytes);
        }

        /// Adds to the open result object of @p response the newest lines of [@p from, @p next) that @p matches, under @p key, and the count
        /// of the older ones under @p moreKey. Writes nothing when none match
        void AppendLines(String& response, const LogHistory& history, uint64_t from, uint64_t next, StringView key, StringView moreKey, FunctionRef<bool(const LogRecord&)> matches) {
            const uint64_t oldest = next - history.Size();
            size_t count = 0;
            for (uint64_t sequence = from; sequence < next; ++sequence) {
                count += matches(history.At(static_cast<size_t>(sequence - oldest))) ? 1 : 0;
            }
            if (count == 0) {
                return;
            }

            if (response.back() != '{') {
                response += ',';
            }
            size_t left = count > kMaxAnswerScriptErrors ? count - kMaxAnswerScriptErrors : 0;
            if (left > 0) {
                AppendFormat(response, "{}{},", moreKey, left);
            }
            response.append(key.data(), key.size());
            JsonWriter writer(response);
            writer.BeginArray();
            for (uint64_t sequence = from; sequence < next; ++sequence) {
                const LogRecord& record = history.At(static_cast<size_t>(sequence - oldest));
                if (!matches(record)) {
                    continue;
                }
                if (left > 0) {
                    --left;
                    continue;
                }
                writer.Value(FirstLine(StringView(record.message.data(), record.message.size())));
            }
            writer.EndArray();
        }

    }  // namespace

    void AppendScriptErrors(String& response, const ControlLog& log, StringView category, uint64_t& mark) {
        if (!StringView(response).ends_with(kObjectResultEnd)) {
            return;
        }
        LogEvent::Flush();

        const LogHistory& history = log.History();
        const uint64_t next = history.GetNextSequence();
        const uint64_t oldest = next - history.Size();  // the kept sequences are consecutive
        const uint64_t from = std::max(mark, oldest);
        mark = next;

        response.resize(response.size() - kObjectResultEnd.size());
        AppendLines(response, history, from, next, R"("scriptErrors":)", R"("moreScriptErrors":)", [&](const LogRecord& record) { return IsScriptError(history, record, category); });
        AppendLines(response, history, from, next, R"("scriptWarnings":)", R"("moreScriptWarnings":)", [&](const LogRecord& record) { return IsScriptWarning(history, record, category); });
        response.append(kObjectResultEnd.data(), kObjectResultEnd.size());
    }

    bool HasScriptErrors(const ControlLog& log, StringView category, uint64_t mark) {
        LogEvent::Flush();
        const LogHistory& history = log.History();
        const uint64_t next = history.GetNextSequence();
        const uint64_t oldest = next - history.Size();
        for (uint64_t sequence = std::max(mark, oldest); sequence < next; ++sequence) {
            if (IsScriptError(history, history.At(static_cast<size_t>(sequence - oldest)), category)) {
                return true;
            }
        }
        return false;
    }

}  // namespace BECore
