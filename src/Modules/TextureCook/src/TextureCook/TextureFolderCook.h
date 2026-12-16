#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// What the cook did with one file
    CORE_ENUM(TextureCookAction, uint8_t,
              Cooked,     ///< the cooked file was written
              UpToDate,   ///< the cooked file there already has the key of the picture
              KeptRgba8,  ///< the picture is not cooked: it stays as it is
              Removed,    ///< a cooked file of the cook's own that no load would use was removed
              Failed)     ///< the picture could not be cooked

    /// One line of the cook's report; the views hold only during the call that gets it
    struct TextureCookFile {
        TextureCookAction action = TextureCookAction::Failed;
        StringView path;    ///< the picture, or for Removed the cooked file
        StringView reason;  ///< why, for KeptRgba8, Removed and Failed
    };

    struct TextureCookRequest {
        Vector<String> roots;  ///< content roots, the lowest layer first (`engine .` in a game)
        bool force = false;    ///< cook also what is up to date
    };

    /// The exit codes of the program
    inline constexpr int32_t kTextureCookOk = 0;
    inline constexpr int32_t kTextureCookFailed = 1;
    inline constexpr int32_t kTextureCookBadArguments = 2;

    /**
     * @brief Cooks the pictures and the environments (`EnvironmentCook.h`) under each `<root>/assets/` of @p request and tells @p report about each file, in the order of the paths
     *
     * The rules are in src/Modules/TextureCook/CLAUDE.md, "The folder cook". Fails only when the cook cannot start; a picture that fails is a
     * line of the report and the others go on.
     */
    [[nodiscard]] std::expected<void, String> CookTextureFolders(const TextureCookRequest& request, FunctionRef<void(const TextureCookFile&)> report);

    /// The program `BagiTextureCook <root> [<root>...] [--force]` without its streams: @p print gets each line, an error marked so
    [[nodiscard]] int32_t RunTextureCook(Span<const String> arguments, FunctionRef<void(StringView line, bool isError)> print);

}  // namespace BECore
