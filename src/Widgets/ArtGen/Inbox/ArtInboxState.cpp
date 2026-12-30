#include "ArtInboxState.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <Widgets/EditorLayout/UserFile.h>

namespace BECore {

    namespace {

        constexpr StringView kStateLockFile = "inbox.json.lock";
        constexpr size_t kMaxStateBytes = 8 * 1024 * 1024;
        constexpr int kStateIndent = 2;

        void ReadSeeds(JsonView list, Vector<int64_t>& seeds) {
            for (const JsonView item : list.Items()) {
                if (const Optional<int64_t> seed = item.AsInt64()) {
                    seeds.push_back(*seed);
                }
            }
        }

        void WriteSeeds(JsonWriter& writer, StringView key, const Vector<int64_t>& seeds) {
            writer.Key(key);
            writer.BeginArray();
            for (const int64_t seed : seeds) {
                writer.Value(seed);
            }
            writer.EndArray();
        }

        /// `{"<seed>": "chosen" | "rejected"}`
        void ReadServerWords(JsonView words, ArtInboxMark& mark) {
            String key;
            String word;
            for (const JsonMember member : words.Members()) {
                if (!member.key.ReadText(key) || !member.value.ReadText(word)) {
                    continue;
                }
                const Optional<int64_t> seed = StringUtils::ParseNumber<int64_t>(StringView(key));
                const Optional<ArtInboxChoice> choice = ParseArtGenGpuChoice(StringView(word));
                if (seed && choice) {
                    mark.SetServerWord(*seed, *choice);
                }
            }
        }

        ArtInboxMark ReadMark(JsonView value) {
            ArtInboxMark mark;
            if (const Optional<JsonView> seen = value.Find("seen")) {
                mark.seen = seen->AsBool().value_or(false);
            }
            if (const Optional<JsonView> seeds = value.Find("seenSeeds"); seeds && seeds->IsArray()) {
                ReadSeeds(*seeds, mark.seenSeeds);
            }
            if (const Optional<JsonView> chosen = value.Find("chosen")) {
                if (chosen->IsArray()) {
                    ReadSeeds(*chosen, mark.chosen.emplace());
                } else if (const Optional<int64_t> seed = chosen->AsInt64()) {
                    // A file of an editor that held one choice per order
                    mark.chosen = Vector<int64_t>{*seed};
                }
            }
            if (const Optional<JsonView> rejected = value.Find("rejected"); rejected && rejected->IsArray()) {
                ReadSeeds(*rejected, mark.rejected);
            }
            if (const Optional<JsonView> server = value.Find("server"); server && server->IsObject()) {
                ReadServerWords(*server, mark);
            }
            if (const Optional<JsonView> accepted = value.Find("accepted")) {
                accepted->ReadText(mark.accepted);
            }
            return mark;
        }

    }  // namespace

    bool ArtInboxMark::HasSeen(int64_t seed) const {
        return std::find(seenSeeds.begin(), seenSeeds.end(), seed) != seenSeeds.end();
    }

    bool ArtInboxMark::IsRejected(int64_t seed) const {
        return std::find(rejected.begin(), rejected.end(), seed) != rejected.end();
    }

    ArtInboxChoice ArtInboxMark::ServerWordOf(int64_t seed) const {
        const auto it = std::find_if(server.begin(), server.end(), [seed](const ArtInboxWord& word) { return word.seed == seed; });
        return it != server.end() ? it->choice : ArtInboxChoice::None;
    }

    void ArtInboxMark::SetServerWord(int64_t seed, ArtInboxChoice word) {
        server.erase(std::remove_if(server.begin(), server.end(), [seed](const ArtInboxWord& known) { return known.seed == seed; }), server.end());
        if (word != ArtInboxChoice::None) {
            server.push_back(ArtInboxWord{seed, word});
        }
    }

