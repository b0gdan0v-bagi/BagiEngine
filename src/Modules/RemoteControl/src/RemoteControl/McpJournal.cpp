#include "McpJournal.h"

#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Logger/LogTime.h>

namespace BECore {

    namespace {

        constexpr StringView kFilePrefix = "mcp-";
        constexpr StringView kFileSuffix = ".jsonl";
        constexpr StringView kTruncatedLine = "{\"truncated\":true}\n";

        /// The start of @p text that is @p maxBytes at most and ends between two UTF-8 characters
        StringView CutAtCharacter(StringView text, size_t maxBytes) {
            if (text.size() <= maxBytes) {
                return text;
            }
            constexpr uint8_t kMask = 0xC0;
            constexpr uint8_t kContinuation = 0x80;
            size_t length = maxBytes;
            while (length > 0 && (static_cast<uint8_t>(text[length]) & kMask) == kContinuation) {
                --length;
            }
            return text.substr(0, length);
        }

        bool IsJournalFile(StringView name) {
            return name.size() > kFilePrefix.size() + kFileSuffix.size() && name.starts_with(kFilePrefix) && name.ends_with(kFileSuffix);
        }

        /// A line of the journal has no line break in it: the ones of valid JSON are blanks between tokens
        String OnOneLine(StringView json) {
            String line(json.data(), json.size());
            std::replace_if(line.begin(), line.end(), [](char symbol) { return symbol == '\n' || symbol == '\r'; }, ' ');
            return line;
        }

        String MakeLine(const McpCallRecord& call) {
            const LocalLogTime now = GetLocalLogTime();
            String line;
            JsonWriter writer(line);
            writer.BeginObject();
            writer.Member("t",
                          Format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}.{:03}", now.tm.tm_year + 1900, now.tm.tm_mon + 1, now.tm.tm_mday, now.tm.tm_hour, now.tm.tm_min, now.tm.tm_sec, now.millisecond));
            writer.Member("client", call.client);
            writer.Member("tool", call.tool);
            writer.Key("params");
            const bool cut = call.params.size() > McpJournal::kMaxParamsBytes;
            if (call.params.empty()) {
                writer.Null();
            } else if (cut) {
                writer.Value(CutAtCharacter(call.params, McpJournal::kMaxParamsBytes));
            } else {
                writer.Raw(OnOneLine(call.params));
            }
            if (cut) {
                writer.Member("paramsCut", true);
            }
            writer.Member("ok", call.ok);
            writer.Member(call.ok ? "result" : "error", CutAtCharacter(call.text, McpJournal::kMaxResultBytes));
            writer.Member("ms", call.durationMs);
            writer.EndObject();
            line.push_back('\n');
            return line;
        }

    }  // namespace

    Optional<McpToolCall> ReadMcpToolCall(StringView body) {
        JsonTape tape;
        if (!tape.Parse(body)) {
            return std::nullopt;
        }
        const JsonView root(tape, 0);
        if (GetParamString(root, "method").value_or(String()) != "tools/call") {
            return std::nullopt;
        }
        const Optional<JsonView> params = FindParam(root, "params");
        const Optional<String> name = params ? GetParamString(*params, "name") : std::nullopt;
        if (!name) {
            return std::nullopt;
        }
        McpToolCall call;
        call.name = *name;
        if (const Optional<JsonView> arguments = FindParam(*params, "arguments")) {
            call.arguments = String(arguments->Raw().data(), arguments->Raw().size());
        }
        return call;
    }

    McpOutcome ReadMcpOutcome(StringView response) {
        JsonTape tape;
        if (!tape.Parse(response)) {
            return McpOutcome{.ok = false};
        }
        const JsonView root(tape, 0);
        if (const Optional<JsonView> error = FindParam(root, "error")) {
            return McpOutcome{.ok = false, .text = GetParamString(*error, "message").value_or(String())};
        }
        const Optional<JsonView> result = FindParam(root, "result");
        if (!result) {
            return McpOutcome{.ok = false};
        }
        McpOutcome outcome;
        outcome.ok = !GetParamBool(*result, "isError").value_or(false);
        if (const Optional<JsonView> content = FindParam(*result, "content")) {
            for (const JsonView item : content->Items()) {
                if (Optional<String> text = GetParamString(item, "text")) {
                    outcome.text = std::move(*text);
                    break;
                }
            }
        }
        return outcome;
    }

