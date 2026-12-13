#pragma once

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Types/Types.h>
#include <Widgets/AgentChat/AgentChatSession.h>

namespace BECore {

    /// The next piece of the assistant's text
    struct AgentChatTextDelta {
        String text;
    };

    /// What a line of the stream says for the transcript. A tool call with an empty `summary` keeps the one its row has
    using AgentChatStreamEvent = Variant<AgentChatTextDelta, AgentChatToolCall, AgentChatUsage>;

    /**
     * @brief Reads the `stream-json` output of the `claude` program a line at a time, as `StreamParser` of tools/agentchat/agentchat_claude_code.py.
     * It knows no process. One object for one run.
     *
     * An unknown event or block type is ignored, because the format grows. A tool row is one short line: its name without the prefix of the server,
     * its input or its result with the whitespace collapsed and cut, a picture as `[image]` so its data never reaches the transcript.
     */
    class AgentChatStreamParser {
    public:
        /// @p serverName is the MCP server whose tool names are shown without their `mcp__<server>__`
        explicit AgentChatStreamParser(StringView serverName);

        /// Appends to @p events what @p line says
        void Feed(StringView line, Vector<AgentChatStreamEvent>& events);

        /// The conversation, to go on with in the next run; empty until the program told it
        [[nodiscard]] const String& GetSessionId() const {
            return _sessionId;
        }

        /// Whether the `result` of the run was read
        [[nodiscard]] bool IsFinished() const {
            return _finished;
        }

        /// Why the run failed, as its `result` said
        [[nodiscard]] const Optional<String>& GetError() const {
            return _error;
        }

        /// Whether the assistant wrote or called anything, from which on the program keeps the conversation
        [[nodiscard]] bool HasOutput() const {
            return _hasOutput;
        }

        /// The last lines that were no JSON, for the message of a run that ended with no result
        [[nodiscard]] String GetStrayText() const;

    private:
        struct Tool {
            String id;
            String name;
        };

        void ReadSystem(JsonView event);
        void ReadStreamEvent(JsonView event, Vector<AgentChatStreamEvent>& events);
        void ReadAssistant(JsonView event, Vector<AgentChatStreamEvent>& events);
        void ReadUser(JsonView event, Vector<AgentChatStreamEvent>& events);
        void ReadResult(JsonView event, Vector<AgentChatStreamEvent>& events);
        void AddText(String text, bool fromNewBlock, Vector<AgentChatStreamEvent>& events);

        const String _toolPrefix;
        JsonTape _tape;

        String _sessionId;
        Optional<String> _error;
        Vector<String> _stray;
        Vector<Tool> _tools;               // the calls so far: a result names only the id
        Vector<String> _streamedMessages;  // messages whose text came as deltas, not to be taken again
        String _messageId;                 // of the message being streamed
        bool _finished = false;
        bool _hasOutput = false;
        bool _anyText = false;
        bool _breakBeforeText = false;
    };

}  // namespace BECore
