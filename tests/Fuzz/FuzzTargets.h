#pragma once

#include <BECore/Save/SaveGame.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore::Fuzz {

    /// One fuzz target: untrusted bytes in, properties checked inside, a process that dies (FUZZ_CHECK, a sanitizer, an engine assertion) on a finding
    using FuzzFunction = void (*)(const uint8_t* data, size_t size);

    struct FuzzTarget {
        const char* name;          ///< The suffix of the libFuzzer executable (BagiFuzz<name>) and of the test case
        FuzzFunction function;     ///< Fuzz<name>
        const char* corpusFolder;  ///< The folder of tests/Fuzz/corpus with the seeds of this target
        uint32_t costWeight;       ///< How many times dearer than the binary reader one input is: the corpus test divides its default iteration count by it
    };

    /// Every target, in a fixed order; the corpus test and the libFuzzer wrappers (cmake/BagiFuzz.cmake) use the same functions
    Span<const FuzzTarget> FuzzTargetList();

    /// Prints the failed condition and aborts the process: the corpus test and a libFuzzer run both see a crash
    [[noreturn]] void FuzzCheckFailed(const char* condition, const char* file, int line);

    /// A property of a target. Not an engine ASSERT: it must hold in every build, asserts on or off
#define FUZZ_CHECK(condition)                                                                                                                                                                          \
    do {                                                                                                                                                                                               \
        if (!(condition)) {                                                                                                                                                                            \
            ::BECore::Fuzz::FuzzCheckFailed(#condition, __FILE__, __LINE__);                                                                                                                           \
        }                                                                                                                                                                                              \
    } while (false)

    /**
     * @brief The same bytes under a header that is true (magic, version, payload size)
     *
     * Any change of the length breaks the payload size of a binary stream, and the load stops at the header, before the checks that matter: a target
     * that reads a binary stream feeds the repaired bytes too. The version is kept when it is 1, the current one otherwise. Empty when there is no room for a header.
     */
    Vector<uint8_t> WithTrueBinaryHeader(const uint8_t* data, size_t size);

    // =============================================================================
    // The targets (one file each, tests/Fuzz/Fuzz<Name>.cpp)
    // =============================================================================

    /// BinaryDeserializer::LoadFromBuffer, then every read over the whole document, then the same buffer again
    void FuzzBinaryDeserializer(const uint8_t* data, size_t size);

    /// LoadContentBytes (the loader that trusts the hashes of a cooked file) with and without the hash check, then LoadFromContent against the reader of the whole stream
    void FuzzBinaryContent(const uint8_t* data, size_t size);

    /// XmlDeserializer::LoadFromString, lenient and strict: every read over the whole document, strict refusals against a grammar of the values, a reflected probe type, and the same under strict
    /// layout
    void FuzzXmlDeserializer(const uint8_t* data, size_t size);

    /// JsonTape and JsonDeserializer over a JSON text: the probe types read under every mode of diagnostics, a round trip through JsonStreamSerializer, the text written back by WriteJson, and the
    /// document as the arguments of CallMethod
    void FuzzJsonDeserializer(const uint8_t* data, size_t size);

    /// SaveGameService on a folder of the process: the bytes as a slot file, Peek and Load of a reflected state
    void FuzzSaveEnvelope(const uint8_t* data, size_t size);

    /// The text of a scene node file and of a scene (split at the first NUL byte) through the expansion of node references and the deserialization of the components
    void FuzzSceneNode(const uint8_t* data, size_t size);

    /// WebSocketFrameParser over a stream of frames (the first byte picks the sender, the message limit and the chunking): chunked and whole agree, limits hold, frames re-encoded for the other role
    /// read back
    void FuzzWebSocketFrame(const uint8_t* data, size_t size);

    /// The opening handshake from both sides (the first byte picks the policy): a request head, a response head and a URL, with the properties that tie them together
    void FuzzHandshake(const uint8_t* data, size_t size);

    /// The messages of the room protocol, both directions: size limits, round trips through the builders, stable refusal codes, and the player name sanitizer
    void FuzzRoomProtocol(const uint8_t* data, size_t size);

    /// A RoomHub over the demo card game fed with a stream of operations (message, connect, disconnect, tick): every text it sends is judged (JSON, tokens, hidden cards), the counts stay in the
    /// limits
    void FuzzRoomHub(const uint8_t* data, size_t size);

    /// ControlService::Post of the bytes with the builtins and the game methods registered: one answer per request, with the request's id
    void FuzzControlRequest(const uint8_t* data, size_t size);

    /// A request to the editor's MCP server, whole or the body of one that carries the token (it opens with `{`): the parser, the local policy and
    /// the protocol over a service with scene methods. Only tools of the table are called, every answer is whole HTTP and JSON-RPC, none tells the token
    void FuzzMcpRequest(const uint8_t* data, size_t size);

    /// HttpResponseReader over a byte stream (the first two bytes pick the body limit and the piece size): whole, byte by byte and in pieces give one answer,
    /// an accepted one keeps the limit and has no line break or NUL in its header values, a refusal says why in a tidy line
    void FuzzHttpResponse(const uint8_t* data, size_t size);

    /// The web-style UI front end: `html, NUL, css` through UIWebCompiler::Compile (twice), the report judged, the compiled XML read by XmlDeserializer and UIScreenContent
    void FuzzWebUi(const uint8_t* data, size_t size);

    /// UIStrings::LoadFromXml and UIThemes::LoadFromXml over an XML text (the root picks the table): the complaints, what the table holds, loading twice
    void FuzzUiTables(const uint8_t* data, size_t size);

    /// A panel asset (`LoadPanelAsset`, BECore/Widgets/PanelAssets) from XML text: bounded, tidy issues, the same twice, no issue exactly when the tree satisfies the format, a valid asset
    /// writes and reads back
    void FuzzPanelAsset(const uint8_t* data, size_t size);

    /// A clip file (`ReadClip`, BECore/Clips) as XML text or a cooked document: tidy refusals, the same twice, an accepted clip within `ClipLimits` and unchanged by `Sanitized()`, a round trip
    /// through `XmlSerializer`, and `CheckClip` over a tree local to the call
    void FuzzClipFile(const uint8_t* data, size_t size);

    /// The numbers of a content file in the pure UI geometry (box mesh, nine-slice, rect and stack layout, canvas scale and layout), as raw float bits: bounded results, no NaN or infinity
    void FuzzUiGeometry(const uint8_t* data, size_t size);

    /// DecodeWav (BECore/Audio): every RIFF WAVE file that decodes has a sound the engine plays (channels, rate, finite samples), the same twice; a refusal says why
    void FuzzAudioWav(const uint8_t* data, size_t size);

    /// DecodeFlac (BECore/Audio, the vendored dr_flac) with a frame limit: a sound the engine plays or a refusal that says why, the same twice, the same
    /// samples read as a stream, and a lossless round trip through EncodeWav
    void FuzzAudioFlac(const uint8_t* data, size_t size);

    /// DecodeOgg (BECore/Audio, the vendored stb_vorbis) with a frame limit, its decoder in scratch memory and on the heap: a sound the engine plays
    /// or a refusal that says why, the same from both, and finite samples from the stream and after its rewind
    void FuzzAudioOgg(const uint8_t* data, size_t size);

    /// Font::CreateFromMemory (BECore/Text, CheckFontData before the vendored stb_truetype) and every query over what loads: metrics, glyph boxes and
    /// pictures, kerning and the family name, all of them finite and no larger than the font may make them
    void FuzzFontFile(const uint8_t* data, size_t size);

    /// ImportGlb (BECore/Model): an accepted model is whole (every index in range, parents first, influences inside their skin, keys and values that
    /// agree) and its clips sample; a refusal is a line for the log; the same bytes give the same answer
    void FuzzGlb(const uint8_t* data, size_t size);

    /// ReadGlbLayout (BECore/Model): an accepted layout has its parents first, names that are unique, finite numbers within their ranges; a refusal
    /// is a line for the log; the same bytes give the same answer
    void FuzzGltfLayout(const uint8_t* data, size_t size);

    /// ReadJpegSides (BECore/Renderer): sides of 16 bits or a refusal that is a line for the log; the walk ends at the first end marker, so
    /// what follows an accepted file and an accepted start of a file change nothing
    void FuzzJpegSides(const uint8_t* data, size_t size);

    /// ReadSkeletonData (BECore/Skeleton2D) over the bytes as an XML and as a binary file: a refusal is a line for the log; a skeleton that passes
    /// plays through a two-track SkeletonAnimator with a cross-fade, every pose is whole and every vertex buffer is filled or untouched; the result is
    /// judged finite only for numbers that cannot overflow (the validator bounds sizes, not magnitudes)
    void FuzzSkeleton(const uint8_t* data, size_t size);

    /// ReadShaderBinary (BECore/Renderer/Shader): a shader whose interface and blobs agree, written back as the very bytes it was read from; every
    /// other file is a refusal that is a line for the log
    void FuzzShaderBinary(const uint8_t* data, size_t size);

    /// A script file in a LuauVm with small budgets over a script host: loaded, instanced, its hooks run; failures have a message, the VM serves the next chunk and stays about its cap
    void FuzzScriptSource(const uint8_t* data, size_t size);

    /// A stream of operations on a ScriptHost (FuzzScriptCallInput.h): a refusal has a message, a refused write changes nothing, a refused call runs no method, an ended handle stays ended
    void FuzzScriptCall(const uint8_t* data, size_t size);

    /// The lossless XML model of the content migration (BECore/Migrate): a refusal with a place, or a text written back byte for byte whose
    /// edited form parses to the tree the model holds
    void FuzzXmlText(const uint8_t* data, size_t size);

    /// CookedTexture::Open, the reader of a cooked KTX2 file (CoreSDL), the reads of what opens, and the key lookup and seal of the writer over any bytes
    void FuzzCookedTexture(const uint8_t* data, size_t size);

    /// ReadEnvironmentFile (BECore/Renderer/Environment) as the bytes are and under a true digest: an accepted file is valid data that the writer turns back into the same bytes, and
    /// every other is a refusal that is a line for the log
    void FuzzEnvironmentFile(const uint8_t* data, size_t size);

    /// ReadRadianceImage (BECore/Renderer/Environment): a refusal is a line for the log, an accepted image has finite texels from zero up and reads the same under its own longest side as the limit
    void FuzzRadianceImage(const uint8_t* data, size_t size);

    /// ParseStateDump and the detached read of the scenes (BECore/Dump), as the bytes are and under the stamps of the build: a dump that is taken is
    /// written and taken again, every other is a refusal that says why
    void FuzzStateDump(const uint8_t* data, size_t size);

    /// ParseScenario and the judge of its expectations (BECore/Scenario): a refusal has a reason and a line, an accepted file is written back as the same calls
    void FuzzScenarioFile(const uint8_t* data, size_t size);

    /// A TerminalScreen fed what a program prints, between resizes, keys, the mouse and pastes: the cursor stays inside the screen, the size is
    /// the one asked, the title and the scrollback keep their bounds
    void FuzzTerminalOutput(const uint8_t* data, size_t size);

    /// FillSheetReport in both formats and ParseSymbol over the same text: a refusal says why and stays bounded, a text with no placeholder comes back as it is
    void FuzzSheetReport(const uint8_t* data, size_t size);

    /// CompileField over a language of every shape, with and without derivatives and a unit: a refusal says why, and a program that compiles runs on a cell
    void FuzzFieldFormula(const uint8_t* data, size_t size);

    /// The app FuzzStateDump reads dumps of
    inline constexpr StringView kFuzzDumpApp = "FuzzApp";

    /// What a seed of state_dump holds instead of the engine and content versions: a seed with the numbers of one build would go stale with a release
    inline constexpr StringView kDumpEngineToken = "{engine}";
    inline constexpr StringView kDumpContentToken = "{content}";

    /// The bytes with the first of each token above replaced by the version of this build; empty when they hold neither
    Vector<uint8_t> WithBuildDumpStamps(const uint8_t* data, size_t size);

    /// The schema FuzzSaveEnvelope loads with; the save seeds are named after its versions (current, oldest, one outside each end)
    inline constexpr SaveSchema kFuzzSaveSchema{"FuzzGame", 3, 2};

    /// A save file as the seeds make it: the bytes SaveGameService::Save writes for the probe state under the given game id and schema version
    Vector<uint8_t> MakeSaveFileBytes(StringView game, uint32_t version);

    /// A file as ScriptStore writes it, with one value of each type
    Vector<uint8_t> MakeScriptStoreFileBytes();

}  // namespace BECore::Fuzz
