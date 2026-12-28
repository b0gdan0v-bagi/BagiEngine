#include "ArtGenLaunch.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Utils/ChildProcess.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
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
        const String python = EnginePython();
        Vector<String> arguments = BuildBridgeLaunch(python, script.View(), port, log.View(), engine);
        auto program = ResolveStartProgram(python);
        if (!program) {
            error = std::move(program.error());
            return false;
        }
        arguments.front() = std::move(*program);
        Vector<const char*> argv;
        argv.reserve(arguments.size() + 1);
        for (const String& argument : arguments) {
            argv.push_back(argument.c_str());
        }
        argv.push_back(nullptr);
        const SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
        SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
        SDL_Process* process = SDL_CreateProcessWithProperties(props);
        SDL_DestroyProperties(props);
        if (process == nullptr) {
            error = Format("could not start {}: {}", python, SDL_GetError());
            return false;
        }
        // Destroying the handle does not stop the child: the bridge lives until the editor goes away
        SDL_DestroyProcess(process);
        return true;
    }

}  // namespace BECore
