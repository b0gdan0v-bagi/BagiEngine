#pragma once

#include <BECore/Model/ModelData.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <expected>

namespace BECore {

    class JsonWriter;

    /// The exit codes of `<exe> --check-model=<file>`: 0 for a file the engine reads
    inline constexpr int kModelCheckExitRefused = 1;  ///< ImportGlb refused the file
    inline constexpr int kModelCheckExitUsage = 2;    ///< The arguments are wrong or the file cannot be read: there is no verdict

    /// What a check says about a file it could read
    struct ModelVerdict {
        String json;       ///< one object on one line, no newline at the end
        int exitCode = 0;  ///< 0 or kModelCheckExitRefused
    };

    /// The counts of a model as the engine holds it
    struct ModelCounts {
        size_t meshes = 0;
        /// Over every primitive of every mesh: levels of detail included, a shared mesh counted once, a mesh that only collision parts use left out
        size_t vertices = 0;
        size_t triangles = 0;  ///< as vertices
        size_t materials = 0;
        size_t images = 0;
        size_t skins = 0;
        size_t joints = 0;  ///< of the largest skin
        size_t clips = 0;
        size_t collisionParts = 0;  ///< nodes, so two parts of one mesh are two
    };

    [[nodiscard]] ModelCounts CountModel(const ModelData& model);

    /// One level of detail of a whole model
    struct ModelLevel {
        /// Over the nodes that are drawn, a shared mesh once per node; a node without this level is counted with its last one
        size_t triangles = 0;
        float screenSize = 0.0f;  ///< of the node with the most levels: the share of the picture's height down to which it is drawn
    };

    /// The levels of @p model, level 0 first: one for a model without levels, of screen size 0
    [[nodiscard]] Vector<ModelLevel> CountModelLevels(const ModelData& model);

    /// The member `levels` of an answer, `[{"triangles", "screenSize"}]`, written into the object that is open in @p writer
    void WriteModelLevels(JsonWriter& writer, Span<const ModelLevel> levels);

    /// What the engine makes of a model file it reads: its counts, its levels and the warnings the importer raised
    struct ModelReport {
        ModelCounts counts;
        Vector<ModelLevel> levels;
        Vector<String> warnings;
    };

    /**
     * @brief The one check of a `.glb` that `--check-model` and the asset import share: ImportGlb over @p bytes, then CountModel and CountModelLevels
     *
     * The error is the sentence of ImportGlb for a file it refuses. Takes no service, window or GPU.
     */
    [[nodiscard]] std::expected<ModelReport, String> InspectModel(Span<const uint8_t> bytes);

    /**
     * @brief The file named by `--check-model=<file>` among the program's arguments (without the program's name)
     *
     * No `--check-model` is `nullopt`. The error is the message for the console: no value, an empty one, or the flag given twice. The
     * caller exits with `kModelCheckExitUsage`.
     */
    std::expected<Optional<String>, String> ParseModelCheckArguments(Span<const String> arguments);

    /**
     * @brief What ImportGlb makes of the file at @p path, a real path; takes no service, window or GPU
     *
     * A file it reads is `{"ok":true,...}` with the members of `ModelCounts`, the `levels` and the `warnings`. A refused one is
     * `{"ok":false,"error":"<the sentence of ImportGlb>"}`. The error is a file that cannot be read.
     */
    std::expected<ModelVerdict, String> CheckModelFile(StringView path);

    /// CheckModelFile with the line printed to stdout, or the reason to stderr when there is no verdict; returns the exit code
    int RunModelCheckCommand(StringView path);

}  // namespace BECore
