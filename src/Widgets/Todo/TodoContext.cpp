#include "TodoContext.h"

#include <BECore/Control/JsonWriter.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr char kReplacementForControl = ' ';
        constexpr unsigned char kFirstPrintable = 0x20;
        constexpr unsigned char kDelete = 0x7F;

        /// @p text cut at @p limit bytes, a control character as a blank, so a line stays one line
        String OneLine(StringView text, size_t limit) {
            String line(CutTodoText(text, limit));
            for (char& symbol : line) {
                if (static_cast<unsigned char>(symbol) < kFirstPrintable || static_cast<unsigned char>(symbol) == kDelete) {
                    symbol = kReplacementForControl;
                }
            }
            return line;
        }

        void WriteText(JsonWriter& writer, StringView key, const String& text) {
            if (!text.empty()) {
                writer.Member(key, StringView(OneLine(text, kMaxTodoContextTextBytes)));
            }
        }

        /// The keys in byte order, which is what WriteJsonSorted gives a stored context
        String Write(const TodoContextInput& input, size_t firstLog) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            WriteText(writer, "asset", input.asset);
            WriteText(writer, "branch", input.branch);
            WriteText(writer, "commit", input.commit);
            WriteText(writer, "game", input.game);
            if (firstLog < input.log.size()) {
                writer.Key("log");
                writer.BeginArray();
                for (size_t i = firstLog; i < input.log.size(); ++i) {
                    writer.Value(StringView(OneLine(input.log[i], kMaxTodoEventTextBytes)));
                }
                writer.EndArray();
            }
            WriteText(writer, "node", input.node);
            WriteText(writer, "scene", input.scene);
            WriteText(writer, "screenshot", input.screenshot);
            writer.EndObject();
            return text;
        }

        String UpperAscii(StringView text) {
            String upper(text);
            for (char& symbol : upper) {
                if (symbol >= 'a' && symbol <= 'z') {
                    symbol = static_cast<char>(symbol - 'a' + 'A');
                }
            }
            return upper;
        }

    }  // namespace

    String BuildTodoContext(const TodoContextInput& input, size_t maxBytes) {
        // Only the newest lines are asked for; a longer list from the caller is cut here too
        size_t firstLog = input.log.size() > kMaxTodoContextLogLines ? input.log.size() - kMaxTodoContextLogLines : 0;
        String text = Write(input, firstLog);
        while (text.size() > maxBytes && firstLog < input.log.size()) {
            ++firstLog;
            text = Write(input, firstLog);
        }
        return text;
    }

    Vector<String> FormatTodoLogTail(const LogHistory& history, size_t maxLines) {
        Vector<String> lines;
        for (size_t index = history.Size(); index > 0 && lines.size() < maxLines; --index) {
            const LogRecord& record = history.At(index - 1);
            if (record.level == LogLevel::Debug) {
                continue;
            }
            const StringView category = history.GetCategoryName(record.category);
            const String level = UpperAscii(EnumUtils<LogLevel>::ToString(record.level));
            const String line = Format("{} {} {}: {}", StringView(record.time), level, category, record.message);
            lines.push_back(OneLine(line, kMaxTodoEventTextBytes));
        }
        std::reverse(lines.begin(), lines.end());
        return lines;
    }

}  // namespace BECore
