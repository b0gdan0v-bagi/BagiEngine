#pragma once

#include <BECore/File/File.h>
#include <BECore/Logger/LogSite.h>
#include <BECore/Threading/LockGuards.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    struct McpJournalSettings {
        /// The folder of the journal files; empty writes no file (the Console still gets its lines)
        String folder;
        size_t maxFileBytes = 4 * 1024 * 1024;
        /// Files `mcp-*.jsonl` that stay in the folder, the one of this run included
        size_t maxFiles = 10;
    };

    /// One `tools/call` served: what the journal and the Console line are made of. The views are read during McpJournal::Record() only
    struct McpCallRecord {
        StringView client;
        StringView tool;
        /// The `arguments` of the call as the client wrote them, empty for none
        StringView params;
        bool ok = true;
        /// The text of the result, or the reason of a failure
        StringView text;
        uint32_t durationMs = 0;
    };

    /// The tool and its arguments of a `tools/call` message
    struct McpToolCall {
        String name;
        /// The raw JSON of `params.arguments`, empty when the call has none
        String arguments;
    };

    /// What a response says of the call it answers
    struct McpOutcome {
        bool ok = true;
        /// The first text of the result's `content`, or the message of a JSON-RPC error
        String text;
    };

    /// The site of the journal's logger lines. Its file names no real source, only the module folder `Agent`, which is the Console's category
    inline constexpr LogSite kMcpJournalSite = MakeLogSite("Modules/Agent/McpJournal", 1);

    /// The call @p body asks for; nothing for any other message (and for text that is not JSON)
    [[nodiscard]] Optional<McpToolCall> ReadMcpToolCall(StringView body);

    /// A result with `isError: true` and a JSON-RPC `error` are failures; text that is not a response is a failure with no text
    [[nodiscard]] McpOutcome ReadMcpOutcome(StringView response);

    /**
     * @brief The record of what an agent did through the MCP server: one JSON Lines file per run, and a line of the logger for each call.
     *
     * The line is `{t, client, tool, params, ok, result | error, ms}`; a longer params or text is cut at a character (`paramsCut`). The file is
     * `mcp-<local date-time>.jsonl` in the folder, made at the first call with the mode of a private file, and the oldest files beyond
     * McpJournalSettings::maxFiles go first. At maxFileBytes one `{"truncated":true}` line ends it.
     *
     * Record() is called by the connection thread that served the call, never the main thread, and writes one line and flushes it. A failing
     * write is one warning and then no more file writes. No token is read or written: the journal sees no header.
     *
     * The logger line is of a synthetic site in `Modules/Agent/McpJournal`, so the Console lists it under the category `Agent` (a failed call is
     * an error, red) and its text filter finds a client; the site names no real file.
     */
    class McpJournal {
    public:
        static constexpr size_t kMaxParamsBytes = 2048;
        static constexpr size_t kMaxResultBytes = 1024;

        explicit McpJournal(McpJournalSettings settings) : _settings(std::move(settings)) {}

        McpJournal(const McpJournal&) = delete;
        McpJournal& operator=(const McpJournal&) = delete;

        /// Any thread
        void Record(const McpCallRecord& call);

    private:
        bool Open();
        void Append(StringView line);

        const McpJournalSettings _settings;
        Mutex _mutex{BE_LOCK_SITE("MCP journal")};
        File _file;              // guarded by _mutex
        size_t _bytes = 0;       // guarded by _mutex
        bool _finished = false;  // guarded by _mutex: the file is full or failed, nothing more is written
    };

}  // namespace BECore