    void McpJournal::Tally(const McpCallRecord& call) {
        const LockGuard lock(_statsMutex);
        const auto found = std::find_if(_stats.begin(), _stats.end(), [&call](const McpClientStats& stats) { return StringView(stats.client) == call.client; });
        McpClientStats entry;
        if (found != _stats.end()) {
            entry = std::move(*found);
            _stats.erase(found);
        } else {
            if (_stats.size() >= kMaxTrackedClients) {
                _stats.erase(_stats.begin());
            }
            entry.client.assign(call.client.data(), call.client.size());
        }
        ++entry.calls;
        entry.lastTool.assign(call.tool.data(), call.tool.size());
        entry.lastOk = call.ok;
        if (call.ok) {
            entry.lastError.clear();
        } else {
            ++entry.errors;
            const StringView reason = CutAtCharacter(call.text, kMaxStatsErrorBytes);
            entry.lastError.assign(reason.data(), reason.size());
        }
        entry.lastCall = std::chrono::steady_clock::now();
        _stats.push_back(std::move(entry));
    }

    Vector<McpClientStats> McpJournal::GetClientStats() {
        const LockGuard lock(_statsMutex);
        return _stats;
    }

    void McpJournal::ForgetClient(StringView name) {
        const LockGuard lock(_statsMutex);
        const auto found = std::find_if(_stats.begin(), _stats.end(), [name](const McpClientStats& stats) { return StringView(stats.client) == name; });
        if (found != _stats.end()) {
            _stats.erase(found);
        }
    }

    void McpJournal::Record(const McpCallRecord& call) {
        Tally(call);
        String shown;
        AssignControlRecordText(shown, call.text);
        if (call.ok) {
            Logger::Info(kMcpJournalSite, "[{}] {} ok {} ms: {}", call.client, call.tool, call.durationMs, shown);
        } else {
            Logger::Error(kMcpJournalSite, "[{}] {} failed {} ms: {}", call.client, call.tool, call.durationMs, shown);
        }
        if (_settings.folder.empty()) {
            return;
        }
        const LockGuard lock(_mutex);
        if (_finished) {
            return;
        }
        if (!_file.IsOpen() && !Open()) {
            return;
        }
        Append(MakeLine(call));
    }

    bool McpJournal::Open() {
        _finished = true;
        if (auto made = CreateDirectories(_settings.folder); !made) {
            LOG_WARNING("MCP journal: no file is written: {}", made.error());
            return false;
        }
        Vector<String> names;
        const auto walked = WalkDirectory(_settings.folder, WalkMode::Folder, [&names](StringView name, FileKind kind) {
            if (kind == FileKind::File && IsJournalFile(name)) {
                names.emplace_back(name.data(), name.size());
            }
            return true;
        });
        if (!walked) {
            LOG_WARNING("MCP journal: the old files are not listed: {}", walked.error());
        }
        // The names carry the date and the time, so the order of the names is the order of the runs
        std::sort(names.begin(), names.end());
        const size_t keep = _settings.maxFiles > 0 ? _settings.maxFiles - 1 : 0;
        for (size_t i = 0; i + keep < names.size(); ++i) {
            if (auto removed = RemoveFile(Format("{}/{}", _settings.folder, names[i])); !removed) {
                LOG_WARNING("MCP journal: an old file stays: {}", removed.error());
            }
        }

        const LocalLogTime now = GetLocalLogTime();
        const String path = Format("{}/{}{:04}{:02}{:02}-{:02}{:02}{:02}{}", _settings.folder, kFilePrefix, now.tm.tm_year + 1900, now.tm.tm_mon + 1, now.tm.tm_mday, now.tm.tm_hour, now.tm.tm_min,
                                   now.tm.tm_sec, kFileSuffix);
        // A file of this second stays as it is (two runs in a second share it); a new one is made private first, for the mode
        if (!GetFileInfo(path)) {
            if (auto created = WritePrivateFile(path, ""); !created) {
                LOG_WARNING("MCP journal: no file is written: {}", created.error());
                return false;
            }
        }
        auto file = File::Open(path, FileMode::Append);
        if (!file) {
            LOG_WARNING("MCP journal: no file is written: {}", file.error());
            return false;
        }
        _file = std::move(*file);
        _bytes = GetFileInfo(path).value_or(FileInfo{}).size;
        _finished = false;
        return true;
    }

    void McpJournal::Append(StringView line) {
        const bool full = _bytes + line.size() > _settings.maxFileBytes;
        const StringView text = full ? kTruncatedLine : line;
        auto written = _file.Write(text);
        if (written) {
            written = _file.Flush();
        }
        _bytes += text.size();
        if (!written) {
            LOG_WARNING("MCP journal: the file is not written any more: {}", written.error());
        }
        if (full || !written) {
            _finished = true;
            _file = File();
        }
    }

}  // namespace BECore
