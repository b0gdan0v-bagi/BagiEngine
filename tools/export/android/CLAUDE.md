# tools/export/android

The APK of a project folder of data. What the project says about it: the docstring of `android_project.py`. The editor reads the same in C++ (`ExportAndroidProject` of `src/Widgets/Export/`), and `tests/android_settings_cases.json` holds both to the same settings and refusals: a rule changes with a case there.

## The command

```bash
export.py build --project <project folder> --config debug|release --platform android [--preset <p>] [--out <dir>]
```

On macOS or Windows with the Android SDK, its NDK, a JDK and the Vulkan SDK (the shader cook). The output, `<project>/dist/<Name>-android-<config>`, holds `<Name>.apk` and the marker, whose first line is that file's name; `run` refuses it and says how it reaches a phone. An app of a CMake project is not taken: `tools/mobile/apk_target.py`.

What the settings, `permissions.json` (also a name the engine's manifest has), the key folder or a missing tool can refuse is refused before any build, and on Windows so is a project named as a device. Then:

1. **configure:** the release player of the host cooks and checks a staged copy of the project, as for its web page (`../web/CLAUDE.md`), and `android-<config>` is configured in `<engine>/build/export/android-<config>-player`, tests off, apart from an app's own APK builds.
2. **build:** `BagiPlayer`.
3. **package:** `build_apk` of `tools/mobile/android_apk.py` over the description of that build, with the staged copy as the app root and a cook composed of two layers: the engine's shaders (those of every layer when a source of the project replaces one of the engine's) and the project's own. Signed with the person's key, the NDK's notices checked; only the APK goes into the output.

- Both configurations strip the libraries. `debug` is also debuggable and signed with the same key, so the two install over each other.
- The phone's settings are the engine's `mobile/config/` alone: the staged copy takes no `mobile/` folder of the project.

## The ready player

```bash
export.py android-player [--out <file>]     # default <engine>/dist/BagiAndroidPlayer-<version>.zip
```

One file with everything an APK needs but the project, made on a machine that has what the command above needs. Its steps are those above with no project: the host's cook of the player, `android-release` in the same build folder, then the file. It replaces nothing but a player, and only once the new one is whole.

The file is a zip (`android_player.py`, whose `FORMAT` numbers this layout):

| Entry | What |
|-------|------|
| `player.json` | `format`, the engine's `version` and `commit`, `target`, `abi`, `minSdk` |
| `apk/` | the APK's entries, not yet signed: the linked binary manifest (placeholder package, label, version and orientation; no `permissions.json`), `resources.arsc`, `res/`, `classes.dex`, `lib/<abi>/` stripped, `assets/THIRD_PARTY_NOTICES.txt` |
| `engine/` | an engine root as the packer reads it: `config/`, `assets/`, `mobile/config/`, the files `bundle_sources` picks |
| `shaders/` | the cooked `.shaderbin` files of the engine's shaders |

- The content of `tools/player` is not in it: a project's takes its place.
- A reader takes only a player of its own engine version and of the commit of its `HEAD` (empty outside git): the libraries, the content and the manifest go together. Uncommitted changes are not seen, so after an edit of the engine the player is made again.
- A name that would leave the folder it is unpacked into is refused.
- **The editor's package carries one:** `export.py build --project . --target BagiPlayer --config release --app --android-player <file>` (the engine's own editor, macOS) unpacks the file, `player.json` with it, into `BagiEngine.app/Contents/Resources/android-player/`, so the editor reads plain files. The commit is checked there and nowhere later: the running editor knows none, and the player is sealed in the same bundle.

## From a ready player

```bash
export.py build --project <project folder> --config release --platform android --android-player <file> [--host-player <exe>]
```

The same output with no Android SDK, NDK or JDK. The player file (its engine version and commit), the settings, the key folder and the output folder are looked at before anything is built.

| Step | What | Needs on the machine |
|------|------|----------------------|
| configure | the release desktop player is built and cooks the engine's content; nothing with `--host-player` | CMake, a compiler, the Vulkan SDK |
| build | that desktop player, or `<exe>`, a built `BagiPlayer` of this checkout, migrates, checks and cooks a staged copy of the project | `slangc` and `spirv-cross`, or the shader cache |
| package | the manifest rewritten, the project's icon over the player's, the bundle, `apk_file.py` and the key | Python |

- The engine's shaders are those of the player file, and those of the desktop cook when a source of the project replaces one of the engine's.
- With `--host-player` the host may be Linux too. It is only checked to be a file: that it is of this checkout is the caller's part.
- Neither file may lie in the output folder or its partial and previous siblings, which the export removes: it is refused there.
- `release` only, since the libraries of the player are release ones; there is no Android build, so no `--preset`.

