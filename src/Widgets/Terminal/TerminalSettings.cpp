#include "TerminalSettings.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <Widgets/EditorLayout/EditorUserFile.h>

namespace BECore {

    namespace {

        constexpr StringView kLauncherKey = "launcher";
        constexpr StringView kUtf8Bom = "\xEF\xBB\xBF";

        void ReadFrom(JsonView root, TerminalSettings& settings) {
            settings.extra.Assign(root, {kLauncherKey});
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

    std::expected<void, String> WriteTerminalSettings(const Path& file, const TerminalSettings& settings) {
        if (file.Empty()) {
            return std::unexpected(String("There is no folder for the editor settings"));
        }
        JsonMemberMap content = settings.extra;
        content.SetWith(kLauncherKey, [&settings](JsonWriter& writer) { writer.Value(GetTerminalLauncherKey(settings.launcher)); });
        bool unreadable = settings.unreadable;
        return WriteEditorJsonFile(file, content, unreadable);
    }

}  // namespace BECore
