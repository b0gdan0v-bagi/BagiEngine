#include "McpAppIdentity.h"

#include <BECore/FileSystem/AppRelease.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        String CleanName(StringView text) {
            String kept;
            for (size_t pos = 0; pos < text.size();) {
                const char32_t codePoint = Utf8::DecodeNext(text, pos);
                if (!Utf8::BreaksLine(codePoint) && codePoint != U'"' && codePoint != U'\\') {
                    Utf8::Append(kept, codePoint);
                }
            }
            // Trimmed again after the cut, which may end at a blank
            return String(AsciiText::TrimWhitespace(Utf8::CutToBytes(AsciiText::TrimWhitespace(kept), kMaxMcpAppNameBytes)));
        }

    }  // namespace

    McpAppIdentity ReadMcpAppIdentity(const Vector<Path>& contentRoots, const Vector<Path>& programRoots, StringView windowTitle, StringView appName) {
        McpAppIdentity identity;
        if (const Path folder = FindManifestRoot(contentRoots); !folder.Empty()) {
            // A manifest that does not read names nothing: the reader of the project reports it
            if (const auto manifest = ReadProjectManifest(folder)) {
                identity.projectName = CleanName(manifest->_name);
                identity.projectDescription = Utf8::OneLineText(manifest->_description, kMaxMcpAppDescriptionBytes);
            }
        }
        identity.name = identity.projectName;
        if (identity.name.empty()) {
            identity.name = CleanName(windowTitle);
        }
        if (identity.name.empty()) {
            identity.name = CleanName(appName);
        }
        if (const Optional<AppRelease> release = FindAppRelease(programRoots)) {
            identity.version = release->version;
        }
        return identity;
    }

}  // namespace BECore
