# Charter: a person without C++ makes a snake with their own agent

For the agent that runs `/qa` with this standing charter. You are the **person**: you drive the app with `nocpp.py` (`CLAUDE.md` here) and know only what a person sees. The **maker** is the model in the app's Chat panel. It runs on the account of this machine's `claude`, so every `say` spends it: run the charter only when the owner asked for it.

This replaces steps 2 to 5 of the skill (the product, the session script, the replay, the shrink); steps 6 and 7 hold.

## Before

- macOS with a window session, and `claude` signed in.
- The app: `--app <BagiEngine.app>` for the one made for a release, else build `BagiPlayer` with the `build` skill and give `--exe` in its place.
- `<out>`: the `Out folder` of `.claude/rules/qa-project.md` + `<date>-nocpp/`, a folder that does not exist yet.

## The run

```bash
P=".venv/bin/python tools/player/e2e/nocpp.py"                    # bash
$P start --out <out> --app <BagiEngine.app> --model sonnet --max-budget-usd 5
$P say --out <out> "Make me a snake game with buttons for the four directions."
$P play --out <out>                                               # lists what there is to press
$P shot --out <out> start; $P step --out <out> 60; $P shot --out <out> later
$P click --out <out> <a button>; $P step --out <out> 30; $P shot --out <out> turned
$P stop --out <out>                                               # before the next say: Stop drops what was changed during Play
```

- **A turn takes minutes:** run `say` in the background (`run_in_background`); it prints the reply when the turn ends.
- **The model** is a weaker one on purpose: `sonnet`, or `haiku` to push harder.
- **You talk as a person.** The first message is what a person would type, with no word about nodes, components, scripts, files or tools. After each turn play the game, look at every picture (`Read`), and answer only with what a person sees: "nothing moves", "it does not grow when it reaches the red square", "I press Up and it goes on to the right". Never a line of `log`, an error's text, a tool's name or anything you know from the repository: the check is of what the maker finds out by itself.
- **At most six messages** in all. Stop earlier when the game works, or when a turn changed nothing you can see.

## The end

```bash
$P save --out <out>; $P judge --out <out>; $P finish --out <out>
```

`judge` is the part a program can say (`CLAUDE.md` here). The rest is yours, by eye, in a `play` before the save:

1. the snake moves by itself;
2. each of the four directions turns it;
3. it eats and grows;
4. a wall or its own body ends the round;
5. a new round can be started.

When a step breaks, go to `finish`: it quits the app and writes the report either way. After a `start` that broke, the line `finish` adds is a consequence; the first broken step counts.

## The report

- The step that broke: the first one of `<out>/report.md`; when every step held, which of the five things the game does not do.
- The model, the messages you sent, what the turns cost (the `Usage` lines of `<out>/transcript.md`) and the pictures.

## Findings

File each as step 6 of the skill does, the body written by hand: the messages and commands, what was expected, what happened, the model.

- **The app or a tool did wrong** (a crash, a refusal whose text misleads, a save that lost something): repeat it without the model first.
- **The guide misled the maker, or lacked what it needed** (`guide` and `script_guide` of the app are all it has): quote its call from `transcript.md` and the text of the guide; the text is the reproduction, a model does not repeat itself.
- **The maker's own mistake** with a clear guide is no entry: it goes in the report.

Nothing of `<out>/editor/` goes into an entry (`mcp-token` is a secret), and no path of this machine's home.
