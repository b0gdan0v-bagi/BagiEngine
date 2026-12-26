#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scenario/ScenarioExpect.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The decoder and encoder of pictures, which BECore links neither of: the module that registers `screenshot` sets them
    struct ScenarioPictureCodec {
        ImageDecodeFunction decode = nullptr;
        std::expected<Vector<uint8_t>, String> (*encodePng)(const PixelBuffer& image) = nullptr;
    };

    /// The `reference` of a line that has passed CheckScenarioExpect
    struct ScenarioReference {
        String png;  // relative to the scenario's folder
        int64_t threshold = 0;
        double maxShare = 0.0;
        Optional<Array<int64_t, 4>> region;  // x0, y0, x1, y1, corners inclusive
    };

    [[nodiscard]] ScenarioReference ReadScenarioReference(JsonView reference);

    /// Where the pictures of one comparison are
    struct ScenarioReferenceFiles {
        String reference;    // read; empty when there is none
        String updatedPath;  // where `update` writes the reference
        String actualPath;   // of the picture just taken, already written
        String diffPath;     // where the difference map of a failed comparison goes
    };

    struct ScenarioReferenceResult {
        ScenarioReferenceCheck check;
        bool updated = false;  // the reference was written
    };

    /**
     * @brief Compares the picture @p actual (a PNG) with the reference, as `tools/shots` does (`tools/shots/CLAUDE.md`, "Comparing two pictures"):
     * a pixel is changed when any channel differs by more than the threshold, and another size fails. A failure writes the difference map.
     *
     * With @p update the reference becomes the picture instead, when it is missing or differs at all, and the check passes.
     */
    [[nodiscard]] ScenarioReferenceResult CheckScenarioReference(const ScenarioPictureCodec& codec, const ScenarioReference& spec, const ScenarioReferenceFiles& files, Span<const uint8_t> actual,
                                                                 bool update);

}  // namespace BECore
