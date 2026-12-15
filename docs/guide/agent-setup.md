# Connect your coding agent

The engine has an MCP server. It is a small program that your agent starts, and it gives the agent tools to start a game, change its content, play it and look at it. The agent needs no file of the repository to learn how: the server has a tool named `guide` that tells it what the engine is and which tools to use.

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

`BagiPlayer` is the game that runs a folder of data. With it the agent can make a small game without any C++.

In a game's checkout the engine is the folder `engine/`. Run the three lines inside it, and read every path below as starting there. Your own game stays where you build it: the agent starts it by the path of its program.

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

Make the file `opencode.json` in your folder. If you have one already, add only the `bagi` entry under `mcp`.

<!-- illustration: not run, opencode was not installed on the writer's machine -->
```json
{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "bagi": {
      "type": "local",
      "command": ["/path/to/BagiEngine/.venv/bin/python", "/path/to/BagiEngine/tools/control/bagi_mcp.py"],
      "enabled": true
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
Use the bagi server. Read its guide, then tell me which games are built on this machine.
```

The agent calls `guide` and answers with the programs built in the engine's folder, `BagiPlayer` among them. Your agent asks before it uses a tool, as it does for any other tool. If it does not see the tools, check the two paths first: a wrong path is the usual reason.

Then ask for a game:

<!-- illustration: a request that you type to the agent -->
```text
In a new folder hello-game here, make a small game: a button that shows a greeting when I press it and counts how many times I pressed it. Show me a screenshot.
```

What to expect:

1. The agent reads the guide topic about a new project and makes the folder with `project_new`.
2. It writes one file itself, the rules that say what a button does.
3. It starts `BagiPlayer` with no window, in the editor, and adds a text and a button with the tools.
4. It writes a short Luau script that counts the presses and puts it on the screen. A rule can only call a method; what has to remember something is a script.
5. It saves, plays, clicks the button and shows you a picture.

A test of the engine runs these steps as the guide writes them, so the steps work. How well an agent follows them depends on the agent and its model.

To play the result yourself, run the player from the engine's folder with the full path of the game. Without `--game` it opens the editor.

<!-- illustration: the folder is the one your agent made -->
```bash
build/macos-debug/bin/BagiPlayer --project=/path/to/hello-game --game
```

## What the agent can make

With data alone it can make screens, buttons, scene switching, physics, animation and sound. Rules that compute something, like a score or an opponent, can be Luau scripts that the agent writes into the project; a component type, actions or state of your own need C++.

The agent can also work with a game that you started. Start the program with `--control` and ask the agent to connect to it.

## Connect to the editor, no Python

A running editor can serve your agent itself. The agent then works on what you have open: it reads and changes the scene and the content files, writes Luau scripts and attaches them to nodes, undoes, saves and takes a picture of the viewport. A script file is written at once, so undo does not take it back.

This server does not start, play or click the game, so the agent cannot try a script by itself. Press **Play** in the editor, then ask the agent to read the script log: it holds what your scripts printed and their errors.

There are two ways to use it. The [Chat panel](editor.md#the-chat-panel) of the editor needs no setup: press **Start the agent** and the editor runs your `claude` for you. To use your agent in its own window, give it the address and the token of the server. Press **Start MCP** in the Chat panel (or turn on **Autostart MCP** in Preferences), then **Copy setup**: it copies three lines for a terminal, with a token made for that agent, so you can skip to pasting them.

To do it by hand, start the editor with `--editor --mcp`. With the player and the project from "Try it":

<!-- illustration: the folder is the one your agent made -->
```bash
build/macos-debug/bin/BagiPlayer --project=/path/to/hello-game --editor --mcp
```

The log says where the server listens: `MCP: listening on http://127.0.0.1:8767/mcp`. The number is another one when 8767 is taken, or choose it with `--mcp-port=N`.

The server asks for a token, so that no other program or web page can change your project. The editor makes it once and keeps it in the file `mcp-token`:

| System | Folder of `mcp-token` |
|--------|-----------------------|
| macOS | `~/Library/Application Support/BagiEngine/Editor/` |
| Windows | `%APPDATA%\BagiEngine\Editor\` |
| Linux | `~/.local/share/BagiEngine/Editor/` |

Treat it as a password. Delete the file to get a new one.

### Claude Code

Put your address and the text of the file in this line:

<!-- illustration: the address and the token are yours; the writer ran it with a configuration folder of its own -->
```bash
claude mcp add --transport http bagi-editor http://127.0.0.1:8767/mcp --header "Authorization: Bearer YOUR_TOKEN"
```

### opencode

In `opencode.json`, add this entry under `mcp`. Do not commit a file that holds your token.

<!-- illustration: not run, opencode was not installed on the writer's machine -->
```json
{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "bagi-editor": {
      "type": "remote",
      "url": "http://127.0.0.1:8767/mcp",
      "headers": { "Authorization": "Bearer YOUR_TOKEN" },
      "enabled": true
    }
  }
}
```

The editor has to run when the agent works. The Activity panel shows what the agent does under the name `mcp`, and you undo its changes like your own.

## What you did

You built the player, told your agent where the server is, and saw it read the engine's guide. The agent can now make, change and test a game through tools.

Next: [The control API from Python](control-api.md), the same calls from a script of your own.
