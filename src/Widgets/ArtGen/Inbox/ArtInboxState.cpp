#include "ArtInboxState.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <Widgets/ArtGen/ArtGenFileText.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>

namespace BECore {

    namespace {

        constexpr StringView kStateFile = "inbox.json";
        constexpr StringView kBadSuffix = ".bad";
        constexpr size_t kMaxStateBytes = 8 * 1024 * 1024;
        constexpr int kStateIndent = 2;

        Path StatePath(const Path& appRoot) {
            return appRoot / kArtGenOutFolder / kStateFile;
        }

        ArtInboxMark ReadMark(JsonView value) {
            ArtInboxMark mark;
            if (const Optional<JsonView> seen = value.Find("seen")) {
                mark.seen = seen->AsBool().value_or(false);
            }
            if (const Optional<JsonView> chosen = value.Find("chosen")) {
                mark.chosen = chosen->AsInt64();
            }
            if (const Optional<JsonView> rejected = value.Find("rejected"); rejected && rejected->IsArray()) {
                for (const JsonView item : rejected->Items()) {
                    if (const Optional<int64_t> seed = item.AsInt64()) {
                        mark.rejected.push_back(*seed);
                    }
                }
            }
            if (const Optional<JsonView> accepted = value.Find("accepted")) {
                accepted->ReadText(mark.accepted);
            }
            return mark;
        }

    }  // namespace

    bool ArtInboxMark::IsRejected(int64_t seed) const {
        return std::find(rejected.begin(), rejected.end(), seed) != rejected.end();
    }

    ArtInboxState ArtInboxState::Load(const Path& appRoot) {
        ArtInboxState state;
        const Path path = StatePath(appRoot);
        if (!GetFileInfo(path.View())) {
            return state;
        }
        const auto text = ReadTextFile(path.View(), kMaxStateBytes);
        JsonTape tape;
        const bool parsed = text && tape.Parse(WithoutUtf8Bom(StringView(*text))).has_value();
        if (!parsed || !JsonView(tape, 0).IsObject()) {
            LOG_WARNING("Art inbox: '{}' does not read, moved to '{}{}'", path.View(), path.View(), kBadSuffix);
            if (const auto moved = RenameFile(path.View(), Format("{}{}", path.View(), kBadSuffix)); !moved) {
                LOG_WARNING("Art inbox: {}", moved.error());
            }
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
                writer.Member("chosen", *mark.chosen);
            }
            if (!mark.rejected.empty()) {
                writer.Key("rejected");
                writer.BeginArray();
                for (const int64_t seed : mark.rejected) {
                    writer.Value(seed);
                }
                writer.EndArray();
            }
            writer.Member("seen", mark.seen);
            writer.EndObject();
        }
        writer.EndObject();
        writer.EndObject();
        text += '\n';
        return WriteFileAtomically(StatePath(appRoot).View(), StringView(text));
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
