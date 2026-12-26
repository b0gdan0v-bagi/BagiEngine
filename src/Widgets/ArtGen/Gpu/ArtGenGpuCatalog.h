#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/ArtGenPresetForm.h>

namespace BECore {

    /// The presets and the workflows the Generate form lists while no service reports them
    struct ArtGenGpuCatalog {
        Vector<ArtGenPreset> presets;
        Vector<ArtGenWorkflow> workflows;
    };

    /**
     * @brief The files of `<appRoot>/artgen/` and of @p engineFolder (`presets/`, `workflows/`) as the service would report them, as far as
     * "My GPU machine" needs them: presets of the provider `comfyui`, and no choices of a combo, which only a running ComfyUI knows.
     *
     * A project's file stands for the engine's of the same name. A broken one is listed with its error; what a file means beyond its
     * shape and its workflow is for the run to refuse. Either folder may be empty. Reads files on the calling thread.
     */
    [[nodiscard]] ArtGenGpuCatalog ReadArtGenGpuCatalog(const Path& appRoot, const Path& engineFolder);

}  // namespace BECore
