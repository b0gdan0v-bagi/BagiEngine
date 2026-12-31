#pragma once

#include <BECore/PoolString/SharedNames.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

/// The editor's side of the program that keeps a person's artifacts; its contract: `Artifacts/CLAUDE.md`
namespace BECore {

    inline constexpr StringView kBagiCiProgram = "bagi-ci";
    /// Names the program to run instead of the one that is found; no file there means no program
    inline constexpr const char* kBagiCiVariable = "BAGI_CI";

    /// The program that @p variable (the value of kBagiCiVariable, nothing when unset) and this computer give
    [[nodiscard]] Optional<String> FindBagiCi(const Optional<String>& variable);

    /// The program on this computer, or nothing. Looked for at the first call and kept for the run of the editor. Main thread only
    [[nodiscard]] const Optional<String>& GetBagiCi();

    /// For tests: what GetBagiCi answers from now on. Nothing brings the lookup back
    void SetBagiCiForTests(Optional<String> program);

    /// The kinds the engine itself names; an app gives the program's word for a kind of its own
    struct BagiCiKinds {
        static constexpr auto app = SharedNames::app;
        static constexpr auto project = "project"_intern;
    };

    /// Whether @p kind can name a kind: lower case letters, digits and dashes, a letter first. It becomes part of a flag of the command line
    [[nodiscard]] bool IsBagiCiKind(StringView kind);

    /// The arguments that list what was sent of @p kind, only that of one project when @p project names it
    [[nodiscard]] Vector<String> BuildBagiCiList(StringView program, PoolString kind, StringView project = {});

    /// The arguments that get build @p build of @p project, of @p kind, into @p into, which must not exist; without @p build the newest one
    [[nodiscard]] Vector<String> BuildBagiCiGet(StringView program, PoolString kind, StringView into, Optional<int64_t> build, StringView project);

    /// What one `put` sends. An empty text and an absent value are left to the program
    struct BagiCiPutRequest {
        PoolString kind;
        /// All of the one kind
        Vector<String> paths;
        /// The project they are filed under
        String name;
        String engineVersion;
        Optional<uint32_t> contentVersion;
        /// Given and empty is an empty note
        Optional<String> note;
    };

    [[nodiscard]] Vector<String> BuildBagiCiPut(StringView program, const BagiCiPutRequest& request);

    /// The note of a send: @p text as one line, ending in the version the folder came from when @p from names one. The whole is as long as
    /// the server keeps, so it is @p text that is cut
    [[nodiscard]] String BuildBagiCiNote(StringView text, Optional<int64_t> from);

    /// One sent build as the program names it. Every text is the server's and may hold anything
    struct BagiCiBuild {
        int64_t id = 0;
        String project;
        String sha256;
        String note;
        String machine;
        /// ISO 8601, UTC
        String madeAt;
        /// The program's words, which may be ones this editor does not know; empty when the server names none, as is `file`
        String kind;
        String platform;
        String file;
        uint64_t size = 0;
        /// Empty when the sender recorded none
        String engineVersion;
        Optional<uint32_t> contentVersion;
    };

    struct BagiCiList {
        /// The one sent last first
        Vector<BagiCiBuild> builds;
    };

    struct BagiCiFetched {
        /// Where the program put it: a folder, or a file for a kind that is one
        String path;
        BagiCiBuild build;
    };

    /// What a `put` ended with: the build the server keeps for the files that were sent
    struct BagiCiSent {
        BagiCiBuild build;
        /// The same files were sent before: the build is that one, with the new note
        bool already = false;
    };

    /// How a run of the program ended
    struct BagiCiAnswer {
        int exitCode = 0;
        /// The line of JSON of standard output; empty without one
        String report;
        /// The end of standard error
        String errorTail;
    };

    CORE_ENUM(BagiCiPutStatus, uint8_t, Sent, Already, Failed)

    /// One named item of a `put`
    struct BagiCiPutRow {
        BagiCiPutStatus status = BagiCiPutStatus::Failed;
        /// The program's text as it came
        String error;
        /// What the server keeps of it; nothing when the item failed or the row holds no whole build
        Optional<BagiCiBuild> build;
    };

    /// The line of JSON a `put` ends with
    struct BagiCiPutReport {
        bool ok = false;
        String error;
        /// In the order of the paths; may be shorter than they are
        Vector<BagiCiPutRow> builds;
        /// The page that lists what was sent; empty without one
        String page;
    };

    /// Nothing for a text that is no report: a wrong shape is refused whole, so nothing is called sent on a guess
    [[nodiscard]] Optional<BagiCiPutReport> ParseBagiCiPutReport(StringView line);

    /// The listed artifacts, or one line for the person that says why there are none; a report of a wrong shape is refused whole
    [[nodiscard]] std::expected<BagiCiList, String> ReadBagiCiList(const BagiCiAnswer& answer);

    /// What a `get` put where, or why it did not
    [[nodiscard]] std::expected<BagiCiFetched, String> ReadBagiCiFetched(const BagiCiAnswer& answer);

    /// What a `put` sent, or why it did not
    [[nodiscard]] std::expected<BagiCiSent, String> ReadBagiCiPut(const BagiCiAnswer& answer);

    struct BagiCiProgress {
        /// 0 to 1, of the packing while `packing`, else of the whole transfer
        float fraction = 0.0f;
        /// A `put` of a project or a run packs it before it is sent. True until the first progress line, whatever the command
        bool packing = true;
    };

    /// One progress line `[k/n] <file> <percent>%` of a transfer tool
    struct BagiCiProgressLine {
        /// 0 to 1 of the whole transfer: `percent` is of file k of n
        float fraction = 0.0f;
        /// What stands between the two numbers, blanks included; a view of the line
        StringView name;
    };

    /// @p line read as a progress line; nothing for any other line. Only the numbers at both ends are read: the name between them may hold
    /// spaces and be garbled by a code page
    [[nodiscard]] Optional<BagiCiProgressLine> ParseBagiCiProgressLine(StringView line);

    /// How far a `get` or a `put` is, by the last line `[k/n] ... <percent>%` of @p errorTail; nothing without one
    [[nodiscard]] Optional<BagiCiProgress> ParseBagiCiProgress(StringView errorTail);

    /// The last line of @p text that is not blank, as one line for the person: control characters as blanks, cut
    [[nodiscard]] String LastBagiCiLine(StringView text);

}  // namespace BECore
