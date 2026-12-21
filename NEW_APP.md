# A new app in a repository of its own

Adding an app is making a repository like **BagiEngine-Chess**: it lives in its own git repository and carries this engine as the git submodule `engine/`. The files to copy from Chess are named below. This guide is written for an agent that does the setup with the owner. What an app is (the `IApp`, the CMake functions, the scene, the config) is in [src/Modules/Games/CLAUDE.md](src/Modules/Games/CLAUDE.md), "Adding an app". This file covers the repository around it: git, the identity of the commits, the submodule, the shared skills and the todo store.

Names used below: `<Name>` is the app in CamelCase (`Chess`). The executable is `Bagi<Name>`, the module `<Name>Module` and the tests `<Name>Tests`. `<area>` is the id of the app in the todo store, in lower case (`chess`). `<repo>` is the repository name (`BagiEngine-<Name>`).

## 0. Ask the owner first

Do not guess any of these. Ask, write the answers down and repeat them back before the first command that writes anything:

| What | Why it is asked |
|------|-----------------|
| `<Name>`, `<area>`, `<repo>` | the names of everything below |
| the remote URL of the new repository | the owner creates the empty repository on GitHub; the agent creates no remote repository |
| **the git email and the name for the commits** | see step 2: the global git identity of the machine may be a different one (a work account), and these repositories must not get it |
| the todo token (`TODO_API_TOKEN`) | the `.env` of the new repository, for the todo entries only (step 5); never committed, never printed |
| whether the owner has created the todo area and the app's token | it is a setting of the shared store (step 5) |

**The email:** never take it from `git config --global`, from the environment, or from another repository's config or history without asking. Ask: "Which email and name should the commits of `<repo>` and of its `engine/` submodule use?" Use exactly the answer.

## 1. The branches: one per PC

The engine and every app have `main`, where the owner's PCs meet and the only branch deploys and pipelines take, and one branch per PC, `<user>/<pc>` (`bogdanov/macpro`), named by the machine's `git config --global bagi.user` and `bagi.pc`. An app's `engine/` stands on a **game branch** of the engine, `<area>/<user>/<pc>` (`mahjong/bogdanov/macpro`; `<area>` is the `game` row of the app's `.claude/rules/todo-project.md`, section 5), pushed from `engine/` to the engine's origin (the owner's decision 2026-12-08, umbrella `engine-game-branches`): the engine work this app does on this PC lives there, and game branches of different apps or PCs may diverge for days. The loop cuts `todo/<user>/<pc>/<id>` from the app's PC branch in the app and from the game branch in `engine/`, and `todo-merge` merges them back. The engine's `main` is a showcase of releases, each tagged `v<X.Y.Z>`: the game branches reach it only by the owner's `/sync merge-games` (merges, `alltests` once, a new version and its tag). The owner's skill `/sync` (`.claude/skills/sync/SKILL.md`) syncs one repository per run and never pushes: in the engine's checkout it merges the other PCs' `main`, moves `main` and lists the game branches with the files two of them share; in an app it merges the other PCs' `main`, puts `engine/` on the commit the app records and moves the app's `main`. An app's `main` is a showcase too: the engine commit it records is always on a branch of the engine's origin (push the game branch before the app), and `/sync engine` from the app merges a newer release tag into its game branch (migration, pointer commit). `/sync` runs no tests: `alltests` is the owner's and the deploy gate. `/sync adopt` puts a repository (in an app also its `engine/`) on its branches; a new app on a PC that is already on them cuts the game branch in `engine/` (step 2) and the PC branch in the app after its first commits (step 7).

## 2. The repository and the identity of the commits

```bash
mkdir <repo> && cd <repo>
git init -b main
git config user.email "<the email the owner gave>"
git config user.name  "<the name the owner gave>"

git submodule add https://github.com/b0gdan0v-bagi/BagiEngine.git engine
git submodule update --init --recursive
git -C engine switch -c <area>/<user>/<pc>  # the game branch (section 1), at the commit the pointer records

git -C engine config user.email "<the same email>"
git -C engine config user.name  "<the same name>"
```

**Set the identity twice: once in the app and once in the submodule.** `engine/` is a repository of its own with its own config (`.git/modules/engine/config`). Engine work is committed from inside the submodule (todo branches, docs), and without its own setting those commits take the global identity.

Check both before the first commit:

```bash
git config --show-origin user.email           # file:.git/config
git -C engine config --show-origin user.email # file:.../.git/modules/engine/config
```

Both must show a local file, not `~/.gitconfig`, and the address the owner gave.

