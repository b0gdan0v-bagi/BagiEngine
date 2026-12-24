#pragma once

#include <BECore/File/File.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <TextureCook/TextureFolderCook.h>

namespace BECore {

    /// What stands where the cooked file of a source goes
    struct CookedPlace {
        String path;
        Vector<uint8_t> bytes;
        bool taken = false;  ///< something is there
        bool own = false;    ///< it is a file of the cook

        /// @param isOwn whether the bytes of a file are of this cook, which alone it may write over or remove
        CookedPlace(String cookedPath, FunctionRef<bool(Span<const uint8_t>)> isOwn) : path(eastl::move(cookedPath)) {
            if (!GetFileInfo(path)) {
                return;
            }
            taken = true;
            if (auto read = ReadFileBytes(path)) {
                bytes = eastl::move(*read);
                own = isOwn({bytes.data(), bytes.size()});
            }
        }
    };

    /// Removes the file at @p place when it is of the cook, and reports it with @p reason; another file stays
    inline void RemoveOwnCooked(const CookedPlace& place, StringView reason, FunctionRef<void(const TextureCookFile&)> report) {
        if (!place.own) {
            return;
        }
        if (const auto removed = RemoveFile(place.path); !removed) {
            report({TextureCookAction::Failed, place.path, removed.error()});
            return;
        }
        report({TextureCookAction::Removed, place.path, reason});
    }

}  // namespace BECore
