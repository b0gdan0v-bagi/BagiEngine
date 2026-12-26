# tools/export/android

The APK of a project folder of data. What the project says about it: the docstring of `android_project.py`.

## The command

```bash
export.py build --project <project folder> --config debug|release --platform android [--preset <p>] [--out <dir>]
```

On macOS or Windows with the Android SDK, its NDK, a JDK and the Vulkan SDK (the shader cook). The output, `<project>/dist/<Name>-android-<config>`, holds `<Name>.apk` and the marker, whose first line is that file's name; `run` refuses it and says how it reaches a phone. An app of a CMake project is not taken: `tools/mobile/apk_target.py`.

What the settings, the key folder or a missing tool can refuse is refused before any build. Then:

1. **configure:** the release player of the host cooks and checks a staged copy of the project, as for its web page (`../web/CLAUDE.md`), and `android-<config>` is configured in `<engine>/build/export/android-<config>-player`, tests off, apart from an app's own APK builds.
2. **build:** `BagiPlayer`.
3. **package:** `build_apk` of `tools/mobile/android_apk.py` over the description of that build, with the staged copy as the app root and a cook composed of two layers: the engine's shaders (those of every layer when a source of the project replaces one of the engine's) and the project's own. Signed with the person's key, the NDK's notices checked; only the APK goes into the output.

- Both configurations strip the libraries. `debug` is also debuggable and signed with the same key, so the two install over each other.
- The phone's settings are the engine's `mobile/config/` alone: the staged copy takes no `mobile/` folder of the project.

## The signing key

One key per person signs the APKs of all their projects (`android_signing.py`). A phone installs an update only over an app signed with the same key, so **losing the folder ends the updates** of every app signed with it: the person has to uninstall, losing the app's data, and install again. Nothing can make the key a second time.

It lies outside every project, so no repository or package takes it along: `BagiEngine/android-signing` of the person's data (`~/Library/Application Support/`, `%APPDATA%\`, else `~/.local/share/`), or the folder `BAGI_ANDROID_KEY_DIR` names.

| File | What |
|------|------|
| `key.pk8` | the RSA private key, PKCS#8 DER, unencrypted, readable by its owner alone |
| `cert.pem` | its self-signed certificate |

- **Why two plain files and no password:** `apksigner` takes them as they are (`--key`, `--cert`), and a signer without a JDK can read them with a standard library. A password file beside a keystore would protect nothing more.
- The JDK makes it once: `keytool` into a keystore in a temp folder, `ExportKey.java` out of it. Both files appear together or not at all.
- An existing key is never replaced. One file without the other is refused, not completed.
- No line and no error text holds bytes of the key or the password of the temporary keystore.
