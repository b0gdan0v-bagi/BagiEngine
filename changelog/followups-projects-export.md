# The self-update clears what a crashed run left, an export refuses streamed content it cannot read, and a device run ignores other apps' errors

- Version: 1.115.0
- Entry: followups-projects-export
- Date: 2026-12-30
- Bump: minor

## Added
- `BECore/Utils/HostAddress.h`: `SplitHostPort()` and `IsLoopbackHost()` moved from the RemoteControl module to BECore, one rule for every host that may get a token in clear text. `RemoteControl/HostAddress.h` still brings them.
- `BECore/Config/ProgramConfig.h`: `IsProjectConfig()` and `OpenProgramConfig()`, for a setting that an open project must not choose. `ApplicationConfig.h` still brings them.

## Changed
- An editor that updates itself removes the hidden folder of an update that crashed or was killed, when no other copy runs.
- A web export refuses a link that leads nowhere below `config/streamed` or `assets/streamed`, and one of those names that is no folder; before, the page came out without the files.
- The Android signing key: a link to a key on a disk that is not mounted counts as the key, and a key folder that cannot be read is an error, not "no key yet". The export script follows the same rule. On macOS a new key is flushed to the drive.
- A run on an Android device leaves out native crashes and loader errors of other apps.
- The App panel takes and shows links to nodes and components as `call_method` does.
- The Projects dialog checks a project again when a send under the open dialog wrote a new record, and a build is recorded also when the list of projects cannot be written.
- The Todo tab says that a report waits for a sign-in, and a rejected sign-in is replaced only by one of the same store.
- Windows: a `pwsh.cmd` on `PATH` is not taken for a shell, and the program that opens a file from the Console does not run a `code.cmd` that lies in the working folder.
- The Console shows no "more lines" mark for a message that only ends with a line break.
- `IsTodoThisMachine()` is deprecated: use `IsLoopbackHost()`.