The setting is not versioned. **Every new clone needs the four `git config` commands again** (after `git submodule update --init`), so say this in the "Get it" section of the app's `README.md`. Do not write the address itself into any committed file.

If a commit was already made with the wrong identity, stop and tell the owner. A fix (`git commit --amend --reset-author`, or a rebase of the commits not pushed yet) needs the owner's yes. A commit that is already pushed stays as it is unless the owner decides otherwise.

## 3. The files of the app

Copy them from BagiEngine-Chess and replace the names:

| File | What it holds |
|------|---------------|
| `CMakeLists.txt` | the standalone block (`if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)` → `project(Bagi<Name>)` + `include(engine/cmake/BagiEngine.cmake)`), then `be_add_module`, `be_add_app_reflection`, `be_add_app_executable`, `be_add_app_tests` ([src/Modules/Games/CLAUDE.md](src/Modules/Games/CLAUDE.md), [.claude/rules/cmake-rules.md](.claude/rules/cmake-rules.md)) |
| `CMakePresets.json` | `{"version": 6, "cmakeMinimumRequired": {"major": 3, "minor": 31, "patch": 0}, "include": ["engine/CMakePresets.json"]}`; it defines no preset of its own and names no `targets` |
| `.clang-format`, `.gitattributes` | copies of the engine's |
| `.clang-format-ignore` | `engine/`, `build/`, `.venv/` (the format scripts run with `--root .`) |
| `.gitignore` | `/build/`, `/out/`, `/.cmake/`, IDE folders, `.venv/`, `__pycache__/`, `.env`, `CMakeUserPresets.json`, `.claude/settings.local.json`, `config/imgui.ini`, `engine.log`, local config overrides (`config/*.local.xml`), `.DS_Store`, and the todo guard: `.claude/plans/`, `*.plan.md`, `todo-export/` |
| `.env.example` | the keys of the todo CLI (step 5), with an empty token |
| `CI/setup_venv.{sh,bat,ps1}` | fetch `engine/` if it is missing, run the engine's `CI/setup_venv.*` (the venv is `engine/.venv`), install the app's `requirements.txt` when there is one; the engine's script also installs `tools/control/requirements.txt` and offers the todo sign-in (an app that calls it from a non-interactive place passes `--no-login` / `-NoLogin`; without a terminal nothing is asked anyway) |
| `CI/Bagi<Name>.code-workspace` | the VS Code workspace (CMake Tools on the presets, launch configurations, build tasks) |
| `config/ApplicationConfig.xml` | the engine's file with `mode="Play"` |
| `config/SceneConfig.xml`, `config/TextureLibrary.xml` | every scene the app uses (it replaces the engine's file) |
| `src/<Name>/`, `tests/`, `assets/` | the app: `App/` (plain C++ rules), `Components/` (scene glue), `<Name>App.{h,cpp}` |
| `CLAUDE.md` | the app's guide for agents (the model is Chess's) |
| `README.md` | get it (clone with submodules, `CI/setup_venv.*`, **the identity commands of step 2**), build and test, the layout, how the engine is updated |
| `TODO.md` | a short note: the entries are in the todo store, not in git (step 5) |
| `THIRD_PARTY_NOTICES.md` | optional: the app's own libraries, fonts and assets, in the tables of the engine's file of the same name (paths relative to the app root); the release build adds its rows to the engine's in `THIRD_PARTY_NOTICES.txt` next to the executable. A row marked `ships on the web` goes into a web page's file only (`<App>.notices.txt`). A server program (`be_add_headless_executable`) takes the table into `<Target>.notices.txt` next to it. `python3 engine/CI/scripts/check_third_party_notices.py --root .` checks it when the app has the engine's tree layout (`external/`, `src/Modules/`), otherwise `engine/CI/scripts/third_party_notices_bundle.py verify` on the built file does |

## 4. `.claude/`: the shared skills and the app's rules

The skills and agents are **one copy, in the engine**. The app links them; it does not copy them:

```bash
mkdir -p .claude/skills .claude/agents .claude/rules
for s in build clang-format strip-pch-includes todo-loop todo-merge todo-add todo-db sync content-edit script-port; do
    ln -s ../../engine/.claude/skills/$s .claude/skills/$s
done
for a in todo-architect todo-classifier todo-developer todo-reviewer; do
    ln -s ../../engine/.claude/agents/$a.md .claude/agents/$a.md
done
```

The links work only with the submodule initialised. Change a skill in the engine repository, never through the link in an app.

