#include "AgentChatStream.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Utils/AsciiText.h>
#include <cmath>

namespace BECore {

    namespace {

        /// Code points of a tool row's summary; the session cuts again to its own limit of bytes
        constexpr size_t kMaxSummaryChars = 120;
        constexpr size_t kMaxErrorChars = 600;
        constexpr size_t kMaxStrayLines = 5;
        constexpr StringView kEllipsis = "\xE2\x80\xA6";
        constexpr StringView kImageMark = "[image]";
        constexpr StringView kBlockSeparator = "\n\n";
        constexpr StringView kSuccess = "success";
        constexpr StringView kUnknownTool = "tool";

        bool IsSpace(char letter) {
            return letter == ' ' || (letter >= '\t' && letter <= '\r');
        }

        bool StartsCodePoint(char byte) {
            constexpr uint8_t kContinuationMask = 0xC0;
            constexpr uint8_t kContinuation = 0x80;
            return (static_cast<uint8_t>(byte) & kContinuationMask) != kContinuation;
        }

        /// @p text on one line: a run of whitespace is one space, and a line over @p maxChars code points is cut and ends in an ellipsis. Reads no
        /// further than the cut, since a result may be megabytes
        String OneLine(StringView text, size_t maxChars) {
            String line;
            size_t chars = 0;
            size_t cut = 0;  // where the ellipsis goes when the line turns out too long
            const auto add = [&](StringView codePoint) {
                if (chars == maxChars) {
                    return false;
                }
                line.append(codePoint.data(), codePoint.size());
                if (++chars == maxChars - 1) {
                    cut = line.size();
                }
                return true;
            };
            bool space = false;
            size_t start = 0;
            while (start < text.size()) {
                if (IsSpace(text[start])) {
                    space = !line.empty();
                    ++start;
                    continue;
                }
                size_t end = start + 1;
                while (end < text.size() && !StartsCodePoint(text[end])) {
                    ++end;
                }
                if ((space && !add(" ")) || !add(text.substr(start, end - start))) {
                    line.resize(cut);
                    if (!line.empty() && line.back() == ' ') {
                        line.pop_back();
                    }
                    line.append(kEllipsis.data(), kEllipsis.size());
                    return line;
                }
                space = false;
                start = end;
            }
            return line;
        }

        String StringMember(JsonView object, StringView key) {
            return GetParamString(object, key).value_or(String());
        }

        /// The member @p key when it is an object, else a view that reads as nothing
        JsonView ObjectMember(JsonView object, StringView key) {
            const Optional<JsonView> member = FindParam(object, key);
            return member && member->IsObject() ? *member : JsonView();
        }

        /// The blocks of the message of an `assistant` or `user` event; nothing when it has none
        JsonView Content(JsonView message) {
            const Optional<JsonView> content = FindParam(message, "content");
            return content && content->IsArray() ? *content : JsonView();
        }

        String SummarizeInput(JsonView input) {
            if (!input.IsValid() || input.IsNull() || ((input.IsObject() || input.IsArray()) && input.Size() == 0)) {
                return {};
            }
            String text;
            JsonWriter writer(text);
            WriteJson(writer, input);
            return OneLine(text, kMaxSummaryChars);
        }

        /// The text of one block of a result: a plain string is itself, a picture is a mark
        String BlockText(JsonView block) {
            String text;
            if (block.ReadText(text)) {
                return text;
            }
            return StringMember(block, "type") == "image" ? String(kImageMark) : StringMember(block, "text");
        }

        String SummarizeResult(JsonView content) {
            if (!content.IsValid() || content.IsNull()) {
                return {};
            }
            if (content.IsString() || content.IsObject()) {
                return OneLine(BlockText(content), kMaxSummaryChars);
            }
            if (!content.IsArray()) {
                return OneLine(content.Raw(), kMaxSummaryChars);
            }
            String joined;
            for (const JsonView block : content.Items()) {
                joined += BlockText(block);
                joined.push_back(' ');
            }
            return OneLine(joined, kMaxSummaryChars);
        }

        /// A count of `usage`: none when it is not an integer of 0 or more
        Optional<uint64_t> Count(JsonView usage, StringView key) {
            const Optional<int64_t> value = GetParamInt(usage, key);
            if (!value || *value < 0) {
                return std::nullopt;
            }
            return static_cast<uint64_t>(*value);
        }

    }  // namespace

    AgentChatStreamParser::AgentChatStreamParser(StringView serverName) : _toolPrefix(Format("mcp__{}__", serverName)) {}

    void AgentChatStreamParser::Feed(StringView line, Vector<AgentChatStreamEvent>& events) {
        line = AsciiText::TrimWhitespace(line);
        if (line.empty()) {
            return;
        }
        if (!_tape.Parse(line)) {
            if (_stray.size() == kMaxStrayLines) {
                _stray.erase(_stray.begin());
            }
            _stray.push_back(OneLine(line, kMaxErrorChars));
            return;
        }
        const JsonView event(_tape, 0);
        const String type = StringMember(event, "type");
        if (type == "system") {
            ReadSystem(event);
        } else if (type == "stream_event") {
            ReadStreamEvent(event, events);
        } else if (type == "assistant") {
            ReadAssistant(event, events);
        } else if (type == "user") {
            ReadUser(event, events);
        } else if (type == "result") {
            ReadResult(event, events);
        }
    }

