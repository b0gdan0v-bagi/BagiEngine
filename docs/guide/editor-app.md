# The editor as a Mac app

You can give the editor to a friend as one zip file. The friend needs no build, no Python and no Vulkan. They make a game on their own Mac and ask an agent to help.

The first part of this page is for you, who build the zip. The rest is for the person who gets it, so you can send them the page.

The app is for a Mac with Apple silicon (M1 or newer) and macOS 26 or newer.

## 1. Make the package

You need what the [README](../../README.md) says a build needs. The package also compiles the engine's shaders, so the Vulkan SDK with `slangc` has to be on your machine. Run this from the folder of the engine:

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

Send the zip. Where you put it is up to you.

### Tell the app where new versions are

The app can look for a newer release when it starts. Give the package the address of a small file that you will publish. The address starts with `https://`:

<!-- command -->
```bash
python3 tools/export/export.py build --project . --target BagiPlayer --config release --app --release-url https://example.com/bagiengine/latest.json
```

The file at that address is one line of JSON:

<!-- illustration: a file you publish yourself; the engine has no server of releases -->
```json
{"version": "1.2.0", "url": "https://example.com/bagiengine/download"}
```

`version` has three numbers. `url` starts with `https://` and is the page you want people to open. When the version is higher than the app's own, the app shows the menu **Update available** and a short notice. Without an address the app looks for nothing.

## 2. Install the app

Unzip the file (a double click does it) and move `BagiEngine.app` to **Applications**.

## 3. Open it the first time

The app has no Apple signature, so macOS refuses to open a downloaded copy. Do this once:

1. Double click the app. macOS says it cannot check it. Close that message.
2. Open **System Settings**, then **Privacy & Security**.
3. Scroll down to the message about `BagiEngine` and press **Open Anyway**.

Or remove the mark that the download put on the app, in Terminal:

<!-- illustration: only a downloaded file carries the mark; the writer ran the command on an unzipped copy that had none -->
```bash
xattr -dr com.apple.quarantine /Applications/BagiEngine.app
```

Do this only with a zip from a person you trust.

## 4. Make a project

A project is an ordinary folder with your game in it. It lies outside the app.

- **File**, then **New game...**: choose a template, a name and a folder, then press **Create**. With **Open after creating** ticked, the editor opens the new project in a new window.
- **File**, then **Open project...**: choose a folder that has a `project.xml`. A folder that cannot be opened says why, and nothing in it changes.

macOS asks once whether the app may use your **Documents** folder. Say yes, or keep your projects somewhere else.

The editor itself is described in [The editor](editor.md). Its **Play** button runs your game.

## 5. Connect an agent

The agent is Claude Code on your own machine. Install it and sign in once, by running `claude` in Terminal. It uses your subscription.

In the editor, open **View**, then **Agent Chat**, and press **Start the agent**. Type what you want, for example "add a button that counts how many times I press it". What the agent can do, and how to take it back, is in [The Chat panel](editor.md#the-chat-panel).

If you prefer the agent in your own terminal, press **Copy setup line** in the same panel and paste the line into Terminal. The line holds a secret token, so paste it nowhere else.

The app looks for `claude` in the usual install folders. If yours is somewhere else, name it in a file `agent.json` in `~/Library/Application Support/BagiEngine/Editor/`:

<!-- illustration: a file you write yourself; the path is the one of your own install -->
```json
{"command": "/Users/you/tools/claude"}
```

## Update the app

Unzip the new version and put it in **Applications** over the old one. Your projects are not inside the app, so they stay. A newer app may bring an older project up to date when it opens it, and keeps the old files in the project's `.bagi-backup` folder. An older app refuses a project whose files are in a newer format than it knows.

## What the app cannot do

- It runs on Apple silicon with macOS 26 or newer only.
- A shader that your project adds is not compiled: the app has no shader tools.
- It cannot export your game. That needs a build of the engine.
- The panels that need Python (Export, Generate Art) are not there.
- It has no Apple signature, hence step 3.
- The program holds the folder paths of the machine that built it, so your user name on that machine travels with the zip.

When something goes wrong after a start from Finder, the log is `~/Library/Application Support/BagiEngine/Player/engine.log`.

## What you did

You made a zip of the editor, opened it on a Mac, made a project outside the app and connected an agent to it.