**Starting from a prototype** made on a web editor page: export its edits (File > Export Changes) and, once the app's `CMakeLists.txt` names `Bagi<Name>`, apply the zip with `python3 engine/tools/webedit/apply_edits.py <zip> --as-app Bagi<Name>` **before** copying the files of step 3 that it brings (`config/SceneConfig.xml` above all), or they are conflicts. The skill [`script-port`](.claude/skills/script-port/SKILL.md) has the steps, and moves the mechanics that took off from scripts to C++.

The rules are the app's own files, with the same headings as the engine's, because the shared skills read them:

| File | Template | What to fill in |
|------|----------|-----------------|
| `.claude/settings.json` | [.claude/settings.json](.claude/settings.json) of the engine | `cp engine/.claude/settings.json .claude/settings.json`: the SessionStart hook that gives a hand session the machine's pool of build jobs, and the PreToolUse content guard that warns when a model writes a content XML by hand (skill `content-edit`). Copied, not linked, so the app may add settings of its own; the hooks' logic is a script of the engine and comes with `Update engine` |
| `.claude/rules/build-project.md` | [.claude/rules/build-project.md](.claude/rules/build-project.md) of the engine (Chess has a filled one) | Product `Bagi<Name>`, Tests `<Name>Tests`, source paths `src tests`, the extra configure trigger "the pointer of `engine` moved", `--root .` everywhere, format scope `src/`, `config/`, `tests/` |
| `.claude/rules/todo-project.md` | Chess's | two areas: game (`<area>`, `<R>` = `.`, base `main`) and engine (`engine`, `<R>` = `engine`, base `main`), both bases the PC branch on a named PC (the engine's file, "The base on a PC"); the zones nobody edits (the vendored code of `engine/`); the classifier's `needs engine change`. The file is path-scoped, and no glob of its `paths:` may match the skills' files: one over `.claude/skills/todo-*` loads the whole file when the loop reads `SPEC.md` |
| `.claude/rules/engine-and-todo.md` | Chess's | the name of the app |

`.claude/settings.local.json` (permissions) is per machine and git-ignored. A useful start: allow `cmake`, `ctest`, `git switch/add/commit` and deny `git push`.

## 5. The todo store

The entries, plans and reviews of every area live in the todo store, the service of the owner's BagiTodo; `engine/tools/todo/` holds only the loader of its CLI ([tools/todo/CLAUDE.md](tools/todo/CLAUDE.md)). Nothing of it is in git. The app gets an area of its own.

The store holds only the todo entries, their plans and reviews. An app made from a clone configures, builds, tests and measures with no store, so the token of section 0 and this section may come later ([tools/todo/CLAUDE.md](tools/todo/CLAUDE.md), "Without the store").

1. `.env.example` (committed):
   ```
   TODO_API_URL=
   TODO_API_TOKEN=
   WORKER_TODO_API_TOKEN=
   ```
   `.env` (git-ignored): the address of the service and the app's own token, limited to its areas (the app's and `engine`), both from the owner. Do not print the token or write it anywhere else. `WORKER_TODO_API_TOKEN` is only for worker folders ([tools/todo/CLAUDE.md](tools/todo/CLAUDE.md), "Workers").
   A person the owner approved in BagiTodo needs no `.env`: `python3 engine/tools/todo/todo.py login https://<todo address>` (the address from the owner) saves a sign-in for the machine ([tools/todo/CLAUDE.md](tools/todo/CLAUDE.md), "A new contributor"); a `.env` with `TODO_API_URL` still comes first. `CI/setup_venv.*` offers this `login` at the end of its run.
2. `python3 engine/tools/todo/todo.py ping` must answer.
3. The area is the owner's step in the store (with the token that may reach it). Check it is there:
   ```bash
   python3 engine/tools/todo/todo.py area list
   ```
4. The first entries go in with `/todo-add` (or `todo.py add <id> --area <area> ...`), not as files. Plans and reviews are never committed (`todo.py plan get` / `put` refuse a path inside a git work tree).

## 6. Build and check

```bash
CI/setup_venv.sh                               # Windows: CI\setup_venv.bat or .ps1; an app may carry its own !start.* wrapper
export PATH="$PWD/engine/.venv/bin:$PATH"      # the reflection generator needs jinja2
cmake --preset macos-debug                     # cmake --list-presets=build
cmake --build --preset macos-debug
ctest --preset macos-debug
```

