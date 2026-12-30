#include "LayeredConfigFile.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>

namespace BECore {

    Path LayeredConfigPath(const FileSystem& files, StringView fileName, NewConfigLayer newIn) {
        if (Path found = files.FindInTopLayer(MountPoints::config.ToPoolString(), fileName); !found.Empty()) {
            return found;
        }
        const Vector<Path> layers = files.GetMountLayers(MountPoints::config);
        if (layers.empty()) {
            return {};
        }
        return (newIn == NewConfigLayer::Top ? layers.back() : layers.front()) / fileName;
    }

    std::expected<void, String> ReadConfigFile(const Path& path, FunctionRef<void(XmlDeserializer&)> read) {
        if (path.Empty()) {
            return {};
        }
        XmlDeserializer reader;
        if (reader.LoadFromFile(path)) {
            read(reader);
        }
        if (reader.HasErrors()) {
            const DeserializeError& first = reader.GetErrors().front();
            return std::unexpected<String>(Format("'{}': {} {}", path.View(), StringView(first.path), StringView(first.errorMessage)));
        }
        return {};
    }

    std::expected<Path, String> LayeredConfigPathToSave(const FileSystem& files, StringView fileName, NewConfigLayer newIn, bool unreadable) {
        if (unreadable) {
            return std::unexpected<String>(Format("'{}' was not read and is not saved over", fileName));
        }
        Path path = LayeredConfigPath(files, fileName, newIn);
        if (path.Empty()) {
            return std::unexpected<String>(Format("no 'config' folder to make '{}' in", fileName));
        }
        return path;
    }

    std::expected<void, String> WriteConfigFile(const FileSystem& files, const Path& source, FunctionRef<void(XmlSerializer&)> write) {
        const Path target = files.WriteTarget(source);
        // The serializer's document has its root element already
        XmlSerializer writer;
        write(writer);
        if (!writer.SaveToFile(target)) {
            return std::unexpected<String>(Format("cannot write '{}'", target.View()));
        }
        NoteProjectFileWritten(files, target);
        return {};
    }

}  // namespace BECore
