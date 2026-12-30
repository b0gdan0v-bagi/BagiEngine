#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/File/Path.h>
#include <BECore/Model/ModelCheckCommand.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/ArtGenAnswers.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class SceneNode;
    struct ArtGenVariant;

    /// What WriteModelIntoAssets wrote
    struct ArtGenModelWritten {
        String modelPath;  // what a ModelRendererComponent names: "assets/artgen/<name>.glb"
        Path modelFile;
        Path provenanceFile;
        ModelCounts counts;
        size_t levelZeroTriangles = 0;  ///< what a person is told: counts.triangles sums the levels of detail
    };

    /**
     * @brief Writes the generated model @p sourceFile into @p assetsDir (the game's top `assets` layer) as `artgen/<name>.glb`, with
     * `artgen/<name>.glb.artgen.json`: the generation's record plus `accepted`, replacing an earlier accept of the name (a legacy record of the
     * model goes, RemoveLegacyProvenance). No services. A name whose file or record the folder holds in other letters is refused, nothing written.
     *
     * The bytes go in as they are, and only after ImportGlb read them: a bad name, an unreadable source, a file the engine refuses and an
     * `attribution` of the provenance that ReadArtGenAttribution refuses are errors and nothing is written. The game's notices file, beside
     * @p assetsDir, gets the row of an attribution that needs one and loses the row of the path otherwise (EditArtGenNotices).
     */
    std::expected<ArtGenModelWritten, String> WriteModelIntoAssets(const Path& sourceFile, const Path& provenance, const Path& assetsDir, StringView name);

    /// Calls ReloadModel on every ModelRendererComponent under @p root whose model is @p model; returns how many
    uint32_t ReloadModelsUsing(SceneNode& root, PoolString model);

    /**
     * @brief The editor's ArtGenSession::ModelAcceptor: WriteModelIntoAssets into the game's assets, the old model of that path evicted from
     * the resource cache and every ModelRendererComponent of the active scene that names it reloaded; with @p node, the model put on its
     * ModelRendererComponent, as one step of the scene edit history, which takes back the node's model and none of the files.
     *
     * Answers the model members of `ArtGenAcceptAnswer`; a failure is `artgen_accept_failed`, and a node without the component fails before
     * anything is written.
     */
    std::expected<ArtGenAcceptAnswer, ControlError> AcceptModelForControl(const ArtGenVariant& variant, StringView name, SceneNode* node);

}  // namespace BECore
