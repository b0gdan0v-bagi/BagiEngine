#pragma once

#include <BECore/Types/Types.h>

// The texture of a picture read as data (TexelContent::Data) is a resource of its own, beside the colour texture of the same file: the
// cache and the loads are keyed by a path, so its key is the path of the file with a mark. Whatever reads the file of a texture key takes
// the mark off first

namespace BECore {

    inline constexpr StringView kDataTextureMark = "?data";

    [[nodiscard]] inline bool IsDataTexturePath(StringView path) {
        return path.ends_with(kDataTextureMark);
    }

    /// The file a texture key names: @p path without the mark, and any other path as it is
    [[nodiscard]] inline StringView TextureFilePath(StringView path) {
        if (IsDataTexturePath(path)) {
            path.remove_suffix(kDataTextureMark.size());
        }
        return path;
    }

    /// The key of the data texture of @p file, which may be that key already; empty for an empty path
    [[nodiscard]] inline String DataTexturePath(StringView file) {
        String key(file.begin(), file.end());
        if (!key.empty() && !IsDataTexturePath(file)) {
            key.append(kDataTextureMark.begin(), kDataTextureMark.end());
        }
        return key;
    }

}  // namespace BECore
