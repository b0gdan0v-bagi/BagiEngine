#include "TerminalSettings.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <Widgets/EditorLayout/EditorUserFile.h>

namespace BECore {

    namespace {

        constexpr StringView kLauncherKey = "launcher";
        constexpr StringView kChatsKey = "chats";
        constexpr StringView kNextChatIdKey = "nextChatId";
        constexpr StringView kIdKey = "id";
        constexpr StringView kKindKey = "kind";
        constexpr StringView kTitleKey = "title";
        constexpr StringView kUtf8Bom = "\xEF\xBB\xBF";

        /// A chat entry, none when it is no object or one of its three members is missing or has the wrong type
        Optional<TerminalRestoredChat> ReadChat(JsonView item) {
            if (!item.IsObject()) {
                return std::nullopt;
            }
            const Optional<int64_t> id = GetParamInt(item, kIdKey);
            const Optional<String> kindKey = GetParamString(item, kKindKey);
            const Optional<String> title = GetParamString(item, kTitleKey);
            if (!id || !kindKey || !title || *id <= 0 || *id >= std::numeric_limits<TerminalChatId>::max()) {
                return std::nullopt;
            }
            const Optional<TerminalLauncherKind> kind = FindTerminalLauncherByKey(*kindKey);
            if (!kind) {
                return std::nullopt;
            }
            return TerminalRestoredChat{static_cast<TerminalChatId>(*id), *kind, CleanTerminalChatTitle(*title)};
        }

        void ReadFrom(JsonView root, TerminalSettings& settings) {
            settings.extra.Assign(root, {kLauncherKey, kChatsKey, kNextChatIdKey});
            if (const Optional<JsonView> chats = FindParam(root, kChatsKey); chats && chats->IsArray()) {
                for (const JsonView item : chats->Items()) {
                    if (Optional<TerminalRestoredChat> chat = ReadChat(item)) {
                        settings.chats.push_back(std::move(*chat));
                    }
                }
            }
            if (const Optional<int64_t> next = GetParamInt(root, kNextChatIdKey); next && *next > 0 && *next < std::numeric_limits<TerminalChatId>::max()) {
                settings.nextChatId = static_cast<TerminalChatId>(*next);
            }
            if (const Optional<String> key = GetParamString(root, kLauncherKey)) {
                if (const Optional<TerminalLauncherKind> kind = FindTerminalLauncherByKey(*key)) {
                    settings.launcher = *kind;
                }
            }
        }

    }  // namespace

    TerminalSettings ParseTerminalSettings(StringView text) {
        TerminalSettings settings;
        if (text.starts_with(kUtf8Bom)) {
            text.remove_prefix(kUtf8Bom.size());
        }
        JsonTape tape;
        if (!tape.Parse(text)) {
            return settings;
        }
        const JsonView root(tape, 0);
        if (root.IsObject()) {
            ReadFrom(root, settings);
        }
        return settings;
    }

    TerminalSettings LoadTerminalSettings(const Path& file) {
        TerminalSettings settings;
        if (file.Empty()) {
            return settings;
        }
        String text;
        JsonTape tape;
        if (ReadEditorJsonFile(file, text, tape, settings.unreadable)) {
            ReadFrom(JsonView(tape, 0), settings);
        }
        return settings;
    }

    std::expected<void, String> WriteTerminalSettings(const Path& file, TerminalSettings& settings) {
        if (file.Empty()) {
            return std::unexpected(String("There is no folder for the editor settings"));
        }
        JsonMemberMap content = settings.extra;
        content.SetWith(kLauncherKey, [&settings](JsonWriter& writer) { writer.Value(GetTerminalLauncherKey(settings.launcher)); });
        content.SetWith(kNextChatIdKey, [&settings](JsonWriter& writer) { writer.Value(static_cast<int64_t>(settings.nextChatId)); });
        content.SetWith(kChatsKey, [&settings](JsonWriter& writer) {
            writer.BeginArray();
            for (const TerminalRestoredChat& chat : settings.chats) {
                writer.BeginObject();
                writer.Member(kIdKey, static_cast<int64_t>(chat.id));
                writer.Member(kKindKey, GetTerminalLauncherKey(chat.kind));
                writer.Member(kTitleKey, StringView(chat.title.data(), chat.title.size()));
                writer.EndObject();
            }
            writer.EndArray();
        });
        return WriteEditorJsonFile(file, content, settings.unreadable);
    }

}  // namespace BECore
