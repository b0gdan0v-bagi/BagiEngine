#include "DocumentStartSettings.h"

#include <BECore/Control/JsonWriter.h>
#include <BECore/Widgets/EditorDocumentRows.h>

namespace BECore {

    namespace {

        /// The configs whose fields (`headless`, `mode`, `renderer`, `fileWatch`, ...) are read when the program starts
        constexpr StringView kStartSettingsConfigs[] = {"ApplicationConfig"};

        constexpr StringView kStartSettingsWarning = "ApplicationConfig is read when the program starts: this running editor does not change, and a saved mode or headless changes the next start";

        Optional<StringView> FindWarning(StringView documentId) {
            const Optional<StringView> stem = DocumentIdName(EditorDocumentKind::Config, documentId);
            if (!stem) {
                return std::nullopt;
            }
            for (const StringView config : kStartSettingsConfigs) {
                if (*stem == config) {
                    return kStartSettingsWarning;
                }
            }
            return std::nullopt;
        }

    }  // namespace

    Optional<TextView> StartSettingsWarning(StringView documentId) {
        const Optional<StringView> warning = FindWarning(documentId);
        return warning ? Optional<TextView>(TextView(*warning)) : std::nullopt;
    }

    void WriteStartSettingsWarning(JsonWriter& writer, StringView documentId) {
        if (const Optional<StringView> warning = FindWarning(documentId)) {
            writer.Member("warning", *warning);
        }
    }

}  // namespace BECore
