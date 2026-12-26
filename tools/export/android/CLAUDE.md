# tools/export/android

The APK of a project folder of data. What the project says about it: the docstring of `android_project.py`.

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