    std::expected<ArtInboxState, String> ArtInboxState::Load(const Path& appRoot, String& notice) {
        notice.clear();
        ArtInboxState state;
        const Path path = FileOf(appRoot);
        const UserFileRead read = ReadUserFile(path, kMaxStateBytes);
        if (read.state == UserFileState::Absent) {
            return state;
        }
        if (read.state == UserFileState::Unreadable) {
            return std::unexpected(Format("{} cannot be read, so it is left as it is", ArtInboxState::kFileName));
        }
        JsonTape tape;
        if (read.state == UserFileState::Broken || !tape.Parse(StringView(read.text)) || !JsonView(tape, 0).IsObject()) {
            const auto target = MoveUserFileAside(path);
            if (!target) {
                return std::unexpected(Format("{} does not read: {}", kFileName, target.error()));
            }
            LOG_WARNING("Art inbox: '{}' does not read; kept as '{}'", path.View(), target->View());
            notice = Format("{} did not read; it was kept as {}", kFileName, PathFilename(target->View()));
            return state;
        }
        const JsonView root(tape, 0);
        if (const Optional<JsonView> orders = root.Find("orders"); orders && orders->IsObject()) {
            String id;
            for (const JsonMember member : orders->Members()) {
                if (member.key.ReadText(id) && member.value.IsObject()) {
                    state._marks[id] = ReadMark(member.value);
                }
            }
        }
        if (const Optional<JsonView> fetched = root.Find("fetched"); fetched && fetched->IsArray()) {
            String id;
            for (const JsonView item : fetched->Items()) {
                if (item.ReadText(id)) {
                    state.NoteFetched(StringView(id));
                }
            }
        }
        return state;
    }

    std::expected<void, String> ArtInboxState::Save(const Path& appRoot) const {
        return WriteFileAtomically(FileOf(appRoot).View(), StringView(ToText()));
    }

    Path ArtInboxState::FileOf(const Path& appRoot) {
        return appRoot / kArtGenOutFolder / kFileName;
    }

    Path ArtInboxState::LockFileOf(const Path& appRoot) {
        return appRoot / kArtGenOutFolder / kStateLockFile;
    }

    String ArtInboxState::ToText() const {
        Vector<String> ids;
        ids.reserve(_marks.size());
        for (const auto& [id, mark] : _marks) {
            ids.push_back(id);
        }
        std::sort(ids.begin(), ids.end());

        String text;
        JsonWriter writer(text, kStateIndent);
        writer.BeginObject();
        writer.Key("fetched");
        writer.BeginArray();
        for (const String& id : _fetched) {
            writer.Value(StringView(id));
        }
        writer.EndArray();
        writer.Key("orders");
        writer.BeginObject();
        for (const String& id : ids) {
            const ArtInboxMark& mark = *Find(StringView(id));
            writer.Key(StringView(id));
            writer.BeginObject();
            if (!mark.accepted.empty()) {
                writer.Member("accepted", StringView(mark.accepted));
            }
            if (mark.chosen) {
                WriteSeeds(writer, "chosen", *mark.chosen);
            }
            if (!mark.rejected.empty()) {
                WriteSeeds(writer, "rejected", mark.rejected);
            }
            writer.Member("seen", mark.seen);
            if (!mark.seenSeeds.empty()) {
                WriteSeeds(writer, "seenSeeds", mark.seenSeeds);
            }
            if (!mark.server.empty()) {
                writer.Key("server");
                writer.BeginObject();
                for (const ArtInboxWord& word : mark.server) {
                    writer.Member(StringView(Format("{}", word.seed)), ArtGenGpuChoiceWord(word.choice));
                }
                writer.EndObject();
            }
            writer.EndObject();
        }
        writer.EndObject();
        writer.EndObject();
        text += '\n';
        return text;
    }

    const ArtInboxMark* ArtInboxState::Find(StringView id) const {
        const auto it = _marks.find(String(id));
        return it != _marks.end() ? &it->second : nullptr;
    }

    ArtInboxMark& ArtInboxState::At(StringView id) {
        return _marks[String(id)];
    }

    bool ArtInboxState::IsFetched(StringView serverId) const {
        return std::any_of(_fetched.begin(), _fetched.end(), [serverId](const String& id) { return StringView(id) == serverId; });
    }

    void ArtInboxState::NoteFetched(StringView serverId) {
        if (!IsFetched(serverId)) {
            _fetched.emplace_back(serverId);
        }
    }

}  // namespace BECore
