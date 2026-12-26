#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <expected>

namespace BECore {

    class FileSystem;

    /// Opens the document of a file that was just written; null when the source does not list the file under the path it was asked for
    using NewContentOpen = FunctionRef<std::expected<ContentDocument*, ControlError>()>;

    /**
     * @brief Opens by @p open the new content file that was just written at @p target for the virtual path @p path
     *
     * A folder spelled in another case than the disk's takes the file and lists it under its own name: a file that does not open under @p path is
     * removed again, and the error says so.
     */
    [[nodiscard]] std::expected<ContentDocument*, ControlError> OpenNewContentFile(const FileSystem& fileSystem, StringView path, const Path& target, NewContentOpen open);

    /// Writes @p text as the new file @p path of the top writable layer, which the caller found free, and opens it as OpenNewContentFile() does
    [[nodiscard]] std::expected<ContentDocument*, ControlError> WriteNewContentFile(const FileSystem& fileSystem, StringView path, StringView text, NewContentOpen open);

}  // namespace BECore
