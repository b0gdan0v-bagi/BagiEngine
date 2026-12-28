#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class FileSystem;

    /// `<root>/<script>` of the first of @p roots (content roots, lowest priority first) that has it as a file, which is the engine checkout.
    /// Nullopt when no root has it (a packaged build, the web).
    [[nodiscard]] Optional<Path> FindScriptInRoots(const Vector<Path>& roots, StringView script);

    /// The tool script the editor may run: FindScriptInRoots() over the program's own roots, so never one of the open project or of a content
    /// overlay, which may come from somebody else
    [[nodiscard]] Optional<Path> FindProgramScript(const FileSystem& files, StringView script);

    /// One log line when the open project has @p tool (a script or a folder of a tool), which is not run. For where a person asks for a tool or
    /// at start, never per frame
    void WarnOfProjectTool(const FileSystem& files, StringView tool);

    /// Takes the layers of a project and of an overlay too, so it may name a script of somebody else
    [[deprecated("use FindProgramScript")]] [[nodiscard]] Optional<Path> FindEngineScript(const Vector<Path>& configLayers, StringView script);

    /// The Python to run a tool script with: `$BAGI_PYTHON` when set, else `pythonw` on Windows (no console window over the editor) and `python3`
    /// elsewhere, looked up on PATH
    [[nodiscard]] String EnginePython();

}  // namespace BECore
