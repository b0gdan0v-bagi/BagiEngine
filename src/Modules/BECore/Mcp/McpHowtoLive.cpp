#include "McpHowtoLive.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>

namespace BECore {

    namespace {

        constexpr int64_t kLiveRequestId = 1;
        /// The longest `query` of `list_types`; a longer word is not asked of it
        constexpr size_t kListTypesMaxQueryBytes = 64;
        constexpr int kListTypesRows = 5;
        constexpr StringView kHelpMatch = "help";

        /// How many calls a word makes: `editor_commands`, then `list_types` when the word fits its query
        bool AsksTypes(const String& word) {
            return word.size() <= kListTypesMaxQueryBytes;
        }

        size_t WordCount(const Vector<String>& words) {
            return std::min(words.size(), kHowtoLiveMaxWords);
        }

        void WriteCall(JsonWriter& writer, StringView method, const String& word, bool withLimit) {
            writer.BeginObject();
            writer.Member("method", method);
            writer.Key("params");
            writer.BeginObject();
            if (withLimit) {
                writer.Member("limit", kListTypesRows);
            }
            writer.Member("query", StringView(word));
            writer.EndObject();
            writer.EndObject();
        }

        /// A row and the number of per-word answers that held it
        template <typename TRow>
        struct Ranked {
            String key;
            TRow row;
            size_t seen = 0;
            size_t lastWord = 0;
        };

        /// Counts @p name once for @p word; a name seen first becomes a row made by @p make
        template <typename TRow, typename TMake>
        void Note(Vector<Ranked<TRow>>& rows, const String& name, size_t word, TMake&& make) {
            for (Ranked<TRow>& entry : rows) {
                if (entry.key == name) {
                    if (entry.lastWord != word) {
                        entry.lastWord = word;
                        ++entry.seen;
                    }
                    return;
                }
            }
            rows.push_back(Ranked<TRow>{name, make(), 1, word});
        }

        /// The best rows: the most seen first, the first appearance of equal ones
        template <typename TRow>
        Vector<TRow> TakeBest(Vector<Ranked<TRow>>& rows) {
            Vector<TRow> best;
            while (best.size() < kHowtoLiveMaxRows) {
                size_t top = rows.size();
                for (size_t index = 0; index < rows.size(); ++index) {
                    if (rows[index].seen > 0 && (top == rows.size() || rows[index].seen > rows[top].seen)) {
                        top = index;
                    }
                }
                if (top == rows.size()) {
                    break;
                }
                best.push_back(std::move(rows[top].row));
                rows[top].seen = 0;
            }
            return best;
        }

        void ReadCommands(JsonView result, const String& word, size_t wordIndex, Vector<Ranked<McpHowtoCommand>>& rows) {
            const Optional<JsonView> listed = FindParam(result, "rows");
            if (!listed || !listed->IsArray()) {
                return;
            }
            for (const JsonView row : listed->Items()) {
                const Optional<String> id = GetParamString(row, "id");
                if (!id || id->empty()) {
                    continue;
                }
                const String label = GetParamString(row, "label").value_or(String());
                if (!ContainsLowered(*id, word) && !ContainsLowered(label, word)) {
                    continue;
                }
                Note(rows, *id, wordIndex, [&] {
                    McpHowtoCommand made;
                    made.id = *id;
                    made.label = label;
                    made.read = Format("editor_commands(id=\"{}\")", *id);
                    return made;
                });
            }
        }

        void ReadTypes(JsonView result, size_t wordIndex, Vector<Ranked<McpHowtoType>>& rows) {
            const Optional<JsonView> listed = FindParam(result, "types");
            if (!listed || !listed->IsArray()) {
                return;
            }
            for (const JsonView row : listed->Items()) {
                const Optional<String> name = GetParamString(row, "name");
                if (!name || name->empty()) {
                    continue;
                }
                Note(rows, *name, wordIndex, [&] {
                    McpHowtoType made;
                    made.name = *name;
                    made.match = GetParamString(row, "match").value_or(String("name"));
                    made.field = GetParamString(row, "field").value_or(String());
                    made.read = StringView(made.match) == kHelpMatch ? Format("describe_type(name=\"{}\", fields=[\"help\"])", *name) : Format("describe_type(name=\"{}\")", *name);
                    return made;
                });
            }
        }

    }  // namespace

    char AsciiLower(char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }

    bool ContainsLowered(StringView haystack, StringView word) {
        if (word.size() > haystack.size()) {
            return false;
        }
        for (size_t start = 0; start + word.size() <= haystack.size(); ++start) {
            size_t length = 0;
            while (length < word.size() && AsciiLower(haystack[start + length]) == word[length]) {
                ++length;
            }
            if (length == word.size()) {
                return true;
            }
        }
        return false;
    }

    String MakeHowtoLiveRequest(const Vector<String>& words) {
        String text;
        JsonWriter writer(text);
        writer.BeginObject();
        writer.Member("id", kLiveRequestId);
        writer.Member("method", "batch");
        writer.Key("params");
        writer.BeginObject();
        writer.Key("calls");
        writer.BeginArray();
        for (size_t index = 0; index < WordCount(words); ++index) {
            WriteCall(writer, "editor_commands", words[index], false);
            if (AsksTypes(words[index])) {
                WriteCall(writer, "list_types", words[index], true);
            }
        }
        writer.EndArray();
        writer.Member("continueOnError", true);
        writer.EndObject();
        writer.EndObject();
        return text;
    }

    McpHowtoLive ReadHowtoLive(StringView reply, const Vector<String>& words) {
        JsonTape tape;
        if (!tape.Parse(reply).has_value()) {
            return {};
        }
        const JsonView root(tape, 0);
        if (GetParamBool(root, "ok") != true) {
            return {};
        }
        const Optional<JsonView> result = FindParam(root, "result");
        const Optional<JsonView> results = result ? FindParam(*result, "results") : std::nullopt;
        if (!results || !results->IsArray()) {
            return {};
        }
        Vector<JsonView> entries;
        for (const JsonView entry : results->Items()) {
            entries.push_back(entry);
        }

        Vector<Ranked<McpHowtoCommand>> commands;
        Vector<Ranked<McpHowtoType>> types;
        size_t next = 0;
        // The layout of the calls is the one MakeHowtoLiveRequest wrote; a batch that stopped early has fewer entries
        const auto answerOf = [&entries](size_t index) -> Optional<JsonView> {
            if (index >= entries.size() || GetParamBool(entries[index], "ok") != true) {
                return std::nullopt;
            }
            return FindParam(entries[index], "result");
        };
        for (size_t wordIndex = 0; wordIndex < WordCount(words); ++wordIndex) {
            if (const Optional<JsonView> answer = answerOf(next++)) {
                ReadCommands(*answer, words[wordIndex], wordIndex, commands);
            }
            if (AsksTypes(words[wordIndex])) {
                if (const Optional<JsonView> answer = answerOf(next++)) {
                    ReadTypes(*answer, wordIndex, types);
                }
            }
        }

        McpHowtoLive live;
        live.commands = TakeBest(commands);
        live.types = TakeBest(types);
        return live;
    }

}  // namespace BECore
