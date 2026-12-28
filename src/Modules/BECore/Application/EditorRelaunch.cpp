#include "EditorRelaunch.h"

#include <BECore/Application/RunMode.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlSettings.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/EditLayer.h>
#include <BECore/FileSystem/ProjectFolder.h>

namespace BECore {

    namespace {

        /// Of Apps/ReplayControl.h, a module above this one
        constexpr StringView kRecordFlag = "--record";

        constexpr StringView kTokenKey = "token";
        constexpr StringView kLastIssuedKey = "lastIssued";
        constexpr StringView kClientsKey = "clients";
        constexpr StringView kNameKey = "name";

        /// The flag @p name in either form, bare or `name=value`
        bool IsFlag(StringView argument, StringView name) {
            return argument.starts_with(name) && (argument.size() == name.size() || argument[name.size()] == '=');
        }

        /// `flag=value` with a relative value of a path flag put under @p folder; any other argument as it is
        String ResolvePathArgument(const String& argument, StringView folder) {
            const StringView view(argument);
            for (const StringView flag : {StringView(kProjectFlag), StringView(kContentOverlayFlag)}) {
                if (folder.empty() || !IsFlag(view, flag) || view.size() <= flag.size() + 1) {
                    continue;
                }
                const StringView value = view.substr(flag.size() + 1);
                if (PathIsAbsolute(value)) {
                    break;
                }
                const Path resolved = (Path(folder) / value).LexicallyNormal();
                return Format("{}={}", flag, resolved.View());
            }
            return argument;
        }

        bool IsFile(StringView path) {
            const auto info = GetFileInfo(path);
            return info && info->kind == FileKind::File;
        }

        Optional<String> ReadText(JsonView object, StringView key) {
            Optional<String> text = GetParamString(object, key);
            return text && !text->empty() ? std::move(text) : std::nullopt;
        }

    }  // namespace

    String MakeMcpHandoverText(const McpHandover& handover) {
        String text;
        JsonWriter writer(text);
        writer.BeginObject();
        writer.Member(kTokenKey, StringView(handover.token));
        writer.Member(kLastIssuedKey, handover.lastIssued);
        writer.Key(kClientsKey);
        writer.BeginArray();
        for (const McpIssuedToken& client : handover.clients) {
            writer.BeginObject();
            writer.Member(kNameKey, StringView(client.name));
            writer.Member(kTokenKey, StringView(client.token));
            writer.EndObject();
        }
        writer.EndArray();
        writer.EndObject();
        return text;
    }

    Optional<McpHandover> ReadMcpHandoverText(StringView text) {
        JsonTape tape;
        if (!tape.Parse(text)) {
            return std::nullopt;
        }
        const JsonView root(tape, 0);
        Optional<String> token = ReadText(root, kTokenKey);
        const Optional<double> lastIssued = GetParamNumber(root, kLastIssuedKey);
        const Optional<JsonView> clients = FindParam(root, kClientsKey);
        if (!token || !lastIssued || *lastIssued < 0.0 || *lastIssued > std::numeric_limits<uint32_t>::max() || !clients || !clients->IsArray()) {
            return std::nullopt;
        }
        McpHandover handover;
        handover.token = std::move(*token);
        handover.lastIssued = static_cast<uint32_t>(*lastIssued);
        for (const JsonView entry : clients->Items()) {
            Optional<String> name = ReadText(entry, kNameKey);
            Optional<String> secret = ReadText(entry, kTokenKey);
            if (!name || !secret) {
                return std::nullopt;
            }
            handover.clients.push_back({std::move(*name), std::move(*secret)});
        }
        return handover;
    }

    String AbsoluteProgramPath(StringView programPath) {
        if (auto path = AbsolutePath(programPath); path && !programPath.empty()) {
            if (IsFile(*path)) {
                return std::move(*path);
            }
#if defined(_WIN32)
            // A Windows shell starts a program by its name without the suffix and hands that name over
            path->append(".exe");
            if (IsFile(*path)) {
                return std::move(*path);
            }
#endif
        }
        return String(programPath.data(), programPath.size());
    }

    Vector<String> MakeRelaunchArguments(Span<const String> current, const EditorRelaunch& relaunch) {
        Vector<String> arguments;
        for (const String& argument : current) {
            const StringView view(argument);
            const bool ofTheOldRun = IsFlag(view, ControlArguments::kReplay) || IsFlag(view, ControlArguments::kReplayExit) || IsFlag(view, kRecordFlag);
            const bool ofTheServers = IsFlag(view, ControlArguments::kMcp) || IsFlag(view, ControlArguments::kMcpPort) || (relaunch.controlPort && IsFlag(view, ControlArguments::kControlPort));
            const bool ofTheOldProject = relaunch.projectFolder && (IsFlag(view, kProjectFlag) || IsFlag(view, kContentOverlayFlag));
            const bool ofTheMode = view == RunModeArguments::kEditor || view == RunModeArguments::kPlay;
            if (!ofTheOldRun && !ofTheServers && !ofTheOldProject && !ofTheMode) {
                arguments.push_back(ResolvePathArgument(argument, relaunch.startFolder));
            }
        }
        // The editor asks, so the editor comes back: the config's mode, or the Play one an editor was switched from, would not bring it
        arguments.emplace_back(RunModeArguments::kEditor);
        if (relaunch.projectFolder) {
            arguments.emplace_back(Format("{}={}", kProjectFlag, *relaunch.projectFolder));
        }
        if (relaunch.mcpPort) {
            arguments.emplace_back(ControlArguments::kMcp);
            arguments.emplace_back(Format("{}={}", ControlArguments::kMcpPort, *relaunch.mcpPort));
        }
        if (relaunch.controlPort) {
            arguments.emplace_back(Format("{}={}", ControlArguments::kControlPort, *relaunch.controlPort));
        }
        return arguments;
    }

}  // namespace BECore
