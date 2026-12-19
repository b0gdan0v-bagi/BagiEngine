# The editor app replaces itself

A newer build of the packaged macOS editor (`tools/export/CLAUDE.md`, "The macOS app") is checked and put in the place of the running one. A mistake here installs a foreign build or loses the app, so every step refuses when unsure. System tools are run by full path: what `PATH` names first may be anything.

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
