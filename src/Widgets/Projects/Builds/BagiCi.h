#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

/// The editor's side of the program that keeps a person's builds; its contract: `Builds/CLAUDE.md`
namespace BECore {

    inline constexpr StringView kBagiCiProgram = "bagi-ci";
    /// Names the program to run instead of the one that is found; no file there means no program
    inline constexpr const char* kBagiCiVariable = "BAGI_CI";

    /// The program that @p variable (the value of kBagiCiVariable, nothing when unset) and this computer give
    [[nodiscard]] Optional<String> FindBagiCi(const Optional<String>& variable);

    /// The program on this computer, or nothing. Looked for at the first call and kept for the run of the editor. Main thread only
    [[nodiscard]] const Optional<String>& GetBagiCi();

    /// For tests: what GetBagiCi answers until ResetBagiCiForTests
    void SetBagiCiForTests(Optional<String> program);
    void ResetBagiCiForTests();

    /// The arguments that list the sent projects
    [[nodiscard]] Vector<String> BuildBagiCiList(StringView program);

    /// The arguments that put build @p build of @p project into @p folder, which must not exist
    [[nodiscard]] Vector<String> BuildBagiCiGet(StringView program, StringView folder, int64_t build, StringView project);

    /// One sent build as the program names it. Every text is the server's and may hold anything
    struct BagiCiBuild {
        int64_t id = 0;
        String project;
        String sha256;
        String note;
        String machine;
        /// ISO 8601, UTC
        String madeAt;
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
        String folder;
        BagiCiBuild build;
    };

    /// How a run of the program ended
    struct BagiCiAnswer {
        int exitCode = 0;
        /// The line of JSON of standard output; empty without one
        String report;
        /// The end of standard error
        String errorTail;
    };

    /// The sent builds, or one line for the person that says why there are none; a report of a wrong shape is refused whole
    [[nodiscard]] std::expected<BagiCiList, String> ReadBagiCiList(const BagiCiAnswer& answer);

    /// What a `get` put where, or why it did not
    [[nodiscard]] std::expected<BagiCiFetched, String> ReadBagiCiFetched(const BagiCiAnswer& answer);

    /// How far a whole `get` is, 0 to 1, by the last line `[k/n] ... <percent>%` of @p errorTail; nothing without one
    [[nodiscard]] Optional<float> ParseBagiCiProgress(StringView errorTail);

    /// The last line of @p text that is not blank, as one line for the person: control characters as blanks, cut
    [[nodiscard]] String LastBagiCiLine(StringView text);

}  // namespace BECore
