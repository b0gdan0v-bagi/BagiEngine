#include "ContentRead.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>

namespace BECore {

    namespace {

        template <typename T>
        using ContentReader = std::expected<T, String> (*)(StringView path, size_t maxBytes);

        template <typename T>
        std::expected<T, ContentReadError> ReadContent(const FileSystem& fileSystem, StringView virtualPath, size_t maxBytes, ContentReader<T> read) {
            const Path realPath = fileSystem.ResolveContentPath(virtualPath);
            if (realPath.Empty()) {
                return std::unexpected(ContentReadError{ContentReadFailure::NotAFile, {}});
            }
            std::expected<T, String> content = read(realPath, maxBytes);
            if (!content) {
                return std::unexpected(ContentReadError{ContentReadFailure::Unreadable, std::move(content.error())});
            }
            return std::move(*content);
        }

    }  // namespace

    std::expected<Vector<uint8_t>, ContentReadError> ReadContentBytes(const FileSystem& fileSystem, StringView virtualPath, size_t maxBytes) {
        return ReadContent<Vector<uint8_t>>(fileSystem, virtualPath, maxBytes, &ReadFileBytes);
    }

    std::expected<String, ContentReadError> ReadContentText(const FileSystem& fileSystem, StringView virtualPath, size_t maxBytes) {
        return ReadContent<String>(fileSystem, virtualPath, maxBytes, &ReadTextFile);
    }

    String DescribeContentReadError(StringView what, StringView virtualPath, const ContentReadError& error) {
        if (error.failure == ContentReadFailure::NotAFile) {
            return Format("{} '{}' is not a file", what, virtualPath);
        }
        return Format("{} '{}' cannot be read: {}", what, virtualPath, error.reason);
    }

}  // namespace BECore
