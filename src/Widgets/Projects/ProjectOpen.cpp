#include "ProjectOpen.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/Application/RunMode.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <Widgets/Export/ExportLaunch.h>

namespace BECore {

    std::expected<void, String> OpenInNewProgram(StringView folder, const CommandLine& commandLine, const FileSystem& files, ProgramLauncher& launcher) {
        const auto program = ResolveExportExecutable(commandLine.GetProgramPath());
        if (!program) {
            return std::unexpected(Format("the file of this program is not found, start it with {}={}", kProjectFlag, folder));
        }
        Vector<String> arguments;
        arguments.emplace_back(*program);
        arguments.emplace_back(RunModeArguments::kEditor);
        arguments.emplace_back(Format("{}={}", kProjectFlag, folder));
        if (auto launched = launcher({arguments.data(), arguments.size()}); !launched) {
            return launched;
        }
        if (files.GetProjectFolder().Empty()) {
            CoreManager::GetLifecycle().RequestQuit();
        }
        return {};
    }

}  // namespace BECore
