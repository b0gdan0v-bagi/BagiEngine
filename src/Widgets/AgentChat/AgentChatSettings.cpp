#include "AgentChatSettings.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/File.h>

namespace BECore {

    namespace {

        constexpr size_t kMaxSettingsBytes = 64 * 1024;

        std::unexpected<String> Refuse(StringView what) {
            return std::unexpected(Format("{} {}", kAgentChatSettingsFile, what));
        }

        /// Appends the arguments of `command`; false for anything but a text or a list of texts, none of them empty
        bool ReadCommand(JsonView value, Vector<String>& command) {
            const auto add = [&command](JsonView item) {
                String argument;
                if (!item.ReadText(argument) || argument.empty()) {
                    return false;
                }
                command.push_back(std::move(argument));
                return true;
            };
            if (!value.IsArray()) {
                return add(value);
            }
            for (const JsonView item : value.Items()) {
                if (!add(item)) {
                    return false;
                }
            }
            return !command.empty();
        }

    }  // namespace

    std::expected<AgentChatSettings, String> ParseAgentChatSettings(StringView text) {
        JsonTape tape;
        if (const auto parsed = tape.Parse(text); !parsed) {
            return Refuse("is not JSON");
        }
        const JsonView root(tape, 0);
        if (!root.IsObject()) {
            return Refuse("is not an object");
        }

        AgentChatSettings settings;
        if (const Optional<JsonView> agent = FindParam(root, "agent")) {
            const Optional<String> name = GetParamString(root, "agent");
            if (name && *name == "sidecar") {
                settings.agent = AgentChatAgentKind::Sidecar;
            } else if (!name || *name != "claude") {
                return Refuse("'agent' is \"claude\" or \"sidecar\"");
            }
        }
        if (const Optional<JsonView> command = FindParam(root, "command")) {
            settings.command.clear();
            if (!ReadCommand(*command, settings.command)) {
                return Refuse("'command' is a program or a list of arguments");
            }
        }
        if (FindParam(root, "model")) {
            const Optional<String> model = GetParamString(root, "model");
            if (!model) {
                return Refuse("'model' is a text");
            }
            settings.model = *model;
        }
        if (FindParam(root, "maxBudgetUsd")) {
            settings.maxBudgetUsd = GetParamNumber(root, "maxBudgetUsd");
            if (!settings.maxBudgetUsd || !(*settings.maxBudgetUsd > 0.0)) {
                return Refuse("'maxBudgetUsd' is a number above 0");
            }
        }
        return settings;
    }

    std::expected<AgentChatSettings, String> LoadAgentChatSettings(const Path& file) {
        if (file.Empty() || !GetFileInfo(file)) {
            return AgentChatSettings{};
        }
        const auto text = ReadTextFile(file, kMaxSettingsBytes);
        if (!text) {
            return Refuse(Format("cannot be read: {}", text.error()));
        }
        return ParseAgentChatSettings(StringView(*text));
    }

}  // namespace BECore
