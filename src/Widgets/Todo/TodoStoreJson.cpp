#include "TodoStoreJson.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr size_t kMaxEventValueBytes = 80;
        constexpr char kReplacementForControl = ' ';

        /// A string member read into a field, cut; a missing key or another type leaves the field as it was
        void ReadString(JsonView object, StringView key, String& out, size_t limit = kMaxTodoLabelBytes) {
            const Optional<JsonView> found = FindParam(object, key);
            if (!found || !found->IsString()) {
                return;
            }
            String text;
            found->ReadText(text);
            out = String(CutTodoText(text, limit));
        }

        void ReadBool(JsonView object, StringView key, bool& out) {
            if (const Optional<bool> value = GetParamBool(object, key)) {
                out = *value;
            }
        }

        void ReadStringList(JsonView object, StringView key, Vector<String>& out, size_t maxCount) {
            const Optional<JsonView> found = FindParam(object, key);
            if (!found || !found->IsArray()) {
                return;
            }
            for (const JsonView item : found->Items()) {
                if (out.size() >= maxCount) {
                    break;
                }
                String text;
                if (item.IsString() && item.ReadText(text) && !text.empty()) {
                    out.emplace_back(CutTodoText(text, kMaxTodoLabelBytes));
                }
            }
        }

        void ReadLinks(JsonView object, StringView key, Vector<TodoLink>& out) {
            const Optional<JsonView> found = FindParam(object, key);
            if (!found || !found->IsArray()) {
                return;
            }
            for (const JsonView item : found->Items()) {
                if (out.size() >= kMaxTodoLinks) {
                    break;
                }
                TodoLink link;
                ReadString(item, "id", link.id);
                if (link.id.empty()) {
                    continue;
                }
                ReadString(item, "area", link.area);
                ReadString(item, "status", link.status);
                ReadString(item, "title", link.title);
                out.push_back(std::move(link));
            }
        }

        /// The `context` object as sorted compact text; nothing for another kind of value or one too big to keep whole
        String ReadContext(JsonView object) {
            const Optional<JsonView> found = FindParam(object, "context");
            if (!found || !found->IsObject() || found->Size() == 0) {
                return {};
            }
            String text;
            JsonWriter writer(text);
            WriteJsonSorted(writer, *found);
            if (!writer.IsComplete() || text.size() > kMaxTodoTextBytes) {
                return {};
            }
            return text;
        }

        /// The `node` and `asset` strings of the `context` object, however big the whole context is
        void ReadContextAbout(JsonView row, TodoEntry& entry) {
            const Optional<JsonView> found = FindParam(row, "context");
            if (!found || !found->IsObject()) {
                return;
            }
            ReadString(*found, "node", entry.aboutNode, kMaxTodoContextPathBytes);
            ReadString(*found, "asset", entry.aboutAsset, kMaxTodoContextPathBytes);
        }

        /// A row needs a non-empty string `id` and a string `title`; anything else drops it
        Optional<TodoEntry> ReadEntry(JsonView row) {
            if (!row.IsObject()) {
                return std::nullopt;
            }
            TodoEntry entry;
            ReadString(row, "id", entry.id);
            const Optional<JsonView> title = FindParam(row, "title");
            if (entry.id.empty() || !title || !title->IsString()) {
                return std::nullopt;
            }
            ReadString(row, "title", entry.title);
            ReadString(row, "area", entry.area);
            ReadString(row, "status", entry.status);
            ReadString(row, "statusNote", entry.statusNote);
            ReadString(row, "statusDate", entry.statusDate);
            ReadString(row, "priority", entry.priority);
            ReadString(row, "branch", entry.branch);
            ReadString(row, "filedBy", entry.filedBy);
            ReadString(row, "updatedAt", entry.updatedAt);
            ReadString(row, "summary", entry.summary, kMaxTodoTextBytes);
            ReadString(row, "body", entry.body, kMaxTodoTextBytes);
            ReadBool(row, "inbox", entry.inbox);
            ReadBool(row, "areaStopped", entry.areaStopped);
            if (const Optional<int64_t> version = GetParamInt(row, "version")) {
                entry.version = *version;
            }
            ReadStringList(row, "tags", entry.tags, kMaxTodoTags);
            ReadLinks(row, "blockedBy", entry.blockedBy);
            ReadLinks(row, "blocks", entry.blocks);
            entry.context = ReadContext(row);
            ReadContextAbout(row, entry);
            return entry;
        }

        Optional<TodoArea> ReadArea(JsonView row) {
            if (!row.IsObject()) {
                return std::nullopt;
            }
            TodoArea area;
            ReadString(row, "id", area.id);
            if (area.id.empty()) {
                return std::nullopt;
            }
            ReadString(row, "title", area.title);
            ReadBool(row, "stopped", area.stopped);
            ReadBool(row, "held", area.held);
            return area;
        }

        Optional<TodoTag> ReadTag(JsonView row) {
            if (!row.IsObject()) {
                return std::nullopt;
            }
            TodoTag tag;
            ReadString(row, "name", tag.name);
            if (tag.name.empty()) {
                return std::nullopt;
            }
            if (const Optional<int64_t> entries = GetParamInt(row, "entries")) {
                tag.entries = *entries;
            }
            if (const Optional<int64_t> live = GetParamInt(row, "live")) {
                tag.live = *live;
            }
            return tag;
        }

        void AppendEventPair(String& text, StringView key, JsonView value) {
            if (text.size() >= kMaxTodoEventTextBytes) {
                return;
            }
            String shown;
            if (value.IsString()) {
                String decoded;
                value.ReadText(decoded);
                shown = String(CutTodoText(decoded, kMaxEventValueBytes));
            } else if (value.IsNumber() || value.IsBool()) {
                shown = String(value.Raw());
            } else {
                return;
            }
            if (!text.empty()) {
                text += ", ";
            }
            text.append(key.data(), key.size());
            text += '=';
            text += shown;
        }

        /// The scalars of an event's data, and of the objects directly in it, as `key=value` pairs
        String DescribeEventData(JsonView row) {
            String text;
            if (const Optional<JsonView> plan = FindParam(row, "plan"); plan && plan->IsString()) {
                AppendEventPair(text, "plan", *plan);
            }
            const Optional<JsonView> data = FindParam(row, "data");
            if (data && data->IsObject()) {
                for (const JsonMember member : data->Members()) {
                    String key;
                    member.key.ReadText(key);
                    if (member.value.IsObject()) {
                        for (const JsonMember inner : member.value.Members()) {
                            String innerKey;
                            inner.key.ReadText(innerKey);
                            AppendEventPair(text, Format("{}.{}", key, innerKey), inner.value);
                        }
                    } else {
                        AppendEventPair(text, key, member.value);
                    }
                }
            }
            return String(CutTodoText(text, kMaxTodoEventTextBytes));
        }

        Optional<TodoEvent> ReadEvent(JsonView row) {
            if (!row.IsObject()) {
                return std::nullopt;
            }
            TodoEvent event;
            ReadString(row, "kind", event.kind);
            if (event.kind.empty()) {
                return std::nullopt;
            }
            String at;
            ReadString(row, "at", at);
            constexpr size_t kSecondsEnd = 19;
            event.time = String(CutTodoText(at, kSecondsEnd));
            ReadString(row, "actor", event.actor);
            event.text = DescribeEventData(row);
            return event;
        }

        /// The tape of @p text without a byte order mark; the error is a sentence for the panel
        std::expected<void, String> Tokenize(JsonTape& tape, StringView text) {
            if (const auto parsed = tape.Parse(WithoutTodoBom(text)); !parsed) {
                return std::unexpected(Format("the answer is no JSON: {} at offset {}", parsed.error().message, parsed.error().offset));
            }
            return {};
        }

        template <typename T, typename TRead>
        std::expected<TodoRows<T>, String> ParseRows(StringView text, StringView what, size_t cap, TRead read) {
            JsonTape tape;
            if (auto tokenized = Tokenize(tape, text); !tokenized) {
                return std::unexpected(std::move(tokenized.error()));
            }
            const JsonView root(tape, 0);
            if (!root.IsArray()) {
                return std::unexpected(Format("the answer is no list of {}", what));
            }
            TodoRows<T> result;
            for (const JsonView item : root.Items()) {
                if (result.rows.size() >= cap) {
                    result.capped = true;
                    break;
                }
                if (Optional<T> row = read(item)) {
                    result.rows.push_back(std::move(*row));
                } else {
                    ++result.dropped;
                }
            }
            if (result.dropped > 0 || result.capped) {
                LOG_WARNING("Todo store: {} {} dropped as malformed{}", result.dropped, what, result.capped ? ", the list was cut at the cap" : "");
            }
            return result;
        }

        /// A refusal's text on one line: a control character is a blank, the ends are trimmed, the length is bounded
        String Printable(StringView text) {
            String line(CutTodoText(text, kMaxTodoRefusalBytes));
            for (char& symbol : line) {
                if (static_cast<unsigned char>(symbol) < ' ' || symbol == '\x7F') {
                    symbol = kReplacementForControl;
                }
            }
            const size_t first = line.find_first_not_of(' ');
            if (first == String::npos) {
                return {};
            }
            return String(line.substr(first, line.find_last_not_of(' ') - first + 1));
        }

    }  // namespace

    std::expected<TodoRows<TodoEntry>, String> ParseTodoEntries(StringView text) {
        return ParseRows<TodoEntry>(text, "entries", kMaxTodoEntries, [](JsonView row) { return ReadEntry(row); });
    }

    std::expected<TodoEntry, String> ParseTodoEntry(StringView text) {
        JsonTape tape;
        if (auto tokenized = Tokenize(tape, text); !tokenized) {
            return std::unexpected(std::move(tokenized.error()));
        }
        if (Optional<TodoEntry> entry = ReadEntry(JsonView(tape, 0))) {
            return std::move(*entry);
        }
        return std::unexpected(String("the answer is no entry"));
    }

    std::expected<TodoRows<TodoArea>, String> ParseTodoAreas(StringView text) {
        return ParseRows<TodoArea>(text, "areas", kMaxTodoAreas, [](JsonView row) { return ReadArea(row); });
    }

    std::expected<TodoRows<TodoTag>, String> ParseTodoTags(StringView text) {
        return ParseRows<TodoTag>(text, "tags", kMaxTodoTagRows, [](JsonView row) { return ReadTag(row); });
    }

    std::expected<TodoRows<TodoEvent>, String> ParseTodoEvents(StringView text) {
        return ParseRows<TodoEvent>(text, "events", kMaxTodoEvents, [](JsonView row) { return ReadEvent(row); });
    }

    String ParseTodoRefusal(StringView text) {
        JsonTape tape;
        if (!tape.Parse(WithoutTodoBom(text))) {
            return {};
        }
        const Optional<JsonView> detail = FindParam(JsonView(tape, 0), "detail");
        if (!detail) {
            return {};
        }
        String line;
        if (detail->IsString()) {
            detail->ReadText(line);
        } else if (detail->IsArray()) {
            for (const JsonView item : detail->Items()) {
                String one;
                if (item.IsString()) {
                    item.ReadText(one);
                } else if (const Optional<JsonView> message = FindParam(item, "msg"); message && message->IsString()) {
                    message->ReadText(one);
                }
                if (one.empty()) {
                    continue;
                }
                if (!line.empty()) {
                    line += "; ";
                }
                line += one;
                if (line.size() > kMaxTodoRefusalBytes) {
                    break;
                }
            }
        }
        return Printable(line);
    }

    void WriteTodoNewEntryObject(JsonWriter& writer, const TodoNewEntry& entry, StringView refusal, StringView store, bool sent) {
        JsonTape contextTape;
        const bool hasContext = !entry.context.empty() && contextTape.Parse(entry.context) && JsonView(contextTape, 0).IsObject();

        writer.BeginObject();
        writer.Member("area", StringView(entry.area));
        writer.Member("body", StringView(entry.body));
        if (hasContext) {
            writer.Key("context");
            WriteJsonSorted(writer, JsonView(contextTape, 0));
        }
        writer.Member("id", StringView(entry.id));
        if (entry.inbox) {
            writer.Member("inbox", true);
        }
        const auto writeList = [&writer](StringView key, const Vector<String>& list) {
            if (list.empty()) {
                return;
            }
            writer.Key(key);
            writer.BeginArray();
            for (const String& item : list) {
                writer.Value(StringView(item));
            }
            writer.EndArray();
        };
        writeList("newTags", entry.newTags);
        if (!entry.priority.empty()) {
            writer.Member("priority", StringView(entry.priority));
        }
        if (!refusal.empty()) {
            writer.Member("refusal", refusal);
        }
        if (sent) {
            writer.Member("sent", true);
        }
        if (!entry.status.empty()) {
            writer.Member("status", StringView(entry.status));
        }
        if (!store.empty()) {
            writer.Member("store", store);
        }
        writeList("tags", entry.tags);
        writer.Member("title", StringView(entry.title));
        writer.EndObject();
    }

    String WriteTodoNewEntry(const TodoNewEntry& entry) {
        String text;
        JsonWriter writer(text);
        WriteTodoNewEntryObject(writer, entry, {});
        return text;
    }

    std::expected<TodoNewEntry, String> ParseTodoNewEntry(StringView text) {
        JsonTape tape;
        if (auto tokenized = Tokenize(tape, text); !tokenized) {
            return std::unexpected(std::move(tokenized.error()));
        }
        const JsonView row(tape, 0);
        TodoNewEntry entry;
        if (row.IsObject()) {
            ReadString(row, "id", entry.id);
            ReadString(row, "title", entry.title);
        }
        if (entry.id.empty() || entry.title.empty()) {
            return std::unexpected(String("the text is no entry: it needs an id and a title"));
        }
        ReadString(row, "area", entry.area);
        ReadString(row, "body", entry.body, kMaxTodoTextBytes);
        ReadString(row, "status", entry.status);
        ReadString(row, "priority", entry.priority);
        ReadBool(row, "inbox", entry.inbox);
        ReadStringList(row, "tags", entry.tags, kMaxTodoTags);
        ReadStringList(row, "newTags", entry.newTags, kMaxTodoTags);
        entry.context = ReadContext(row);
        return entry;
    }

}  // namespace BECore
