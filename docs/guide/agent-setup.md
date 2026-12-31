# Connect your coding agent

The engine has an MCP server. It is a small program that your agent starts, and it gives the agent tools to start an app, change its content, play it and look at it. The agent needs no file of the repository to learn how: the server has a tool named `guide` that tells it what the engine is and which tools to use.

You set this up once. The steps are for Claude Code, opencode and Cursor.

The editor also has a server of its own, which needs no Python: see [Connect to the editor, no Python](#connect-to-the-editor-no-python).

## 1. Make the environment and build the player

The [README](../../README.md) says what a build needs on your machine. Run these from the folder of the engine:

<!-- command -->
```bash
CI/setup_venv.sh
cmake --preset macos-debug
cmake --build --preset macos-debug --target BagiPlayer
```

The first line makes `.venv`, which holds the `mcp` package that the server needs. If it asks for a todo address, press Enter: that is for contributors. On Windows run `CI\setup_venv.bat`, and take the Windows preset that the README names.

`BagiPlayer` is the app that runs a folder of data. With it the agent can make a small app without any C++.

In an app's checkout the engine is the folder `engine/`. Run the three lines inside it, and read every path below as starting there. Your own app stays where you build it: the agent starts it by the path of its program.

## 2. Find the two paths

Your agent starts the server from the folder you work in, not from the engine. So it needs two full paths.

| What | macOS and Linux | Windows |
|------|-----------------|---------|
| The Python of the environment | `<engine>/.venv/bin/python` | `<engine>/.venv/Scripts/python.exe` |
| The server | `<engine>/tools/control/bagi_mcp.py` | the same |

`<engine>` is the full path of the engine's folder. In a JSON file, write Windows paths with `/` too.

Now make a folder for your work, outside the engine, and do the next step there.

## 3. Tell your agent

Do the part for your agent.

### Claude Code

<!-- illustration: not run by the writer, because it changes your own agent's configuration; the form is that of `claude mcp add --help` -->
```bash
claude mcp add bagi -- /path/to/BagiEngine/.venv/bin/python /path/to/BagiEngine/tools/control/bagi_mcp.py
```

Without more, Claude Code knows the server in this folder only. Put `--scope user` before `bagi` to have it in every folder. Inside Claude Code, `/mcp` lists the servers and says whether each one connected.

### opencode

Make the file `opencode.json` in your folder. If you have one already, add only the `bagi` entry under `mcp.servers`. This is the layout of OpenCode 2; OpenCode 1 cannot read it, there the entry goes directly under `mcp`.

<!-- illustration: not run, opencode was not installed on the writer's machine -->
```json
{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "servers": {
      "bagi": {
        "type": "local",
        "command": ["/path/to/BagiEngine/.venv/bin/python", "/path/to/BagiEngine/tools/control/bagi_mcp.py"]
      }
    }
  }
}
```

`opencode mcp list` should show `bagi` as connected.

### Cursor

Make the file `.cursor/mcp.json` in your folder. If you have one already, add only the `bagi` entry under `mcpServers`.

<!-- illustration: not run, Cursor was not installed on the writer's machine -->
```json
{
  "mcpServers": {
    "bagi": {
      "command": "/path/to/BagiEngine/.venv/bin/python",
      "args": ["/path/to/BagiEngine/tools/control/bagi_mcp.py"]
    }
  }
}
```

The MCP settings of Cursor should list `bagi` with its tools.

## 4. Try it

Start your agent in the folder and ask:

<!-- illustration: a request that you type to the agent -->
```text
Use the bagi server. Read its guide, then tell me which apps are built on this machine.
```

The agent calls `guide` and answers with the programs built in the engine's folder, `BagiPlayer` among them. Your agent asks before it uses a tool, as it does for any other tool. If it does not see the tools, check the two paths first: a wrong path is the usual reason.

Then ask for an app:

<!-- illustration: a request that you type to the agent -->
```text
In a new folder hello-app here, make a small app: a button that shows a greeting when I press it and counts how many times I pressed it. Show me a screenshot.
```

What to expect:

1. The agent reads the guide topic about a new project and makes the folder with `project_new`.
2. It writes one file itself, the rules that say what a button does.
3. It starts `BagiPlayer` with no window, in the editor, and adds a text and a button with the tools.
4. It writes a short Luau script that counts the presses and puts it on the screen. A rule can only call a method; what has to remember something is a script.
5. It saves, plays, clicks the button and shows you a picture.

A test of the engine runs these steps as the guide writes them, so the steps work. How well an agent follows them depends on the agent and its model.

To play the result yourself, run the player from the engine's folder with the full path of the app. Without `--play` it opens the editor.

<!-- illustration: the folder is the one your agent made -->
```bash
build/macos-debug/bin/BagiPlayer --project=/path/to/hello-app --play
```

## What the agent can make

With data alone it can make screens, buttons, scene switching, physics, animation and sound. Rules that compute something, like a score or an opponent, can be Luau scripts that the agent writes into the project; a component type, actions or state of your own need C++.

The agent can also work with an app that you started. Start the program with `--control` and ask the agent to connect to it.

## Connect to the editor, no Python

A running editor can serve your agent itself. The agent then works on what you have open: it reads and changes the scene and the content files, writes Luau scripts and attaches them to nodes, undoes, saves and takes a picture of the viewport. A script file is written at once, so undo does not take it back. Its changes of the scene and the content files wait in the editor for you to [keep or revert](editor.md#what-an-agent-changed).

The agent can start the app in the editor, press its buttons and [its keys and actions](input-actions.md), type into its text fields and ask which sounds it played, so it can try a script itself. It cannot hear a sound: listen yourself. The script log holds what your scripts printed and their errors.

There are two ways to use it. A [chat window](editor.md#chats) of the editor needs no setup: press **+** (New chat), pick your agent and, with the server off, **Start MCP and begin**; it gets the address and a token of its own. To use your agent in its own window, give it the address and the token of the server. Press **Start MCP** in the [MCP panel](editor.md#the-mcp-panel) (or turn on **Autostart MCP** in Preferences), then pick your agent and press **Copy setup**: it copies the lines for a terminal, with a token made for that agent: two `export` lines and, for Claude Code, a `claude mcp add` line (Codex gets a line that starts it, the other agents the text of their settings file). The line for Codex comes with a `# ` mark, so pasting the whole text does not start it: run that line without the mark. In the folder of a project made by the engine the two `export` lines are enough for every one of them but Codex, see "Let a terminal agent find the editor by itself" below.

To do it by hand, start the editor with `--editor --mcp`. With the player and the project from "Try it":

<!-- illustration: the folder is the one your agent made -->
```bash
build/macos-debug/bin/BagiPlayer --project=/path/to/hello-app --editor --mcp
```

The log says where the server listens: `MCP: listening on http://127.0.0.1:8767/mcp`. The number is another one when 8767 is taken, or choose it with `--mcp-port=N`.

The server asks for a token, so that no other program or web page can change your project. The editor makes it once and keeps it in the file `mcp-token`:

| System | Folder of `mcp-token` |
|--------|-----------------------|
| macOS | `~/Library/Application Support/BagiEngine/Editor/` |
| Windows | `%APPDATA%\BagiEngine\Editor\` |
| Linux | `~/.local/share/BagiEngine/Editor/` |

Treat it as a password. Delete the file to get a new one.

### 3D needs a window on the GPU

An editor started with `--headless` draws no 3D. The agent's pictures then show the 2D alone, and each comes with a note that says so. For 3D, start the editor with a window, as above. To keep that window off your screen, use these flags, and name a folder for the editor's own files. Without the name, the token goes into a temporary folder of this one run:

<!-- illustration: the two folders are yours -->
```bash
BAGI_EDITOR_DIR=/path/to/agent-editor build/macos-debug/bin/BagiPlayer --project=/path/to/hello-app --editor --mcp --control --control-port=0 --hidden-window --backend=vulkan
```

The token is then the file `/path/to/agent-editor/mcp-token`. Press Ctrl+C in that terminal to stop the editor. A window you cannot see is easy to forget, so this editor also quits on its own after 30 minutes with no call and no running job. `--idle-exit=0` keeps it open.

### Let a terminal agent find the editor by itself

A new project already holds the files that tell a terminal agent where the editor is: `.mcp.json` for Claude Code, `opencode.json` for opencode and `.gemini/settings.json` for Gemini CLI. They name the server `bagi-editor` and read the address and the token from two environment variables, so they hold no secret and may be committed. The folder also holds `AGENTS.md`, a short note that says what the folder is and that the agent changes the app through the editor's tools, not by editing its files; opencode reads it, Gemini CLI is set to read it, and Claude Code reads it through the one-line `CLAUDE.md`. Codex reads `AGENTS.md` too, but none of the files names the server for it. The engine's own checkout has the Claude file too, for an agent started beside `BagiDemo` or `BagiPlayer`.

Open a terminal in the project folder and paste the two `export` lines of **Copy setup**. The `claude mcp add` line is not needed there:

<!-- illustration: the port and the token are yours; Copy setup makes the lines -->
```bash
export BAGI_MCP_URL=http://127.0.0.1:8767/mcp
export BAGI_MCP_TOKEN=YOUR_TOKEN
```

Then start the agent in that folder. The address has a default, so only the token is needed when the editor listens on 8767. Start OpenCode 2 as `opencode --standalone`: a plain `opencode` talks to a background service shared by your terminals, and that service does not see the variables you exported here. Codex needs its start line after the two exports, see [Codex](#codex).

You can skip the export: press **+** (New chat) in the toolbar (or **Agents > New Chat...**) and pick Claude, OpenCode, Gemini, Codex or Shell. The chat opens in a window of its own, in the project folder (with no project, in the app's folder), with `BAGI_MCP_URL` and `BAGI_MCP_TOKEN` already set. Claude Code gets the `bagi-editor` server on its command line from those two variables, so it finds the editor in any folder and asks nothing; it is also told that it runs inside the editor and, in a project, in the editor app or in the demo, that its task is the content that is open and that it should use the editor's tools instead of editing files or engine code. OpenCode and Gemini find the server through the project's files, and the editor starts OpenCode 2 with `--standalone` itself. Codex gets the server and the same hint on its command line, so it needs no file either, and your `~/.codex/config.toml` is not changed. In that chat the hint takes the place of your own `developer_instructions`. This was written from the documentation of Codex and was not run. Each chat gets its own token, and the token stops working when its window is closed, the chat begins again or its program ends. Closing a window whose program still runs asks first. A chat never starts without the MCP server: with the server off the window offers **Start MCP and begin**, and a chat begun before a restart of the server offers **Restart with MCP**. What a chat's agent did is in the Console under the chat's name (`terminal-1`, shown beside the buttons): **Show calls** opens the Console on the Agent category with that name in its filter. **Revert** takes back what the agent changed in the scene. It is grey while the agent's step is still open (about ten seconds after its last call), and a change of your own made in that time joins the step and goes back with it; once the step is closed, a step of your own on top makes the button grey. The agent's changes appear as steps called `Agent terminal-1` in the History panel, and they stay in redo after a revert. The small **Node path**, **Asset path** and **Editor context** icon buttons in the top row of the window paste the selected node's path, the last picked asset's path or the editor's context straight into the program, like a paste from the clipboard: no Enter is pressed, so you read it there first. **Node path** and **Asset path** are grey while nothing is selected, **Node path** also while the editor is attached to a running app, and all three are grey while the program does not run. The small list button beside them files a Todo entry about the chat when the Todo panel is there: it hands the chat's name and program to its **New entry** tab. The other way round, **Start agent** on an entry's card in the Todo panel opens a new chat of your last choice and pastes the entry's id into the program once it is up; you press Enter yourself.

A token from **Copy setup** works until you press **Stop MCP** or quit the editor. A restart the editor does itself keeps it: **Restart Editor** in the search, or the agent restarting the editor or opening a project in its place. A token that also survives a quit is the one in the file `mcp-token` (the folder is in the table above). Put this line in your shell profile and treat it as a password, like the file:

<!-- illustration: the folder is the one of your system, see the table above -->
```bash
export BAGI_MCP_TOKEN="$(cat "$HOME/Library/Application Support/BagiEngine/Editor/mcp-token")"
```

What each agent does with the files:

| Agent | Expands variables in a project file | How it was found out | What to do |
|-------|-------------------------------------|----------------------|------------|
| Claude Code | yes, `${VAR}` and `${VAR:-default}` | run on 2026-12-15 with version 2.1.347 | Approve the project server once (`claude` asks at its first start in the folder). With no `BAGI_MCP_TOKEN` it shows the warning `Missing environment variables: BAGI_MCP_TOKEN`, and the editor answers 401. |
| opencode | yes, `{env:VAR}` | from its docs, not run: opencode was not installed | Export the two variables. |
| Gemini CLI | yes, `$VAR` | from its docs, not run: Gemini CLI was not installed | Export the two variables. |
| Codex | no, it reads only a token variable by name | from its docs, not run: Codex was not installed | Start it with the line in [Codex](#codex). |

### Claude Code

Put your address and the text of the file in this line. A token from **Copy setup** stops working after **Stop MCP** or a quit; the text of the file `mcp-token` keeps working after you start the editor again.

<!-- illustration: the address and the token are yours; the writer ran it with a configuration folder of its own -->
```bash
claude mcp add --transport http bagi-editor http://127.0.0.1:8767/mcp --header "Authorization: Bearer YOUR_TOKEN"
```

### Codex

Codex was not installed on the writer's machine. This part was written from its documentation and was not run, on macOS or on Windows.

No file of a project names the server for Codex. Export the two variables, then start it with the server on its command line. **Copy setup** of Codex CLI gives this line with your address, after a `# ` mark: run it without the mark. It holds for this one run and reads the token from `BAGI_MCP_TOKEN`:

<!-- illustration: not run, Codex was not installed on the writer's machine -->
```bash
codex -c mcp_servers.bagi-editor.url=http://127.0.0.1:8767/mcp -c mcp_servers.bagi-editor.bearer_token_env_var=BAGI_MCP_TOKEN
```

If your port is always the same, you can put the server in your own `~/.codex/config.toml` instead. The address is fixed there, so use the port the editor logs. The token variable still has to be exported:

<!-- illustration: not run, Codex was not installed on the writer's machine -->
```toml
[mcp_servers.bagi-editor]
url = "http://127.0.0.1:8767/mcp"
bearer_token_env_var = "BAGI_MCP_TOKEN"
```

### opencode

A new project's `opencode.json` already has this entry, with the address and the token read from the two variables; it is written for OpenCode 2. For a folder without one, add this entry under `mcp.servers`. OpenCode 1 cannot read this layout, there the entry goes directly under `mcp`. Do not commit a file that holds your token.

<!-- illustration: not run, opencode was not installed on the writer's machine -->
```json
{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "servers": {
      "bagi-editor": {
        "type": "remote",
        "oauth": false,
        "url": "http://127.0.0.1:8767/mcp",
        "headers": { "Authorization": "Bearer YOUR_TOKEN" }
      }
    }
  }
}
```

The editor has to run when the agent works. The Activity panel shows what the agent does under the name `mcp`, and you undo its changes like your own.

### Add an agent of your own

**New chat** and **Copy setup** take their agents from a list that is a file. You can add a command-line agent, or change the way one is started, with no build and no Python.

Make a file `EditorAgents.xml` in the editor's own folder, the folder of `mcp-token` in the table above (or the one you named in `BAGI_EDITOR_DIR`). This one adds an agent:

<!-- source: tests/BECore/GuideEditorAgentsExample.xml -->
```xml
<?xml version="1.0"?>
<root>
  <agent key="my-agent" label="My agent" program="my-agent">
    <arg value="--server"/>
    <arg value="${url}"/>
    <arg value="--prompt"/>
    <arg value="${hint}"/>
    <setup label="My agent">
      <comment>Start it as: my-agent --server ${url}. It reads the token from BAGI_MCP_TOKEN.</comment>
    </setup>
  </agent>
</root>
```

`my-agent` and its flags are made up: write the ones of your program.

- `key` names the entry. It takes small letters `a-z`, digits, `_` and `-`, at most 32, and it cannot be `shell`.
- `label` is what you pick in **New chat**, at most 32 bytes.
- `program` is the name of the program, found on your `PATH`. It is a name, not a path.
- Each `arg` is one argument, in order.
- `setup` is optional. It is what **Copy setup** gives for this agent, after the two `export` lines, which the editor writes itself. A `command` is one line that the shell runs. A `comment` is text that the shell does not run.

Two words are filled in for you. In an `arg`, `${url}` is the address of the editor's server and `${hint}` is the short text that tells an agent where it runs. A `setup` has `${url}` only. Every other `${...}` stays as you wrote it, so your program can expand it.

There is no word for the token, so that the secret is never in the file or on a command line. A chat sets `BAGI_MCP_URL` and `BAGI_MCP_TOKEN` for the program. Tell your program to read them, the way its documentation says to name a server.

To change one of the editor's agents, say when its program renames a flag, copy its whole entry from `config/EditorAgents.xml` of the engine into your file and edit it. In a downloaded editor that file is `content\engine\config\EditorAgents.xml` next to `BagiEngine.exe` on Windows. On a Mac it is inside the app: right-click `BagiEngine.app`, pick **Show Package Contents** and open `Contents/Resources/content/engine/config/EditorAgents.xml`. Copy from it and leave it as it is. An entry with the same `key` replaces the whole entry of the engine, so keep its `setup` too. You cannot remove an agent. An `arg` with `ifHelp` is given only to a program whose `--help` prints that text, which covers two versions of one program:

<!-- source: config/EditorAgents.xml -->
```xml
  <agent key="opencode" label="OpenCode" program="opencode">
    <arg value="--standalone" ifHelp="--standalone"/>
    <arg value="--prompt"/>
    <arg value="${hint}"/>
```

The editor reads the file when you open **New chat** or the [MCP panel](editor.md#the-mcp-panel), so you need no restart. An entry with a mistake is left out, and the others still work: a message names the first one, and the Console lists them all. The file of a project is never read, because the list says which programs the editor starts, and a project may come from someone else.

## What the agent can do in the editor

Once it is connected to the editor, your agent can use the editor much as you do. It does not click through the editor's windows: it works with the same commands and panels you see.

- **What the program is.** It asks what it works in: the name of your app or project, the version, the description of the project, the kinds of documents with the names it can open, and the panels the app adds. You write nothing for this. An app may also carry a guide of its own, which the agent reads ([how to write one](../../NEW_APP.md#a-guide-for-the-agents-in-the-editor)).
- **Commands.** It finds the rows of the menus, the toolbar and the editor's search, and runs them. It can open a panel, add a sprite or a string key, or set the speed of the app.
- **Panel fields.** It reads and sets the fields of the panels that are open, such as a text box or a check box, then presses the button that uses them. A panel that is closed stays closed until the agent runs the command that opens it. It never changes the layout on its own.
- **Playing.** It starts the app, steps it, stops it and reads the log. It looks at the picture of the Viewport, at the window, and at what you have selected.
- **Files as documents.** It adds an element to a screen, a string, a font face, a logger sink, a sprite or a component of a node file, replaces a part of one, and saves it; each edit is a step you can undo. [What the agent can change in your files](agent-edits-files.md) shows each one.
- **Notes on your project.** What an agent should not have to find out again (what the app is, where things are, what was decided, what is unfinished) it keeps in `PROJECT_NOTES.md` in the project folder, and reads there next time. It is a plain markdown file: read it and edit it in any text editor. It goes with the project when you send it and into its restore points, and no export puts it into your app.
- **Long jobs.** Export and Generate take a while. The agent starts one and gets a job it follows: it asks for the job's progress and waits up to 30 seconds for the end, then reads the result. You see the same run in the Export or Generate window, and you can press Cancel there while the agent waits. The agent can cancel it too. A run you start yourself with the button is not a job of the agent.

Some things are always yours. The agent does not sign in to your accounts, issue or revoke tokens (so it does not stop its own server), use the Terminal and the chats, choose the program that opens your files, pick a provider that charges money, or update the editor. If it needs one of these, it tells you and waits. It can quit and restart the editor and open or make a project; over unsaved changes it saves first, or drops them when you said it may.

## What you did

You built the player, told your agent where the server is, and saw it read the engine's guide. The agent can now make, change and test an app through tools.

Next: [The control API from Python](control-api.md), the same calls from a script of your own.
