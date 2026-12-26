#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /**
     * @brief The names of the actions and axes the project at @p project reads that a touch screen cannot give, sorted; reads only.
     *
     * @p engine is the engine's content root, whose input map holds for a project without one. The rule and what it cannot see:
     * `tools/export/android/CLAUDE.md`, "The warning about touch"; `tools/export/touch_controls.py` follows it for the script, so the two
     * change together, and `tools/export/tests/touch_cases.json` holds both. Main thread
     */
    [[nodiscard]] std::expected<Vector<String>, String> FindExportWithoutTouch(const Path& project, const Path& engine);

}  // namespace BECore
