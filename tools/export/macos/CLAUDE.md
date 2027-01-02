# tools/export/macos

What the macOS apps of `tools/export` need beyond `package_app.py`: signing, the ids of the site's pages and the publish of a zip. The layout of the apps is in `tools/export/CLAUDE.md` ("The macOS app", "An app's macOS app"). The folder also holds `AppIcon.icns` (the default icon) and `config/`, the platform layer of the editor's app.

## The processor

An app is built for one processor, `--arch` (`ARCHITECTURES` of `package_app.py`): `arm64` for Apple silicon, `x86_64` for Intel. There is no universal binary; each has a build folder of its own, since a CMake cache holds one.

- The cook runs the program that was built. On Apple silicon an `x86_64` app is cooked under Rosetta, which must be installed; an Intel Mac cannot cook an `arm64` one, so it makes `x86_64` only.
- `MINIMUM_SYSTEM` holds for both (floating `std::from_chars`), and only some Intel Macs run that macOS.
- Never give an `x86_64` build the `--release-url` of an `arm64` page: its self-update would offer the `arm64` app.

## Versions in `Info.plist`

- `CFBundleShortVersionString`, which people see: the engine version in the editor's app, the app's own `version` of the manifest (`VERSION` of `be_add_app_executable`, default the engine's) in an app's macOS app. An app with a changelog gives both apps its own version and `BagiEngineVersion` the engine's (`tools/changelog/CLAUDE.md`, "An app's changelog").
- `CFBundleVersion` is a count of commits of HEAD (`git rev-list --count`), the rule of the APK's version code (`tools/mobile/apk_target.py`). The site orders a page's apps by it, refuses one that is not a whole number above its newest and names the file after it, so a dotted version is refused (422). Outside a git checkout it is 1.
- An app's own app counts its app's repository.
- The editor's app counts the engine's repository, plus the app's when `app_root` is in a git repository of its own (`editor_build`), so a commit of the app alone moves it. The Windows editor's `ReleaseConfig.xml` takes the same number, since one answer file serves both packages. It must never fall below what was released: the site refuses a lower number and an installed editor compares it, and the builds already released counted the engine's repository alone, which this sum is never below.

## The editor app's name

An app whose editor ships as a download gives it a name and an id in `<app root>/macos/editor.json` (`editor_identity.py`): `{"name": "Field Lab", "bundleId": "com.example.fieldlab"}`. The name is the bundle's, the zip's and `CFBundleName`; without the file the app is `BagiEngine.app`. An app's own app (`--play`) does not read it.

- Both keys are required: a name without an id would share settings and permissions with another app, an id without a name would replace that app in Applications.
- Neither value is cleaned up, only refused (after the configure, before the build): a changed one would no longer replace the installed app.
- The per-user folder does not follow this name but the program that was built (`src/Modules/BECore/FileSystem/CLAUDE.md`), so a renamed app loses no files.
- The menu bar with About, Hide and Quit follows `CFBundleName` (SDL reads it). The window title "BagiEngine Editor", "plain BagiEngine editor" and the agent hints stay: they name the engine's editor, not the app.

## Signing

A macOS app is signed with the certificate "BagiEngine Mac" of the keychain, or the one `BAGIENGINE_MAC_IDENTITY` names (`-`: ad hoc). `export.py` looks for it before the configure (never in a dry run or on Windows) and without it signs ad hoc and says so; `--require-identity`, which the pipelines `macos` and `editor` pass, makes that a failure. `package_app.package()` signs ad hoc unless given `identity=`, so the app smoke tests never use the key.

- macOS keeps an app's permissions over a new build that meets the app's designated requirement, `identifier "<bundle id>" and certificate root = H"<hash>"` (`codesign -d -r-`, printed by an export that signs with a certificate). So every CI Mac has the same certificate, and a new certificate means every installed app is installed again by hand.
- The apps signed ad hoc before never update themselves: the first build with the certificate is installed by hand. No hardened runtime (its library validation needs a Team ID) and nothing is notarised: a downloaded app is opened past Gatekeeper by hand.
- The key is in no repository, worker or commit, and a loop never signs with it. `export.py` takes it from the keychain by itself, so a loop runs it with `BAGIENGINE_MAC_IDENTITY=-`.
- Ad hoc signing needs no developer tools: `/usr/bin/codesign --force --sign -` signs a program and a bundle with `DEVELOPER_DIR=/var/empty` and `CODESIGN_ALLOCATE=/usr/bin/false`, under which the Xcode shims (`/usr/bin/codesign_allocate` is one) fail. A Mac that never had the tools was not tried.
- A made app's executable, copied into another bundle with another `Info.plist` and not signed again, starts (run directly and by `open`), although `codesign --verify` refuses that bundle. Not tried on a downloaded, quarantined app.

## Publish and bundle ids

**Publish:** `app_target.py --publish <page> [--file ZIP]` (no `--file`: `$TODO_PUBLISH_FILE`) uploads a zip that this command made and signed, and neither builds nor signs: the people who try it get the bytes that were tried. Two pipelines of `pipelines.toml` publish an **editor** app (not an app's macOS app), each after the owner's try: `macos` builds the demo's (`--target BagiDemo --app --chat --zip-name`) and publishes it to `demo-macos`; `editor` builds the plain one (`--target BagiPlayer --app --zip-name`, no `--chat`: the program of this section with `content/app/templates/`, where File > New app and Open project work) and publishes it to `editor-macos`. The demo's app has no projects. Each build passes the `--release-url` of its page (`https://<site>/api/v1/apps/<page>/latest`). Before any upload it refuses a file that is no zip of one `<Name>.app` with `Contents/Info.plist` and an executable in `Contents/MacOS/`, then the gate of the APK (`tools/alltests/publish_gate.py`). It goes through the Drive to `site_upload.MACOS_APP`, access `approved` (`tools/web/DEPLOY.md`, "A site page"); exit 0, 1 a refusal (one `error:` line), 2 a bad argument.

**Bundle ids:** an app's macOS app `dev.bagiengine.<target>` ("An app's macOS app"); the editor's app the `bundleId` of its `editor.json` ("The editor app's name"), which wins over the table; without the file `dev.bagiengine.editor`, except a target in `EDITOR_BUNDLE_IDS` of `package_app.py`: `BagiDemo` gets `dev.bagi.demoeditor` (the site's page `demo-macos` expects it), `BagiPlayer` gets `dev.bagi.editor` (page `editor-macos`), so the two apps share no settings or permissions on a Mac. A page's id gets a row there, never a guess from the name.
