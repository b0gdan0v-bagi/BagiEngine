#include "NewContentFile.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>

namespace BECore {

    std::expected<ContentDocument*, ControlError> OpenNewContentFile(const FileSystem& fileSystem, StringView path, const Path& target, NewContentOpen open) {
        std::expected<ContentDocument*, ControlError> opened = open();
        if (!opened || *opened == nullptr) {
            if (const auto removed = RemoveFile(target.View()); !removed) {
                LOG_WARNING("The new file '{}' was not removed: {}", target.View(), removed.error());
            }
            if (!opened) {
                return opened;
            }
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' is not listed under this spelling: spell the folders as doc_list does", path)));
        }
        NoteProjectFileWritten(fileSystem, target);
        return opened;
    }

    std::expected<ContentDocument*, ControlError> WriteNewContentFile(const FileSystem& fileSystem, StringView path, StringView text, NewContentOpen open) {
        const Path target = fileSystem.WriteTarget(fileSystem.PathInTopLayer(path));
        if (target.Empty() || !WriteFileAtomically(target.View(), text)) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("'{}' cannot be written", path)));
        }
        return OpenNewContentFile(fileSystem, path, target, open);
    }

}  // namespace BECore
