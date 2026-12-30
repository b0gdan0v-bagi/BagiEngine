#include "ArtGenLaunch.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Utils/ToolProcess.h>
#include <Widgets/EditorLayout/EngineTools.h>

namespace BECore {

    Optional<Path> FindArtGenBridge(const FileSystem& files) {
        return FindProgramScript(files, kArtGenBridgeScript);
    }

    Path FindArtGenEngineFolder(const FileSystem& files) {
        for (const Path& root : files.GetProgramRoots()) {
            Path folder = root / kArtGenEngineFolder;
            if (IsDirectory((folder / "workflows").View())) {
                return folder;
            }
        }
        return {};
    }

    Path ArtGenBridgeLogPath(const Path& userFolder) {
        return userFolder.Empty() ? Path() : userFolder / kArtGenBridgeLog;
    }

    Vector<String> BuildBridgeLaunch(StringView python, StringView script, uint16_t port, StringView log, StringView engine) {
        Vector<String> arguments;
        arguments.push_back(String(python));
        arguments.push_back(String(script));
        arguments.push_back(String("--port"));
        arguments.push_back(Format("{}", port));
        arguments.push_back(String("--exit-with-editor"));
        if (!log.empty()) {
            arguments.push_back(String("--log"));
            arguments.push_back(String(log));
        }
        if (!engine.empty()) {
            arguments.push_back(String("--engine"));
            arguments.push_back(String(engine));
        }
        return arguments;
    }

    bool LaunchArtGenBridge(const Path& script, uint16_t port, const Path& log, String& error, StringView engine) {
        error.clear();
        const Vector<String> arguments = BuildBridgeLaunch(EnginePython(), script.View(), port, log.View(), engine);
        // Detached: nothing here stops the bridge or waits for it, it ends by itself once the editor is gone
        if (auto started = StartDetachedProgram(arguments); !started) {
            error = std::move(started.error());
            return false;
        }
        return true;
    }

}  // namespace BECore
