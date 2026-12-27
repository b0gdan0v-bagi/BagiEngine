#include "ExportInputStamp.h"

#include <BECore/File/File.h>
#include <Widgets/Export/ExportProject.h>

namespace BECore {

    namespace {

        constexpr StringView kInputFolders[] = {"config", "assets", "web", "android", "macos", "windows"};
        constexpr StringView kInputFiles[] = {"project.xml", "permissions.json"};
        constexpr uint64_t kDigestMultiplier = 0x100000001b3ULL;

        /// Added up, so the order of the listing does not count
        void Take(ExportInputStamp& stamp, const Path& file) {
            const auto info = GetFileInfo(file.View());
            if (!info || info->kind != FileKind::File) {
                return;
            }
            uint64_t digest = eastl::hash<StringView>{}(file.View());
            digest = digest * kDigestMultiplier ^ info->size;
            digest = digest * kDigestMultiplier ^ static_cast<uint64_t>(info->modifyTimeNs);
            ++stamp.files;
            stamp.digest += digest * kDigestMultiplier;
        }

    }  // namespace

    ExportInputStamp ReadExportInputStamp(const Path& project) {
        ExportInputStamp stamp;
        for (const StringView name : kInputFiles) {
            Take(stamp, project / name);
        }
        for (const StringView name : kInputFolders) {
            const Path folder = project / name;
            if (const auto info = GetFileInfo(folder.View()); !info || info->kind != FileKind::Directory) {
                continue;
            }
            // A folder that cannot be listed to its end stops at the same place in the next stamp
            static_cast<void>(WalkExportContent(folder, [&stamp, &folder](const Path& relative, FileKind kind) -> std::expected<void, String> {
                if (kind == FileKind::File) {
                    Take(stamp, folder / relative.View());
                }
                return {};
            }));
        }
        return stamp;
    }

}  // namespace BECore
