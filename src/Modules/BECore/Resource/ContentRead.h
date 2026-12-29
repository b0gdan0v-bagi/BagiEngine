#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class FileSystem;

    CORE_ENUM(ContentReadFailure, uint8_t,
              NotAFile,   ///< the path leads to no file the content may name
              Unreadable  ///< the file is there and was not read, for instance because it is over the limit
    )

    struct ContentReadError {
        ContentReadFailure failure = ContentReadFailure::NotAFile;
        String reason;  ///< what the reader said; empty for NotAFile
    };

    /**
     * @brief The whole content file of @p virtualPath, resolved by FileSystem::ResolveContentPath(). Any thread.
     *
     * A file over @p maxBytes is refused before it is read. There is no default: each kind of content says how much it may take.
     */
    [[nodiscard]] std::expected<Vector<uint8_t>, ContentReadError> ReadContentBytes(const FileSystem& fileSystem, StringView virtualPath, size_t maxBytes);

    /** @brief ReadContentBytes() into a String, the bytes as they are. */
    [[nodiscard]] std::expected<String, ContentReadError> ReadContentText(const FileSystem& fileSystem, StringView virtualPath, size_t maxBytes);

    /** @brief The error as a sentence that starts with @p what ("the colour table") and the quoted @p virtualPath. */
    [[nodiscard]] String DescribeContentReadError(StringView what, StringView virtualPath, const ContentReadError& error);

}  // namespace BECore