- The `build` skill finds `.claude/rules/build-project.md` and builds `Bagi<Name>` and `<Name>Tests`.
- Release path: the sources stay XML; build the release preset, run `<Name>Cook` (`engine/src/Modules/BECore/Cook/CLAUDE.md`) and ship `cooked/<Name>/layer*/config` in place of `config/`. `be_add_app_cook_test(Bagi<Name>)` puts the check into `ctest`.
- An app with a control API adds `be_add_app_control_tests(Bagi<Name> ...)`. ctest skips it (77) when the executable is not built.
- The control API of a **release** build is the app's declaration: `be_add_app_executable(... CONTROL_SERVER)`. Without it the release build refuses `--control`, `--mcp` and the start request (Debug and editor builds keep them), which is right for a game that ships to players. An app that `/perf`, `/qa` or a scenario replay runs in a release build declares it (`BagiStress` and `BagiPlayer` do, `BagiDemo` does not).
- The version of an app is `be_add_app_executable(... VERSION x.y.z)` (default the engine's): it goes into the export manifest, the version resource of the Windows executable and `CFBundleShortVersionString` of the app's macOS app. The Windows executable's icon is `windows/AppIcon.ico` of the app's root, else the engine's (`tools/export/CLAUDE.md`, "The icon").
- A game's zip for players is `python engine/tools/export/export.py build --project . --target Bagi<Name> --config release --app --play` (macOS: the app, Windows: `Bagi<Name>/` and `Bagi<Name>-windows-x64.zip`; unsigned, no installer). Its release build has no control API unless the app declared it, and a release package keeps the game's saves and `engine.log` in the user's folder, not beside the executable. The engine's `BagiDemoWindowsPlaySmoke` (`tools/demo/tests/`) is the worked check of such a zip on Windows.
- Every desktop app has the ctest `Bagi<Name>ModelCheck`, with no line in its CMake: the built executable judges each `.glb` under `assets/` of the engine and of the app (`--check-model`). A file it refuses, or gives no verdict on, fails the test with its path and the reason. Warnings of the importer are listed and never fail; `ctest --preset <p> -V -R ModelCheck` shows them for a test that passes. It is skipped (77) when the executable is not built.
- `ctest --preset <p>` runs 8 tests at once (`execution.jobs` of `test-base` in the included presets; `-j1` switches it off), so the app's own tests must be safe side by side: temp names from `<Common/TempPath.h>` (`engine/tests/Common/TempPath.h`), port 0, polling instead of fixed sleeps, or `RUN_SERIAL` / `RESOURCE_LOCK` on the one that cannot (`.claude/rules/tests-module.md`).
- `python3 engine/CI/scripts/check_session_hook.py --root .` exits 0: `.claude/settings.json` holds the engine's SessionStart hook (section 4; ctest `BagiSessionHookCheck` of `<p>-all` is the same check).
- `python3 engine/tools/todo/todo.py list --area <area>` works (empty at first). This check alone needs the store.

### The editor in a browser (optional)

The engine's `web-editor` preset builds the app's page with the editor. It needs the Emscripten SDK once per machine (`python3 engine/CI/scripts/setup_emsdk.py`). From the app's root:

```bash
python3 engine/tools/web/build_and_deploy.py --app Bagi<Name> --preset web-editor     # into build/web-editor-dist
python3 engine/tools/web/serve.py --root build/web-editor-dist --host 127.0.0.1       # this machine only
python3 engine/tools/web/build_and_deploy.py --app Bagi<Name> --preset web-editor --deploy --service <editor service>
```

The editor can change everything, so deploy it to a Railway service of its own (the name is the app's choice, never the release page's) and **set its access before the first deploy**: Basic auth, or sign-in with `SIGNIN_ALLOW` (`engine/tools/web/ACCESS.md`). The script and the server refuse it otherwise (`engine/tools/web/DEPLOY.md`, "The editor page"). Nothing changed in the page is kept: a reload brings back the content it came with.

### An APK from the CI (optional)

Ask the owner first (a key is the owner's). Make the app's own key once (`keytool -genkeypair -keystore <name>.jks -alias <app> ...`, outside git; keep a copy: a lost key means no update reaches the phones), put `BAGI_APK_KEYSTORE`, `BAGI_APK_KEY_ALIAS`, `BAGI_APK_STORE_PASSWORD` (and for a publish `ENGINE_SITE_UPLOAD_TOKEN`) into the app's git-ignored `.env`, and add the jobs to the app's `pipelines.toml` as the engine's pipeline `demo` has them (`engine/pipelines.toml`, `engine/tools/CLAUDE.md`, "pipelines.toml"): a build `${python} engine/tools/mobile/apk_target.py --target Bagi<Name> --area <area> --no-tests` whose artifact is `build/android-release/apk/Bagi<Name>.apk`; the tests `${python} engine/tools/alltests/alltests.py --repo . --area <area> --main-checkout --commit ${sha} --wait --show-output` (`branches = ["main"]`); and a publish `${python} engine/tools/mobile/apk_target.py --target Bagi<Name> --publish <name>-android --publish-file --area <area>` that needs the owner's gate and the tests job, with `TODO_PUBLISH_FILE` (`${artifacts.<job>.apk}`), `TODO_BUILD_BRANCH` (`${branch}`) and `TODO_BUILD_SHA` (`${sha}`) in its `env`.

The page `<name>-android` must exist on the site first (a commit in BagiEngineSite). Details: `engine/tools/mobile/CLAUDE.md`, "Build targets".

Before an APK is released: its third-party notices lie in it as `assets/THIRD_PARTY_NOTICES.txt`, and no screen of the engine shows them. The file carries the NDK's licence texts of `engine/THIRD_PARTY_NOTICES.md`, "Android builds": the engine's build appends them and `apk_target.py` checks them (also on a `--publish-file`), so the app and its pipeline need no step for them.

### A web page from the CI (optional)

The CI builds the page of a commit in a worktree of its own and hands the package on as an artifact; the publish job sends that same file later. The app gets a target in `web/targets.json` (a site page or a Railway service, with `"area": "<area>"` for the test run: `engine/tools/web/DEPLOY.md`, "Targets") and jobs in its `pipelines.toml`, as the engine's `demo` has them: `${python} engine/tools/web/web_target.py --target <name>-web --no-tests` with the artifact `build/web-target/<name>-web.tar`, the tests job of the APK section above, and `${python} engine/tools/web/web_target.py --target <name>-web --publish-file` that needs the owner's gate and the tests, with `TODO_PUBLISH_FILE` (`${artifacts.<job>.package}`), `TODO_BUILD_BRANCH` (`${branch}`) and `TODO_BUILD_SHA` (`${sha}`) in its `env` (`TODO_BUILD_TARGET`, when set, must name the same target).

Before the first publish (the owner's steps):

- `build/` is in the app's `.gitignore`.
- The destination exists: the page on the site (a commit in BagiEngineSite), or the Railway service with its domain.
- The secrets are in the `.env` of the main checkout: `ENGINE_SITE_UPLOAD_TOKEN` for a site page. A Railway service needs `railway login` on the Mac or `RAILWAY_TOKEN`, and a project: the target's `project` / `environment`, the token's own, or a `railway link` of the publish worktree (`engine/tools/web/DEPLOY.md`, "Publish of a kept build").
- The Emscripten SDK is installed once per machine (`python3 engine/CI/scripts/setup_emsdk.py`); a build whose engine pins a version that is not installed installs it first (about 2 GB).
- The commit to build has its engine commit pushed: the CI's worktree fetches the submodule.

`build_and_deploy.py --target <name> --deploy` stays for a deploy by hand.

## 7. Commits, and what the agent does not do

- Commit in steps, like Chess: the submodule (`Add the engine as the submodule engine/`), the infrastructure (`.claude/`, `CI/`, rules, ignore files), then the app. Then `git switch -c <user>/<pc>`: the app's own PC branch, from `main` (section 1).
- Before you say the work is done, check `git log --format='%an <%ae>'` in the app **and** in `engine/` (for any engine commit made during the setup). Every line must show the identity the owner gave.
- The agent never pushes and never creates remote repositories. It does not move `main` of the engine or of the app (that is the owner's `/sync`) and does not run `todo.py area set` without the owner.
- Later the pointer of `engine/` moves only as a commit of its own: by `todo-merge` after an engine branch is merged into the game branch, or by the app's `/sync engine` (`Update engine: <version>`).
- Before `Update engine`, with `engine/` on the new commit, `python3 engine/tools/changelog/changelog.py breaking --since pointer --repo engine` lists what the move breaks for the app, each with its `Adapt:` line and migration step (`engine/tools/changelog/CLAUDE.md`).

## What stays in the engine

Nothing in the engine names an app: no code, CMake or config, and there is no `games/` folder ([CLAUDE.md](CLAUDE.md), "Engine and apps"). An app's only trace in the engine is its game branches `<area>/<user>/<pc>` on origin (section 1). When the app needs something from the engine, that is an entry of the area `engine`, worked from the app's checkout in a branch `todo/<user>/<pc>/<id>` of `engine/`, cut from the game branch.
