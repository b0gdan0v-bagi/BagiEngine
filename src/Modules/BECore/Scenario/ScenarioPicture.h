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

    /// The run folders of pictures kept under the base, the one of the run under way included
    inline constexpr size_t kKeptScenarioPictureRuns = 5;

    /// The most one run writes of pictures: a scenario from somebody else may take thousands of them
    inline constexpr uint64_t kMaxScenarioPictureRunBytes = uint64_t{512} * 1024 * 1024;

    /// The folder of the pictures of one run and how much may still be written into it
    class ScenarioPictureStore {
    public:
        explicit ScenarioPictureStore(uint64_t byteCap = kMaxScenarioPictureRunBytes) : _byteCap(byteCap), _bytesLeft(byteCap) {}

        /// Forgets the folder and the bytes written: a new run
        void Reset();

        /**
         * @brief The folder of the run under @p base, empty for an empty base; it is named at the first call and made by the first Write().
         *
         * That call removes the older run folders under @p base beyond kKeptScenarioPictureRuns. Only folders that are no link go, and a base
         * that is a link is left alone; a removal that fails is silent.
         */
        [[nodiscard]] const String& RunFolder(StringView base);

        /// Writes a picture; false when it could not be written or is past the cap, which the first such picture of a run warns about. The file it
        /// replaces no longer counts
        [[nodiscard]] bool Write(const String& path, Span<const uint8_t> bytes);

    private:
        uint64_t _byteCap;
        uint64_t _bytesLeft;
        bool _warned = false;
        String _folder;
    };

    /// Where the pictures of one comparison are
    struct ScenarioReferenceFiles {
        String reference;                       // read; empty when there is none
        String updatedPath;                     // where `update` writes the reference
        String actualPath;                      // of the picture just taken, already written; empty when it was not kept
        String diffPath;                        // where the difference map of a failed comparison goes
        ScenarioPictureStore* store = nullptr;  // bounds the difference map; none writes it as it is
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
