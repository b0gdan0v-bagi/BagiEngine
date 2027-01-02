# The editor app replaces itself

A newer build of the packaged macOS editor (`tools/export/CLAUDE.md`, "The macOS app") is checked and put in the place of the running one. A mistake here installs a foreign build or loses the app, so every step refuses when unsure. System tools are run by full path: what `PATH` names first may be anything.

## The check for a newer release

- `config/ReleaseConfig.xml` (`<root url="..." build="..."/>`, `url` `https://` or `file://`), which only a package made for releases has, turns it on; `build`, optional, is the package's own build number, written by `tools/export`. A project's file is ignored. The address is asked once a run, when the main menu's model first updates, by `curl` as a child process.
- The answer is `{"version": "MAJOR.MINOR.PATCH", "url": "https://...", "build": <n>}`, `build` optional. When the answer and the package both name a build, only a higher one offers the link (`help.openRelease`), whatever the versions: the published builds of one engine version differ. Else a version above the one the package shows does: the `changelog/version.txt` of the program's content roots, never of the open project (a project is not the program), and `kEngineVersion` for a program without one. So a hand-hosted file of two texts works. A failure is only a log line.
- `ReleaseCheck` belongs to the process, not to a model: two bars hold a model each and a mode switch makes them again.
- The macOS app can put that release in its own place (`help.updateApp`, `help.cancelUpdate`): the rest of this file.

## Which copy may update itself

- A program in `<name>.app/Contents/MacOS/` (`FindRunningAppBundle`). The bundle's `Resources`, which `SDL_GetBasePath` names, is not asked.
- Signed with a certificate (`ReadUpdateRequirement`). Its designated requirement is what a download is held against; an ad hoc or unsigned copy has nothing to hold it against, so it never updates.
- Replaceable (`FindReplaceRefusal`): not translocated (macOS runs a never-moved download from a read-only copy under another path, so a swap there changes nothing the person has), and both the app and its folder take writes. A folder that takes none cannot be renamed even inside a writable one.

## The order of the checks (`StageAppUpdate`)

1. **The names of the archive**, before anything is written: relative, no `..`. The listing reads the zip's central directory while `ditto` unpacks by the local headers, so this is the first refusal and not the only fence: `ditto` keeps what it writes below its folder, and makes symbolic links last, so no entry is written through one.
2. **One `.app`**, a real folder, at the top. Its name is the build's own, not what the person renamed theirs to.
3. **The same bundle id, the offered build, above the installed one.** A signed older build would pass the signature, so this is what stops a downgrade.
4. **The signature, last**, over what is on disk: `codesign --verify --strict --deep` with the installed copy's requirement.

A refusal removes the staging folder.

## The staging folder and the swap

- `.<name>.update-<random>/` beside the app: on its volume, so the swap is two renames and never a copy that can stop half way. The system temp folder may be another volume.
- `SwapApp` moves the app to `old.app` in it and the candidate to the app's path. A failed second rename puts the old app back; when that fails too (`oldAppStaged`), the folder holds the only copy and must not be removed.
- A running program still loads files of its bundle by path, so the swap waits until nothing reads it.
- A crash or a kill leaves the folder, with a whole app in it. The inspection of a replaceable copy removes those of its own name beside it (`RemoveLeftoverStagingFolders`), only while no other process runs the program: it may hold a checked build in one.

## Signing in

Only a release of the site can be downloaded (`ParseUpdateSite`): a hand-hosted `latest.json` names a page, not a file and no way to sign in. No host name is in the code.

The site signs the program in through the system's browser (PKCE): the program listens on the loopback (`SignInListener`), the browser opens the start address and comes back with a code, and the program asks the site for the session with the code and its verifier. A refusal in the browser never comes back, so the wait has a limit and a cancel. The claim goes to the site the program opened, never to the `host` of the return, which whoever sent that request chose.

## Secrets

The code with its verifier, and later the session cookie, are each enough to act as the person.

- Never on a command line, which every process sees: `CurlRequest` puts the address and the cookie into a `--config` file of mode 0600.
- Never in a file with the default mode: curl writes the response headers, which carry the cookie, to its pipe.
- No redirect is followed, so nothing is sent to a second address.
- The session file (`AppSessionFile`) is in the editor's person folder, names its origin and gives its cookie to no other; a file others can read is refused.

## The download

`DownloadAppBuild` asks for `<page of the offer><build>.zip` with the session and holds the file against the `X-Content-Sha256` of the same answer. The digest guards the transfer; what guards against a foreign build is the signature check of the staging. An answer without a digest is refused.

- 401: the session has ended. It is removed, and the person signs in again.
- 403: the account may not see the page. A new sign-in with it changes nothing, so the session stays.
- A transfer has a size limit and a stall limit, no limit of its whole time.
- A failed or cancelled download leaves no file.


## The updater of a run

`AppUpdater` is one for the process and takes what `ReleaseCheck` found. It waits for the person at every step that changes something: the sign-in ends at "Update and restart", which downloads and then quits.

- A copy is inspected only once there is an offer, so a developer's build runs no tool for it. A copy that never updates (no bundle, no certificate, a build without the loopback listener, a release that is not the site's) stays `Unavailable`; one that cannot be replaced where it lies still offers, and says why when the person takes the step.
- **Threads.** Whatever runs a tool or waits for the network runs on the updater's own thread, one step at a time, and leaves a continuation for the main thread. The services are the seam: no test reaches the network or a browser.
- **Cancel** is a flag the listener and curl watch. `ditto`, `codesign` and `shasum` are not stopped: their step ends first, and its result is thrown away. Quitting waits for the same.
- **The restart is refused** while a field holds typed text (no document has it yet, and a download ends at any moment), while an editor document is unsaved (a quit of the desktop asks nothing) and while another process runs this program, whose files would change under it. The checked build stays in the staging folder, so the next try downloads nothing; a quit removes it.

## The swap at the end

`Application::Cleanup` takes the `PendingAppInstall`, destroys the updater and swaps only after `OnApplicationDeinit`: the worker threads are joined, so nothing reads the bundle, and the log still writes. A detached `/bin/sh` then waits for the process to end, removes the staging folder and opens the app, on the project that was open. Paths reach it as positional arguments. After a failed swap it opens the old app, and keeps the staging folder when that holds the only copy of it.