A package of the editor makes the same APK with no script (`ExportAndroid` of `src/Widgets/Export/`, "The APK"); `tests/android_bundle_cases.json` holds both to the same bundle index and stamp. ctest `BagiEditorExportSmoke` runs it in the editor's package over a made-up player and reads the APK back with `tests/apk_verifier.py`; that a phone takes it is checked by hand.

The editor also runs the APK on a connected device or emulator by itself, with `adb` alone (`src/Widgets/Export/Device/CLAUDE.md`).

## The warning about touch

A phone gives a project its screen and nothing else, so the export warns, on one `warning:` line with their names, of actions and axes no finger can give (`touch_controls.py`, over the staged copy; cases `tests/touch_cases.json`, which `ExportTouch` of the editor follows too). It never stops the export. In the map in force an action has a touch form with a `mouse="left"` row (a finger is the left mouse button) or a `UITouchButtonComponent` that holds it; an axis that is not of the mouse, with a `UITouchStickComponent` that feeds it; an axis of the mouse, with a `UITouchLookComponent` anywhere, which feeds them all.

- **What a script polls** (`input:down`, `input:axis` with the name written in the call) and has no touch form is warned of whatever else is on screen: a `UIInputClicker` sends the action's event and holds nothing.
- **The project's own `config/InputActions.xml`**: its other actions and axes without a touch form are warned of only when no scene, node file or screen has anything that takes a press (`PRESS_COMPONENTS`, `PRESS_ELEMENTS`, `interactive`), since a button can send an action's event.
- **Not seen:** a name built at run time, `input` under another name, an `ActionEvent` handler for an action of the engine's map, a script that reads the pointer itself, and whether the things to press lead anywhere. A control that is disabled, hidden, kept off a phone by `showOn` or in a file nothing loads still counts.

## The signing key

One key per person signs the APKs of all their projects (`android_signing.py`). A phone installs an update only over an app signed with the same key, so **losing the folder ends the updates** of every app signed with it: the person has to uninstall, losing the app's data, and install again. Nothing can make the key a second time.

It lies outside every project, so no repository or package takes it along: `BagiEngine/android-signing` of the person's data (`~/Library/Application Support/`, `%APPDATA%\`, else `~/.local/share/`), or the folder `BAGI_ANDROID_KEY_DIR` names. A folder inside the project, or inside a folder the export removes (the output folder and its partial and previous siblings), is refused; the second holds for every `export.py build`, whatever it makes, and for every export the editor makes by itself.

| File | What |
|------|------|
| `key.pk8` | the RSA private key, PKCS#8 DER, unencrypted, readable by its owner alone |
| `cert.pem` | its self-signed certificate |

- **Why two plain files and no password:** `apksigner` takes them as they are (`--key`, `--cert`), and the export reads them with a standard library. A password file beside a keystore would protect nothing more.
- **Made by the export's own code** (`rsa_key.py`: an RSA pair and a certificate it signs itself), so a machine with no JDK has a key too. A key the JDK made has the same two files and is read and kept. Both files appear together or not at all.
- An existing key is never replaced. One file without the other is refused, not completed.
- **The editor finds, makes, reads and signs with the same files** (`ExportSigningKey` of `src/Widgets/Export/`, on macOS alone: the Security framework, and the key never enters the keychain), so a change of the folder or of a file's form is made on both sides.
- A signature is checked with the public key before it is returned: a damaged key file is an error here, not an APK a phone refuses.
- No line and no error text holds bytes of the key.

## An APK written by the export's own code

`apk_file.py` writes, aligns and signs an APK with no `zipalign` or `apksigner`, for a machine with no SDK and no JDK.

- **Stored and aligned:** the system maps the libraries (`extractNativeLibs` is false) and the resource table straight from the file, on pages that may be 16 KB, so neither is deflated and each starts where the mapping can.
- **Signature Scheme v2 alone:** the player's minimum is API 26 and every phone from API 24 on checks v2. v1 is for older phones; v3 adds the rotation of keys, which one key per person for good does without.
- There is no zip64: what would need it is refused.
- **The manifest** of a ready player is rewritten by `android_manifest.py`, with no `aapt2`; the resource table keeps the player's package name, as `aapt2 --rename-manifest-package` leaves it.
- **Its C++ twin** (`ExportAndroidManifest` of `src/Widgets/Export/`, for the editor's export) makes the same bytes: `tests/android_manifest_cases.json` holds both, so a change of the rewrite changes the hashes there.
- **The writer's C++ twin** (`ExportApkFile` of the same folder) differs in who deflates: its own zlib of the Mac, so the compressed bytes may not match Python's, and on any other system it stores every entry. `tests/android_apk_cases.json` (stored entries, a stand-in signature) holds both to the same bytes.
