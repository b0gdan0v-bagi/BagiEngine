#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/ToolProcess.h>
#include <expected>

namespace BECore {

    /// The bundle whose program @p executable is (`<name>.app/Contents/MacOS/<file>`); none for a program that lies anywhere else
    [[nodiscard]] Optional<Path> FindAppBundle(const Path& executable);

    /// FindAppBundle of the running program, links resolved; none on every platform but macOS
    [[nodiscard]] Optional<Path> FindRunningAppBundle();

    /// RunTool for a tool of the system, where a non-zero exit is an error too, with what the tool said
    [[nodiscard]] std::expected<ToolResult, String> RunSystemTool(Span<const StringView> argv, const ToolRunLimits& limits = {});

    /// The text of @p key of the bundle's `Info.plist`
    [[nodiscard]] std::expected<String, String> ReadBundleValue(const Path& app, StringView key);

    /**
     * What another build has to meet to count as the same program as the installed @p app: the designated requirement of its signature.
     * An error for a copy signed ad hoc or not at all, which has no certificate to hold a download against.
     */
    [[nodiscard]] std::expected<String, String> ReadUpdateRequirement(const Path& app);

    /// Whether the signature of @p app is whole, nested code and resources included, and meets @p requirement
    [[nodiscard]] std::expected<void, String> VerifySignature(const Path& app, StringView requirement, const ToolRunLimits& limits = {});

    /// Why the program cannot replace @p app where it lies; none when it can
    [[nodiscard]] Optional<String> FindReplaceRefusal(const Path& app);

}  // namespace BECore
