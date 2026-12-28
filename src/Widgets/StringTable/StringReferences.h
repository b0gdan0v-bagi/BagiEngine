#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/StringTable/StringTableDocument.h>
#include <cstdint>

namespace BECore {

    class ConfigManager;
    class FileSystem;

    /// How a content file names a string key
    CORE_ENUM(StringUseMark, uint8_t,
              Rewritten,  ///< `{#key}` in a node file or a screen of the top content root or the overlay: a rename rewrites it
              Listed,     ///< `{#key}` that a rename leaves
              BareValue)  ///< an attribute whose whole value is the key (a tutorial's `text="key"`): a rename leaves it

    struct StringUse {
        String path;  ///< the virtual path of the file
        String key;
        StringUseMark mark = StringUseMark::Listed;
        /// Why a rename left a file it was to rewrite; empty otherwise
        String problem;
    };

    /// The content files and scripts that name @p key, in the order they were scanned. A file that has both forms is listed once per form.
    /// A script's use is Listed: a rename never writes a script, and a key it builds is not seen.
    /// Reads every content file: for a request, not for a frame
    [[nodiscard]] Vector<StringUse> FindStringUses(const FileSystem& files, StringView key);

    /**
     * @brief Rewrites `{#from}` into `{#to}` for every rename at once, in the files whose mark is StringUseMark::Rewritten
     *
     * A file that is a loaded config of @p configs is written through it, so whoever listens to the config takes the change.
     * A file @p isHeld answers true for (it has unsaved edits somewhere) is not written.
     *
     * @return the uses of every `from`: Rewritten ones are written; one that could not be is Listed and says why
     */
    [[nodiscard]] Vector<StringUse> RenameStringReferences(const FileSystem& files, ConfigManager& configs, Span<const StringTableDocument::Rename> renames,
                                                           FunctionRef<bool(StringView virtualPath)> isHeld);

}  // namespace BECore
