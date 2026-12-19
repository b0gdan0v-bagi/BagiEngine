#include "AppBundle.h"

#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>
#include <BECore/Utils/AsciiText.h>

#if defined(PLATFORM_MACOS)
#include <mach-o/dyld.h>
#include <unistd.h>
#endif

namespace BECore {

    namespace {

        constexpr StringView kBundleExtension = ".app";
        constexpr StringView kContentsFolder = "Contents";
        constexpr StringView kProgramFolder = "MacOS";
        constexpr StringView kInfoPlist = "Info.plist";

        /// By full path: what `PATH` names first may be anything, and these decide what gets installed
        constexpr StringView kPlutil = "/usr/bin/plutil";
        constexpr StringView kCodesign = "/usr/bin/codesign";

        /// The line of `codesign -dvv` that only a signature made with a certificate has
        constexpr StringView kAuthorityLine = "Authority=";
        /// An ad hoc signature writes its requirement behind a `#`, so it does not start a line this way
        constexpr StringView kRequirementLine = "designated => ";
        /// Where macOS runs a downloaded app from that was never moved: a read-only copy with another path every time
        constexpr StringView kTranslocationFolder = "/AppTranslocation/";

        /// The rest of the first line of @p text that starts with @p start
        Optional<StringView> FindLine(StringView text, StringView start) {
            TextReader reader(text);
            while (const Optional<StringView> line = reader.ReadLine()) {
                if (line->starts_with(start)) {
                    return line->substr(start.size());
                }
            }
            return std::nullopt;
        }

    }  // namespace

    Optional<Path> FindAppBundle(const Path& executable) {
        const Path programs = executable.Parent();
        const Path contents = programs.Parent();
        const Path app = contents.Parent();
        if (programs.Filename().View() != kProgramFolder || contents.Filename().View() != kContentsFolder || app.Extension().View() != kBundleExtension) {
            return std::nullopt;
        }
        return app;
    }

    Optional<Path> FindRunningAppBundle() {
#if defined(PLATFORM_MACOS)
        uint32_t size = 0;
        _NSGetExecutablePath(nullptr, &size);  // says the size it needs, the terminator included
        String executable(size, '\0');
        if (size == 0 || _NSGetExecutablePath(executable.data(), &size) != 0) {
            return std::nullopt;
        }
        executable.resize(size - 1);
        const auto resolved = CanonicalPath(executable);
        return resolved ? FindAppBundle(Path(*resolved)) : std::nullopt;
#else
        return std::nullopt;
#endif
    }

    std::expected<ToolResult, String> RunSystemTool(Span<const StringView> argv, const ToolRunLimits& limits) {
        auto result = RunTool(argv, limits);
        if (result && result->exitCode != 0) {
            const String& said = result->standardError.empty() ? result->standardOutput : result->standardError;
            return std::unexpected(Format("{} ended with {}: {}", argv.front(), result->exitCode, AsciiText::TrimWhitespace(said)));
        }
        return result;
    }

    std::expected<String, String> ReadBundleValue(const Path& app, StringView key) {
        const Path plist = app / kContentsFolder / kInfoPlist;
        // Without `-o -` plutil writes what it extracts over the file, which breaks the signature
        const StringView argv[] = {kPlutil, "-extract", key, "raw", "-o", "-", plist.View()};
        auto result = RunSystemTool(argv);
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return String(AsciiText::TrimWhitespace(result->standardOutput));
    }

    std::expected<String, String> ReadUpdateRequirement(const Path& app) {
        const StringView describe[] = {kCodesign, "-dvv", app.View()};
        const auto signature = RunSystemTool(describe);
        if (!signature) {
            return std::unexpected(signature.error());
        }
        if (!FindLine(signature->standardError, kAuthorityLine)) {
            return std::unexpected(Format("'{}' is not signed with a certificate", app.View()));
        }
        const StringView ask[] = {kCodesign, "-d", "-r-", app.View()};
        const auto requirement = RunSystemTool(ask);
        if (!requirement) {
            return std::unexpected(requirement.error());
        }
        const Optional<StringView> line = FindLine(requirement->standardOutput, kRequirementLine);
        if (!line) {
            return std::unexpected(Format("'{}' has no designated requirement", app.View()));
        }
        return String(*line);
    }

    std::expected<void, String> VerifySignature(const Path& app, StringView requirement, const ToolRunLimits& limits) {
        const String test = Format("-R={}", requirement);
        const StringView argv[] = {kCodesign, "--verify", "--strict", "--deep", test, app.View()};
        if (const auto verified = RunSystemTool(argv, limits); !verified) {
            return std::unexpected(verified.error());
        }
        return {};
    }

    Optional<String> FindReplaceRefusal(const Path& app) {
        if (app.View().find(kTranslocationFolder) != StringView::npos) {
            return String("macOS runs this copy from a temporary place: move the app to Applications with Finder and start it again");
        }
#if defined(PLATFORM_MACOS)
        // The app itself too: a folder that takes no writes cannot be renamed
        const Path folder = app.Parent();
        if (access(folder.CStr(), W_OK) != 0 || access(app.CStr(), W_OK) != 0) {
            return Format("this account cannot replace the app in '{}'", folder.View());
        }
        return std::nullopt;
#else
        return String("only a macOS app replaces itself");
#endif
    }

}  // namespace BECore
