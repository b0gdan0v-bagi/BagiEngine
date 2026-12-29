#pragma once

#include <BECore/Types/Types.h>

/// What `CreateProcessW` takes, made from the engine's UTF-8 text. No Windows type here, so a header of any platform may include it
namespace BECore::WindowsProcessText {

    /// Appends @p argument to a command line so that the C runtime of the program splits it back into the same text. Every platform has it
    void AppendArgument(String& line, StringView argument);

    /// `AppendArgument` with the quotes even where the runtime does not need them: for a line another reader splits first. Every platform has it
    void AppendQuotedArgument(String& line, StringView argument);

    /// Whether Windows would run @p program through cmd.exe, whose rules read an argument as a command. Trailing dots and blanks are no part
    /// of a name: `x.cmd.` and `x.cmd ` are the file `x.cmd`. Every platform has it
    [[nodiscard]] bool IsBatchFile(StringView program);

    /// The error of a starter that does not run @p program because it is a batch file. Every platform has it
    [[nodiscard]] String BatchFileRefusal(StringView program);

    /// @p text as UTF-16 with a terminating zero. Windows only
    [[nodiscard]] Vector<wchar_t> Wide(StringView text);

    /// The environment block of `CREATE_UNICODE_ENVIRONMENT` made of `name=value` entries. Windows only
    [[nodiscard]] Vector<wchar_t> EnvironmentBlock(const Vector<String>& variables);

}  // namespace BECore::WindowsProcessText