    String AgentChatStreamParser::GetStrayText() const {
        String text;
        for (const String& line : _stray) {
            if (!text.empty()) {
                text += " | ";
            }
            text += line;
        }
        return text;
    }

    void AgentChatStreamParser::ReadSystem(JsonView event) {
        if (const Optional<String> id = GetParamString(event, "session_id"); id && StringMember(event, "subtype") == "init") {
            _sessionId = *id;
        }
    }

    void AgentChatStreamParser::ReadStreamEvent(JsonView event, Vector<AgentChatStreamEvent>& events) {
        const JsonView inner = ObjectMember(event, "event");
        const String type = StringMember(inner, "type");
        if (type == "message_start") {
            _messageId = StringMember(ObjectMember(inner, "message"), "id");
        } else if (type == "content_block_start") {
            _breakBeforeText = StringMember(ObjectMember(inner, "content_block"), "type") == "text";
        } else if (type == "content_block_delta") {
            const JsonView delta = ObjectMember(inner, "delta");
            Optional<String> text = GetParamString(delta, "text");
            if (!text || StringMember(delta, "type") != "text_delta") {
                return;
            }
            if (!_messageId.empty() && (_streamedMessages.empty() || _streamedMessages.back() != _messageId)) {
                _streamedMessages.push_back(_messageId);
            }
            const bool newBlock = _breakBeforeText;
            _breakBeforeText = false;
            AddText(std::move(*text), newBlock, events);
        }
    }

    void AgentChatStreamParser::ReadAssistant(JsonView event, Vector<AgentChatStreamEvent>& events) {
        const JsonView message = ObjectMember(event, "message");
        const String messageId = StringMember(message, "id");
        const bool streamed = std::find(_streamedMessages.begin(), _streamedMessages.end(), messageId) != _streamedMessages.end();
        for (const JsonView block : Content(message).Items()) {
            const String type = StringMember(block, "type");
            if (type == "text" && !streamed) {
                if (Optional<String> text = GetParamString(block, "text")) {
                    AddText(std::move(*text), true, events);
                }
            } else if (type == "tool_use") {
                const Optional<String> id = GetParamString(block, "id");
                const Optional<String> name = GetParamString(block, "name");
                if (!id || !name) {
                    continue;
                }
                StringView label = *name;
                if (label.substr(0, _toolPrefix.size()) == _toolPrefix) {
                    label.remove_prefix(_toolPrefix.size());
                }
                _tools.push_back(Tool{*id, String(label)});
                _hasOutput = true;
                const Optional<JsonView> input = FindParam(block, "input");
                events.push_back(AgentChatToolCall{*id, String(label), AgentChatToolState::Running, SummarizeInput(input ? *input : JsonView())});
            }
        }
    }

    void AgentChatStreamParser::ReadUser(JsonView event, Vector<AgentChatStreamEvent>& events) {
        for (const JsonView block : Content(ObjectMember(event, "message")).Items()) {
            const Optional<String> id = GetParamString(block, "tool_use_id");
            if (!id || StringMember(block, "type") != "tool_result") {
                continue;
            }
            const auto tool = std::find_if(_tools.begin(), _tools.end(), [&id](const Tool& each) { return each.id == *id; });
            const bool failed = GetParamBool(block, "is_error").value_or(false);
            const Optional<JsonView> content = FindParam(block, "content");
            events.push_back(AgentChatToolCall{*id, tool == _tools.end() ? String(kUnknownTool) : tool->name, failed ? AgentChatToolState::Failed : AgentChatToolState::Done,
                                               SummarizeResult(content ? *content : JsonView())});
        }
    }

    void AgentChatStreamParser::ReadResult(JsonView event, Vector<AgentChatStreamEvent>& events) {
        _finished = true;
        if (const Optional<String> id = GetParamString(event, "session_id")) {
            _sessionId = *id;
        }
        const Optional<JsonView> subtype = FindParam(event, "subtype");
        const bool otherSubtype = subtype && StringMember(event, "subtype") != kSuccess;
        if (GetParamBool(event, "is_error").value_or(false) || otherSubtype) {
            const String text = OneLine(StringMember(event, "result"), kMaxErrorChars);
            if (!text.empty()) {
                _error = text;
            } else {
                const String kind = StringMember(event, "subtype");
                _error = Format("the run ended with {}", kind.empty() ? StringView("an error") : StringView(kind));
            }
        }
        const JsonView usage = ObjectMember(event, "usage");
        AgentChatUsage used;
        used.inputTokens = Count(usage, "input_tokens");
        used.outputTokens = Count(usage, "output_tokens");
        if (const Optional<double> cost = GetParamNumber(event, "total_cost_usd"); cost && std::isfinite(*cost) && *cost >= 0.0) {
            used.costUsd = *cost;
        }
        events.push_back(used);
    }

    void AgentChatStreamParser::AddText(String text, bool fromNewBlock, Vector<AgentChatStreamEvent>& events) {
        if (text.empty()) {
            return;
        }
        _hasOutput = true;
        if (fromNewBlock && _anyText) {
            text.insert(0, kBlockSeparator.data(), kBlockSeparator.size());
        }
        _anyText = true;
        events.push_back(AgentChatTextDelta{std::move(text)});
    }

}  // namespace BECore
