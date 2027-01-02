# The editor as one download

You can give the editor to a friend as one zip file, for a Mac or for a Windows PC. The friend needs no build and no Python. They make an app on their own computer and ask an agent to help.

The first part of this page is for you, who build the zip. The rest is for the person who gets it, so you can send them the page.

| Package | It runs on |
|---------|------------|
| Mac | a Mac with Apple silicon (M1 or newer) and macOS 26 or newer; an Intel Mac with macOS 26 takes a zip of its own, which you build ([On a Mac](#on-a-mac)) |
| Windows | a 64-bit (x64) PC with Windows 10 version 1809 or newer |

**The Windows package has not been built or run on Windows yet.** What this page says about Windows comes from the code, so a step there may go differently. Say so when you send the zip.

## Which editor app is this

Two apps carry the editor. This page is about the first one. Look at the **File** menu, under the menu button at the top left, to tell them apart.

| | The plain editor (this page) | The editor app of the demo |
|---|---|---|
| Built with | `--target BagiPlayer`, step 1 | `--target BagiDemo --app --chat`, on a Mac only |
| Download, for a Mac and an approved account of the site | [the editor's page](https://engine.bagiz.dev/editor-macos/) | [the demo's page](https://engine.bagiz.dev/demo-macos/) |
| **File** menu | **New app...**, **Open project...** and **Quit** | **Get the editor to make an app...** and **Quit** |
| Projects | makes and opens projects, which stay outside the app | has none: no template to start from, nothing to open |
| What you save | into your project | into this app's own folder, for this version of the app only |

**Get the editor to make an app...** opens the download page of the plain editor. The demo that runs in a browser has this item too.

Both apps are named `BagiEngine.app`, so if you move one into **Applications** over the other, it replaces it.

The demo's editor app is a showcase: you change the demo's content and ask the agent for changes, and you do not make an app in it. A save goes to `~/Library/Application Support/BagiEngine/BagiDemo Editor/no-project/<engine version>/`. Only that version of the app reads the folder. After an update the old changes are out of sight and the content starts again from what the new app ships; the old folder stays on disk, so you can still copy a file out of it.

An app of your own is made in the plain editor, which the rest of this page is about. The agent of the demo's editor app knows this and says so when you ask it for an app.

An app with C++ sources of its own can give its editor app another name and bundle id, so that it lies in **Applications** beside the engine's. Its repository says so in `macos/editor.json`:

<!-- illustration: the file of an app's repository, which the engine's content does not hold -->
```json
{"name": "My Editor", "bundleId": "com.example.myeditor"}
```

Both keys are needed. The app and its zip then take that name in the place of `BagiEngine` in what follows.

## 1. Make the package

A ready Mac zip of the plain editor is on [its page](https://engine.bagiz.dev/editor-macos/). Make one yourself only when you want your own build, or a Windows one.

Each zip is made on the system it is for: the Mac one on a Mac, the Windows one on a Windows PC. Make both from the same release tag or commit, so they carry the same version.

You need what the [README](../../README.md) says a build needs on your system. The package also compiles the engine's shaders, so the Vulkan SDK with `slangc` has to be on your machine.

### On a Mac

Run this from the folder of the engine:

<!-- command -->
```bash
python3 tools/export/export.py build --project . --target BagiPlayer --config release --app
```

The first run is a full build in a folder of its own, so it takes a while. The last line starts with `== export ok:`. The folder it names, `dist/BagiPlayer-app`, holds:

| File | What it is |
|------|------------|
| `BagiEngine.app` | the editor, with the engine's content inside |
| `BagiEngine-<version>-macos-arm64.zip` | the same app, ready to send |
| `bagi-package.txt` | a marker for the next export, which replaces the folder |

That app is for Apple silicon. For an Intel Mac add `--arch x86_64`:

<!-- command -->
```bash
python3 tools/export/export.py build --project . --target BagiPlayer --config release --app --arch x86_64
```

It builds everything again, in another folder of its own, and the zip's name ends `-macos-x86_64.zip`. The new export replaces `dist/BagiPlayer-app`, so copy the first zip out before you run it. An Intel Mac needs this command: it cannot make the Apple silicon app. On a Mac with Apple silicon the export runs the Intel program on the way, so macOS needs Rosetta. Do not give an Intel zip the address of an Apple silicon release ([below](#tell-the-program-where-new-versions-are)): it would offer the wrong app.

This editor makes no Android app until you put a ready player into it: one file that holds the program for the phone. Making that file needs [Android Studio](https://developer.android.com/studio) with the NDK, which you add in its SDK Manager, and it takes a while. Run both commands from the same commit, with the version from the name of the first one's file in the place of `<version>`:

<!-- command -->
```bash
python3 tools/export/export.py android-player
python3 tools/export/export.py build --project . --target BagiPlayer --config release --app --android-player dist/BagiAndroidPlayer-<version>.zip
```

The player makes the zip about 12 MB larger. Your friend needs no Android Studio and no Java to use it ([An Android app of your project](#an-android-app-of-your-project)).

### On Windows

Besides Git and Python, a Windows PC needs the Visual Studio Build Tools with the C++ workload, CMake, Ninja, LLVM and the Vulkan SDK. The command is the same, from the folder of the engine:

<!-- illustration: not run on Windows yet -->
```powershell
python tools\export\export.py build --project . --target BagiPlayer --config release --app
```

The folder `dist\BagiPlayer-app` then holds:

| File | What it is |
|------|------------|
| `BagiEngine\` | the editor: `BagiEngine.exe` and the engine's content beside it |
| `BagiEngine-<version>-windows-x64.zip` | the same folder, ready to send |
| `bagi-package.txt` | a marker for the next export, which replaces the folder |

The program carries the C runtime and SDL inside, so your friend installs no extra runtime. The export stops with a message when the program would need one.

Send the zip. Where you put it is up to you.

### Tell the program where new versions are

The program can look for a newer release when it starts. Give the package the address of a small file that you will publish. The address starts with `https://`:

<!-- command -->
```bash
python3 tools/export/export.py build --project . --target BagiPlayer --config release --app --release-url https://example.com/bagiengine/latest.json
```

The file at that address is one line of JSON:

<!-- illustration: a file you publish yourself -->
```json
{"version": "1.2.0", "url": "https://example.com/bagiengine/download", "build": 3502}
```

`version` has three numbers. `url` starts with `https://` and is the page you want people to open. `build` is optional: it is the number of the new package, so that you can publish a newer build of the same version. It stands in `content/platform/config/ReleaseConfig.xml` of that package (on a Mac inside `BagiEngine.app/Contents/Resources/`, where it is also the app's `CFBundleVersion`). The number counts the commits of the engine, plus those of your app when it has a git repository of its own. So commit a change of your app before you make the package, or the number does not move.

When the file has a `build`, the program compares it with its own and offers only a higher one, whatever the version says. Without it `version` decides: it must be higher than the version the app shows, which is its own when the app keeps a changelog and the engine's when it does not. So a file with `version` and `url` alone works too.

For a newer release the program shows the menu **Update available** under the menu button, which gets a dot, and a short notice. Without an address it looks for nothing. The editor apps you download from the site already ask the site when they start.

One file serves both packages: give both the same address, and let the page at `url` offer both zips.

## 2. Install it

**On a Mac**, unzip the file (a double click does it) and move `BagiEngine.app` to **Applications**.

**On Windows**, right click the zip, open **Properties**, tick **Unblock** if the box is there, and press **OK**. Then right click the zip again and choose **Extract All...**. The `BagiEngine` folder can lie anywhere in your own folders. It has no installer.

## 3. Open it the first time

The package has no signature of Apple or Microsoft, so the system warns about a downloaded copy. Open it only when the zip comes from a person you trust.

A Mac zip from [the editor's page](https://engine.bagiz.dev/editor-macos/) is signed with the engine's own certificate, which Apple does not know. A zip built on a Mac without that certificate is signed without a name, and the export says so. Both open in the same way.

### On a Mac

macOS refuses to open the app. Do this once:

1. Double click the app. macOS says it cannot check it. Close that message.
2. Open **System Settings**, then **Privacy & Security**.
3. Scroll down to the message about `BagiEngine` and press **Open Anyway**.

Or remove the mark that the download put on the app, in Terminal:

<!-- illustration: only a downloaded file carries the mark; the writer ran the command on an unzipped copy that had none -->
```bash
xattr -dr com.apple.quarantine /Applications/BagiEngine.app
```

### On Windows

Double click `BagiEngine.exe` in the `BagiEngine` folder. SmartScreen may say that Windows protected your PC. Press **More info**, then **Run anyway**. When you unblocked the zip in step 2, the message should not come.

The editor draws with Vulkan, which your graphics driver brings. On a PC whose driver has none, it draws 2D and the UI only.

## 4. Make a project

In the plain editor, a project is an ordinary folder with your app in it. It lies outside the app, and outside the `BagiEngine` folder on Windows. The demo's editor app has no **New app...** and no **Open project...**: see "Which editor app is this".

- **File**, then **New app...**: choose a template, a name and a folder, then press **Create**. With **Open after creating** ticked, the editor opens the new project in a new window.
- **File**, then **Open project...**: pick a project in the dialog, or press **Open folder...** and choose a folder that has a `project.xml`. A folder that cannot be opened says why, and nothing in it changes. The editor shows the same dialog when it starts with no project.
- The **scene button** beside the menu button, which says the name of the open scene: its list has the scenes of the project, marks the one that is open and the one the app starts with, and has a button per row that opens a scene and one that deletes it. To make a scene, type a name and press **Create**: the editor opens the empty scene and writes it into `config/SceneConfig.xml` of the project at once, so it is there when you start the app again. To start the scene from a node file, type its name, such as `nodes/Hud`, in **Template** first: the new scene begins with an instance of that file, and a file that cannot be used is named under the field and nothing is made. An app written in C++ shows it only where its code switches to that name. When the scene you are leaving has unsaved changes, the editor asks: **Save** writes it first, **Discard** takes it back to what its file says, **Cancel** stays. Scenes are switched, made and deleted only while the app is not playing.

- In the scene's hierarchy (the **Scene** tab), right-click a node and choose **New Node File...**: see [Make a prefab from what you built](prefab.md#make-a-prefab-from-what-you-built).

macOS asks once whether the app may use your **Documents** folder. Say yes, or keep your projects somewhere else. On Windows, **Controlled folder access**, when it is on, may stop the editor from writing into **Documents**: keep your projects somewhere else then.

The editor itself is described in [The editor](editor.md). Its **Play** button runs your app.

### A project from another computer

The dialog of **Open project...** has two lists. **On this computer** holds the projects in the `Bagi` folder of your documents and those this editor opened before. **In artifacts** holds the projects sent to your artifacts, one row per project, the one sent last.

Press the folder button of a row in **In artifacts**. The editor downloads the project into a new folder `Bagi/<name>` of your documents and opens it. It asks no question about the folder and writes over nothing. A version that is already here opens with no download. A project made with a newer engine is refused: update the editor first. The download button beside it only downloads.

The list comes from the program `bagi-ci`, which the editor does not carry. Install it on that computer and sign it in with `bagi-ci token` and `bagi-ci drive login`. Without it the dialog says so, and **On this computer** still works.

### Send a project to your artifacts

Open the project, then choose **File**, then **Send project to artifacts...**. Write a note if you like, and press **Send**. The dialog shows the packing and the sending, and then the number this version got in your artifacts. The saved files are sent: when a file is not saved, the dialog names it, so save first. You can close the dialog while the send runs, but quitting the editor ends it. **Cancel send** stops it. A send needs `bagi-ci`, as the list does.

These do not travel: the `dist/` folder with your exports, `.env` files and `.claude/settings.local.json`. The token of an agent belongs to the editor, not to the project. The key that signs your APK lies outside the project too, so a second computer signs with a key of its own. A phone then refuses the new version, unless you copy the key's folder to that computer first: see **Keep your key** in [An Android app of your project](#an-android-app-of-your-project).

### When both computers have the project

The editor remembers which version a folder came from and what its files were then. The dialog of **Open project...** says where each project stands:

| Mark under On this computer | Meaning | What you can do |
|---|---|---|
| `same as in artifacts` | nothing changed | nothing |
| `newer in artifacts` | another computer sent a later version | **Get the newer one** downloads it into a new folder, or send yours |
| `changed here` | you edited the project | send it |
| `changed here and in artifacts` | both changed | download the other one beside yours, or send yours, which makes it the latest |

A row under **In artifacts** says whether that version is on this computer, or is newer than yours. A project with no mark cannot be compared, for example one that was never sent. Nothing is merged, and nothing is sent or downloaded until you press a button. A download never writes over a folder. To carry both sets of changes into one project, copy them by hand.

## 5. Connect an agent

The agent is Claude Code on your own computer. Install it and sign in once, by running `claude` in Terminal. It uses your subscription. On Windows, the native installer of Claude Code gives `claude.exe`; the `claude.cmd` of an npm install works too.

In the editor, the column on the right is for your agent's chats. Press **New chat...** in it (or **+** in the toolbar) and pick **Claude**: the chat opens in that column, with a token of its own for the editor's server. With the MCP server off the window offers **Start MCP and begin**; press it, and Claude starts knowing that it runs inside the editor. Type what you want, for example "add a button that counts how many times I press it". What a chat does, and how to take back what the agent did, is in [Chats](editor.md#chats).

If you prefer the agent in your own terminal, press **Start MCP** and then **Copy setup** in the MCP panel and paste the three lines (two `export` lines and the `claude mcp add` line) into the terminal. In a terminal opened in the folder of a new project the two `export` lines are enough. They hold a secret token, so paste them nowhere else. That token stops working when you quit the editor or press **Stop MCP**. For a setup that works again after a new start, write the lines by hand with the token of the file `mcp-token` in the editor's folder.

The editor looks for `claude` on the `PATH` and in the usual install folders; a program it does not find is greyed out in the list of the **New chat** button.

## 6. Make an app of your project (Mac)

The Mac editor turns your project into an app that runs by itself. It needs no compiler and no Python, and the person you give the app to needs no editor.

1. Open your project and save your work: the export reads the saved files.
2. Open **Build**, then **Export**.
3. Press **Export**. The window shows each step, and the last line starts with `== export ok:`.
4. Press **Run** to try the app, or **Open folder** to find it.

The folder is `dist/<Name>-app` inside your project, unless you named another one in the window. `<Name>` comes from the name in `project.xml`, without the signs a file name cannot hold. It holds:

| File | What it is |
|------|------------|
| `<Name>.app` | your app: it starts on the start scene of the project |
| `<Name>-macos-arm64.zip` | the same app, ready to send. From an editor built for Intel the name ends `-macos-x86_64.zip`, and the app is for an Intel Mac; a Mac with Apple silicon runs it only with Rosetta |
| `bagi-package.txt` | a marker for the next export, which replaces the folder |

The app gets the icon `macos/AppIcon.icns` of your project, when there is one. The app only plays your project: **Ctrl+Shift+E** does not open the editor in it, and **Ctrl+Shift+P** opens no profiler in it.

The app has no certificate. It opens on your Mac as it is, but a person who downloads it goes through step 3 once, with the name of your app in the place of `BagiEngine`.

The Windows editor has no **Export**, so it cannot make an app of your project.

To make several packages in one go, tick each of them at **Targets** and press **Export** once. They are made one after another: one that fails does not stop the others, and the window lists the result of each, with its own **Open folder** and **Run**. With an output folder of your own each package goes into a folder of its own inside it (`desktop`, `web`, `android`).

### Send the packages to your artifacts

On a computer where the program `bagi-ci` is installed and signed in, the window also has the box **Upload to artifacts**. It is off until you tick it, and your choice is kept on this computer.

1. Tick **Upload to artifacts** and press **Export**.
2. After the packages are made, the editor sends those that succeeded. The status says **Uploading to artifacts...**, and **Cancel** stops the send.
3. Press **Open artifacts page** to see your artifacts in the browser.

A package that could not be sent stays in its folder, and the window says why it was not sent.

To send a package you made before, press the button **Upload to artifacts** next to **Export**: it sends every package of the last export. In the list of several results each row has a button that sends that one alone.

When you saved your project after the package was made, the editor does not send it and says so. Press **Export** again, or press **Upload anyway** to send the package as it is.

### A web page of your project

The same window makes a page that runs in a browser, with no compiler and no Python either:

1. At **Targets**, tick **Web** and untick **Mac app**.
2. Press **Export**. The last line starts with `== export ok:`.
3. Press **Run**. The editor serves the page to your Mac only and opens your browser; **Stop** ends it.

The folder is `dist/<Name>-web-release` inside your project. Give a friend the file `<Name>-web.zip` of it: a host that takes a web game as a zip takes it as it is. What the folder holds, what a host has to do, and the file `app.json` for the name, colours and icon of the page are in [A page of a project folder](web-build.md#10-a-page-of-a-project-folder).

A project with shaders of its own cannot be made into a page here, since the editor has no shader tools.

### An Android app of your project

The same window makes an APK, the file an Android phone installs. It needs no Android Studio, no Java and no compiler. **Only the phone that the Android SDK imitates was tried**, not a real one.

1. At **Targets**, tick **Android** and untick **Mac app**.
2. Press **Export**. The last line starts with `== export ok:`.
3. Press **Open folder**.

The folder is `dist/<Name>-android-release` inside your project. It holds `<Name>.apk` and a marker for the next export. When the **Targets** row has no **Android**, your editor carries no player for the phone ([step 1](#on-a-mac)).

**Put it on a phone.** Copy the `.apk` file to the phone, for example over a cable or through your cloud drive, and tap it there. The first time, the phone asks you to allow installs from the app you opened it with: allow it, then tap the file again and press **Install**.

**Run it from the editor.** With a phone plugged in (USB debugging on), or an emulator running, the section **Device** of the same window can install the APK, start it and measure its frames. All it needs of your computer is Android's [platform-tools](https://developer.android.com/tools/releases/platform-tools), which hold `adb`. **So far it was tried with an emulator only**, not with a real phone.

1. Export the APK, as above.
2. Press **Refresh** when your phone is not in the list. A phone that is `unauthorized` asks on its screen whether to allow USB debugging.
3. Press the button with the arrow in the row of the phone.

The editor shows the frame time, the GPU time when the phone gives one, the numbers of errors and warnings in the app's log, and **Open screenshot** shows the screen. It installs over the app that is there and never uninstalls it, so what the app saved stays. An emulator's numbers are marked: they say nothing of a phone.

**Keep your key.** The first export makes a key of your own and signs the app with it, and every later export of any of your projects uses the same one. A phone takes a new version only when it is signed with the same key. So keep a copy of the key's folder, `~/Library/Application Support/BagiEngine/android-signing`. Nothing can make the same key again. Without it, people have to remove your app, with what it saved, before they can install a new version.

**Give it something to press.** A phone has no keys and no gamepad. When your project reads input that a finger cannot give, such as a script that moves with the arrow keys, the export prints a line that starts with `warning:` and names it. It makes the app all the same, but that part of it does nothing on a phone. A stick or a button on the screen that uses the same names gives that input to a finger, and a look area gives the movement of the mouse: see [Touch controls](input-actions.md#touch-controls).

**Name, icon and orientation.** Without settings the app has the name from `project.xml`, the icon of SDL (the library the engine is built on) and a landscape screen. To change this, put a square picture at `android/icon.png` of your project, and a file `android/app.json` with any of these keys:

<!-- illustration: settings of a project, which no content of the engine holds -->
```json
{"package": "com.example.mygame", "label": "My Game", "orientation": "portrait", "versionCode": 2, "versionName": "1.1"}
```

`package` is what a phone knows your app by, so choose it before you give the app to anybody: another package is another app. `orientation` is `landscape`, `portrait` or `all`.

`versionCode` is the number a phone compares: it does not take a lower one than it has. The **Export** button uses 1 when you give none, so raise the number yourself for each version you give away.

The permissions of the app come from [`permissions.json`](../../NEW_APP.md#permissions-and-usage-texts) of your project. Do not list one the app has already, such as the one for vibration: the export refuses it and names it.

A project with shaders of its own cannot be made into an APK here, since the editor has no shader tools. Make it from the sources, as below.

### An Android app from the sources

With the sources of the engine you make the same app by a command, on a Mac or a Windows PC, also for a project with shaders of its own. **Only the Mac was tried.** You need what [step 1](#1-make-the-package) needs, and [Android Studio](https://developer.android.com/studio) with the NDK. Android Studio brings the Android SDK and a JDK.

Run the export from the folder of the engine, with the folder of your project after `--project`. This one makes an app of the sample project (on Windows, type `python` and `\`):

<!-- command -->
```bash
python3 tools/export/export.py build --project tools/player/projects/sample --config release --platform android
```

The first run builds the program for the phone, so it takes a while. The last line starts with `== export ok:`. The folder it names, `dist/<Name>-android-release` inside your project, holds `<Name>.apk` and a marker for the next export. A shader that your project adds goes into the app too.

With a cable you can put it on the phone from the computer: turn on USB debugging on the phone, connect it and run `adb install -r` with the path of the APK. `adb` is in the `platform-tools` folder of the Android SDK. The same command puts a new version over the old one.

The key, the warning about touch and the settings are those of the button. The key lies in `%APPDATA%\BagiEngine\android-signing` on Windows. One thing differs: without `versionCode` the command uses the number of commits of your project, when the project is in git. A phone refuses the button's 1 over such a number, so give `versionCode` yourself when you use both.

### An Android app without Android Studio

A computer with no Android SDK and no JDK can make the app too, out of a ready player: one file that holds the program for the phone. Somebody makes that file once, on a computer set up as above:

<!-- command -->
```bash
python3 tools/export/export.py android-player
```

The last line names the file, `dist/BagiAndroidPlayer-<version>.zip` in the folder of the engine.

The other computer needs the file, the sources of the engine at the same version and commit, and what [step 1](#1-make-the-package) needs: it still builds the program for itself, which checks your project and compiles the shaders. Put the file into `dist` of those sources. Run this from the folder of the engine, with the version in the place of `<version>`:

<!-- command -->
```bash
python3 tools/export/export.py build --project tools/player/projects/sample --config release --platform android --android-player dist/BagiAndroidPlayer-<version>.zip
```

The app lands in the same folder, and what is said above about your key, touch and the settings holds for it too. The key is made on the computer that runs this command, so keep to one computer or copy the key's folder. Put the app on a phone by copying the file, as above, or with `adb`, which Google also gives as a small download of its own, [SDK Platform-Tools](https://developer.android.com/tools/releases/platform-tools). After an update of the engine the old player file is refused, and somebody makes a new one.

## 7. Order art from your GPU machine

The **Generate** panel can order pictures, sounds and 3D models from a PC of yours that runs ComfyUI, with no Python on this computer. A small server on that PC takes the orders: the generation service. You set it up there once, then sign in from the editor.

The service and the editor were tried together on a Mac, with a test generator that draws placeholders. They have not been run on a real PC with a graphics card yet, and the start with Windows has not been run on Windows.

### Set up the PC with the graphics card

The package does not bring the service. The PC needs the sources of the engine and [Python](https://www.python.org/downloads/) 3.10 or newer. Run the commands from the folder of the engine.

First install ComfyUI and its models. This downloads several gigabytes and asks before it starts:

<!-- command -->
```bash
python tools/artgen/artgen_setup.py install
```

Add `--audio` for sounds and `--model` for 3D models ([what they need](../../tools/artgen/comfyui/CLAUDE.md#models)). A 3D model also needs [Blender](https://www.blender.org/download/) on the PC and an NVIDIA card.

Issue a token. It is your password for the service and is shown only once, so copy it somewhere safe:

<!-- command -->
```bash
python tools/artgen/artgen_server.py token issue --name mac
```

Make the service start each time you sign in to Windows:

<!-- command -->
```bash
python tools/artgen/artgen_server.py autostart install
```

It starts at your next sign-in, with no window. To start it now, run this and leave the window open:

<!-- command -->
```bash
python tools/artgen/artgen_server.py serve
```

The service answers only to its own PC. So that your other computer can reach it, put a private network between the two, for example [Tailscale](https://tailscale.com/download) with both computers signed in to one account. Then run this on the PC:

<!-- command -->
```bash
tailscale serve --bg 8791
```

It prints an address that starts with `https://`. That is the server's address.

### Sign in and order

Sign in once. Only you do this; an agent cannot.

1. Open your project, then **Assets**, then **Generate Art**.
2. Type the server's address into **Server**. It starts with `https://`, and may have a port. `http://` works only for a server on this computer.
3. Copy your token, then press **Paste token**. The token is never shown. It stays in a file of the editor's own folder that only you can read, not in your project.

Then pick a preset, type what you want into the subject field and press **Generate**. The panel shows your place in the queue and the progress, and **Cancel** stops the order. While the PC is off, your order waits. Pick the variant you like and accept it: it becomes a file of your project, in `assets/artgen`. You can close the editor while you wait: it finds the order again when you open the project.

A 3D model can also be made from a picture, such as one you accepted. Pick the preset `model`, type the picture's path into **File** (an accepted sprite lies in `assets/artgen`), and press **Use file**.

**Sign out** forgets the token. An agent you connected (step 5) can order, follow, cancel and accept for you once you have signed in: ask it, for example, "make me a sprite of a red apple".

### What has arrived

**Assets**, then **Art Inbox**, lists the art that is in your project's `artgen/out` folder, whoever ordered it: your orders that finished while the editor was closed, those another computer made with your token, and an archive of records you unzipped there. Pick an order to see its pictures, hear its sounds or turn its models, then choose, reject or **Accept** one into the project. An order made for another project says so, and is taken from the server only when you press **Get files**. For an order of your server the choice travels both ways: what you choose or reject here is sent to the server, also after you were offline, and what was marked there, on a web page for instance, shows here after **Refresh**. A connected agent can do the same.

**Assets**, then **Art Sources**, shows where art can be made: this computer, your GPU machine, the CI and Gemini. Each row says whether the source is ready, what it makes (pictures, sounds, models) and how long its queue is; a dash means the editor does not know. **Use** makes this computer or your GPU machine the default, which is kept on this computer and not in your project. The CI is ordered on its own page, not from the editor. A connected agent can do the same.

## Update it

When the program knows a newer release, the menu button gets a dot and holds the menu **Update available**. Your projects are not inside the package, so they stay. (The demo's editor app has no projects: what you saved in it does not follow to a new version, as the table at the top says.)

### Let the Mac app replace itself

A Mac app downloaded from the site can do the update. It needs an account that the site has approved, and the app in a folder you can write to, such as **Applications**. Move it there with Finder: macOS runs an app that was never moved from a temporary place, where it cannot be replaced.

1. Save your work, and close other windows of the app.
2. Choose **Update available** > **Sign in to update**. Your browser opens: sign in, then go back to the app. The app keeps the sign-in, and asks again when the site no longer takes it.
3. Choose **Update available** > **Update and restart**. The app downloads the new version, checks it, quits, puts it in the place of the old one and starts again, with your project open.

**Cancel** in the same menu stops a step. If something is not saved, the app says so and does not quit: save, then choose **Update and restart** again. A failed update leaves the old app as it was.

### Replace it by hand

**Open the download page**, in the same menu, opens the page in your browser. It is the only way on Windows, for a program that asks a release file of your own, and for a Mac app that has no certificate or was downloaded before the app could update itself.

**On a Mac**, unzip the new version and put it in **Applications** over the old one. **On Windows**, delete the old `BagiEngine` folder and extract the new zip, so that no file of the old version stays behind.

A Mac app downloaded before the engine had its own certificate may ask for the app's permissions again, such as the one for your **Documents** folder.

A newer version may bring an older project up to date when it opens it, and keeps the old files in the project's `.bagi-backup` folder. An older one refuses a project whose files are in a newer format than it knows.

## What the package cannot do

- It runs on the systems in the table at the top only. There is no package for Linux or for Windows on ARM.
- The downloads on the site are for Apple silicon only. An Intel Mac takes a zip built with `--arch x86_64` ([On a Mac](#on-a-mac)). Only some Intel Macs run macOS 26, and the graphics on a real Intel Mac are not confirmed.
- A shader that your project adds is not compiled: the package has no shader tools.
- The package makes no Windows app of your project: the Mac editor makes a Mac app, a web page and an Android app (step 6). A Windows app takes a Windows PC with the sources and tools of the engine ([On Windows](#on-windows)). From the folder of the engine, `python tools\export\export.py build --project <your project folder> --config release --app --play` makes `<Name>-windows-x64.zip` in `dist\<Name>-app` inside your project, with `windows\AppIcon.ico` of your project as the icon, when there is one. The friend who gets it extracts the zip and double clicks `<Name>.exe`. It has no signature, so when SmartScreen says that Windows protected their PC, they press **More info**, then **Run anyway**.
- The Windows package makes no Android app of your project: that takes the sources of the engine ([step 6](#an-android-app-from-the-sources)).
- The **Generate** panel orders only from your own GPU machine, through its service ([step 7](#7-order-art-from-your-gpu-machine)). A generator on this computer and the paid ones need Python and the sources of the engine.
- The Windows editor and the demo's editor app have no **Export**, and their **Build** menu says why.
- It has no signature of Apple or Microsoft, hence step 3.
- The program holds the folder paths of the machine that built it, so your user name on that machine travels with the zip.

When something goes wrong after a double click, the log is `engine.log`. It lies in `~/Library/Application Support/BagiEngine/Player/` on a Mac and in `%APPDATA%\BagiEngine\Player\` on Windows. The demo's editor app has its own folder, `BagiDemo Editor` in the place of `Player`.

## What you did

You made a zip of the editor, opened it on another computer, made a project outside the package and connected an agent to it. On a Mac, you turned the project into an app.
