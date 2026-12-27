#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Fuzz/FuzzMutator.h>

namespace BECore::Fuzz {

    /// The environment variable that makes FuzzCorpusTest.WriteSeeds write the generated seeds into the folder it names
    inline constexpr const char* kWriteSeedsVariable = "BAGI_FUZZ_WRITE_SEEDS";

    /// The bytes of @p text, for a seed that is a text
    inline FuzzBytes TextBytes(StringView text) {
        const auto* begin = reinterpret_cast<const uint8_t*>(text.data());
        return FuzzBytes(begin, begin + text.size());
    }

    /// A seed file: its name inside the folder of its target and its bytes
    struct FuzzSeedFile {
        Path folder;  ///< Relative to the corpus root (the corpusFolder of the target)
        String name;
        FuzzBytes bytes;
    };

    /**
     * @brief The seeds that are made by the engine's own writers (binary streams, saves, node files, frames, protocol messages, UI texts)
     *
     * Real inputs, not hand-typed bytes: when a format changes the seeds are made again, and the files under
     * tests/Fuzz/corpus change with it. A seed that came from a finding (fix-<what>) is never made here.
     */
    Vector<FuzzSeedFile> MakeGeneratedSeeds();

    /// The seeds of room_protocol, room_hub and control_request (FuzzRoomSeeds.cpp); MakeGeneratedSeeds adds them to its own
    void AddRoomAndControlSeeds(Vector<FuzzSeedFile>& seeds);

    /// The seeds of web_ui and ui_tables (FuzzUiSeeds.cpp); MakeGeneratedSeeds adds them to its own
    void AddUiSeeds(Vector<FuzzSeedFile>& seeds);

    /// The seeds of json (FuzzJsonSeeds.cpp); MakeGeneratedSeeds adds them to its own
    void AddJsonSeeds(Vector<FuzzSeedFile>& seeds);

    /// The seeds of skeleton (FuzzSkeletonSeeds.cpp): the helper skeleton of the tests as XML and as binary
    void AddSkeletonSeeds(Vector<FuzzSeedFile>& seeds);

    /// The seeds of clip and one of scene (FuzzClipSeeds.cpp); MakeGeneratedSeeds adds them to its own
    void AddClipSeeds(Vector<FuzzSeedFile>& seeds);

    /// The seeds of shader_binary (FuzzShaderSeeds.cpp); MakeGeneratedSeeds adds them to its own
    void AddShaderSeeds(Vector<FuzzSeedFile>& seeds);

    /// The seeds of environment_file and radiance_image (FuzzEnvironmentSeeds.cpp), made by the writer of the cooked file and by a small
    /// Radiance writer; MakeGeneratedSeeds adds them to its own
    void AddEnvironmentSeeds(Vector<FuzzSeedFile>& seeds);
    /// The seeds of http_response (FuzzHttpSeeds.cpp): an answer of every shape the reader tells apart
    void AddHttpResponseSeeds(Vector<FuzzSeedFile>& seeds);

    /// The seeds of script_call (FuzzScriptSeeds.cpp); those of script_source are script files of their own
    void AddScriptSeeds(Vector<FuzzSeedFile>& seeds);

    /// The seeds of gltf_layout (FuzzLayoutSeeds.cpp): a tree of pieces, and a file with a camera, the lights and what is skipped
    void AddLayoutSeeds(Vector<FuzzSeedFile>& seeds);

    /// The seeds of state_dump (FuzzDumpSeeds.cpp): dumps that read whole and one of each other stamp
    void AddStateDumpSeeds(Vector<FuzzSeedFile>& seeds);

    /// The seeds of font (FuzzFontSeeds.cpp): small TrueType, CFF and collection files with both character maps and every optional table
    void AddFontSeeds(Vector<FuzzSeedFile>& seeds);

    /// Writes every generated seed under @p corpusRoot (<corpusRoot>/<folder>/<name>); returns false if a file cannot be written
    bool WriteGeneratedSeeds(const Path& corpusRoot);

}  // namespace BECore::Fuzz
