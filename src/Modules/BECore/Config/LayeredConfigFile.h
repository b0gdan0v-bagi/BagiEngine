#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <expected>

namespace BECore {

    class FileSystem;
    class XmlDeserializer;
    class XmlSerializer;

    // One XML file of the `config` mount that the program reads and saves itself, not through `ConfigManager`: the topmost layer's file is the one read and saved

    /// The layer of `config` that a file which is in none is made in: the top one for an app's file, the bottom one for the engine's
    CORE_ENUM(NewConfigLayer, uint8_t, Bottom, Top)

    /// The file @p fileName of the topmost layer that has it, else where a save makes it; empty when `config` has no folder
    [[nodiscard]] Path LayeredConfigPath(const FileSystem& files, StringView fileName, NewConfigLayer newIn);

    /**
     * @brief Gives @p read the document of the file @p path
     *
     * An empty @p path, the answer of a lookup that found nothing, is no error and calls nothing. A file that does not load, or that @p read found
     * errors in, is the error `'<path>': <field> <message>`, the first of them; what @p read took from it is then not to be used.
     */
    [[nodiscard]] std::expected<void, String> ReadConfigFile(const Path& path, FunctionRef<void(XmlDeserializer&)> read);

    /**
     * @brief `LayeredConfigPath` for a save, or the reason there can be none
     *
     * @p unreadable says that the last read of the file failed: saving over it would drop what the reader did not understand.
     */
    [[nodiscard]] std::expected<Path, String> LayeredConfigPathToSave(const FileSystem& files, StringView fileName, NewConfigLayer newIn, bool unreadable);

    /// Writes the document @p write fills where `FileSystem::WriteTarget` puts @p source, and notes the write to the open project
    [[nodiscard]] std::expected<void, String> WriteConfigFile(const FileSystem& files, const Path& source, FunctionRef<void(XmlSerializer&)> write);

}  // namespace BECore
