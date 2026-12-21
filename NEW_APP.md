# A new app in a repository of its own

An app lives in its own git repository and carries this engine as the git submodule `engine/`. One command writes a running one: a scene with a sprite and a button, its component and its test, with the presets, a licence, the rules files and the linked skills. From a checkout of the engine, with Python 3.10+ and git:

```bash
python3 tools/newapp/new_app.py <folder>        # Windows: python tools\newapp\new_app.py <folder>
```

It asks for what it was not given (`--help` lists the options), and with `--no-input`, or without a terminal, every value comes from them. It stages everything, and it commits, pushes and creates nothing on a server. What an app is (the `IApp`, the CMake functions, the scene, the config) is in [src/Modules/Apps/CLAUDE.md](src/Modules/Apps/CLAUDE.md), "Adding an app". The rest of this guide is for an agent that does the setup with the owner: what to ask, and what the script leaves to a person.

Names used below: `<Name>` is the app in CamelCase (`Chess`). The executable is `Bagi<Name>`, the module `<Name>Module` and the tests `<Name>Tests`. `<area>` is the id of the app in the todo store, in lower case (`chess`). `<repo>` is the repository name (`BagiEngine-<Name>`).

## 0. Ask the owner first

Do not guess any of these. Ask, write the answers down and repeat them back before the first command that writes anything:

| What | Why it is asked |
|------|-----------------|
| `<Name>`, `<area>`, `<repo>` | the names of everything below |
| the licence of the app and the copyright holder | the script has no default licence |
| the remote URL of the new repository | the owner creates the empty repository on GitHub; the agent creates no remote repository |
| **the git email and the name for the commits** | the global git identity of the machine may be a different one (a work account), and these repositories must not get it |
| the todo token (`TODO_API_TOKEN`) | the `.env` of the new repository, for the todo entries only (section 5); never committed, never printed |
| whether the owner has created the todo area and the app's token | it is a setting of the shared store (section 5) |

**The email:** never take it from `git config --global`, from the environment, or from another repository's config or history without asking. Ask: "Which email and name should the commits of `<repo>` and of its `engine/` submodule use?" Use exactly the answer.

## 1. The branches: one per PC

The engine and every app have `main`, where the owner's PCs meet and the only branch deploys and pipelines take, and one branch per PC, `<user>/<pc>` (`bogdanov/macpro`), named by the machine's `git config --global bagi.user` and `bagi.pc`. An app's `engine/` stands on a **game branch** of the engine, `<area>/<user>/<pc>` (`mahjong/bogdanov/macpro`; `<area>` is the `app` row (an older app: `game`) of its `.claude/rules/todo-project.md`, section 5 below), pushed from `engine/` to the engine's origin (the owner's decision 2026-12-08, umbrella `engine-game-branches`): the engine work this app does on this PC lives there, and game branches of different apps or PCs may diverge for days. The loop cuts `todo/<user>/<pc>/<id>` from the app's PC branch in the app and from the game branch in `engine/`, and `todo-merge` merges them back. The engine's `main` is a showcase of releases, each tagged `v<X.Y.Z>`: the game branches reach it only by the owner's `/sync merge-games` (merges, `alltests` once, a new version and its tag). The owner's skill `/sync` (`.claude/skills/sync/SKILL.md`) syncs one repository per run and never pushes: in the engine's checkout it merges the other PCs' `main`, moves `main` and lists the game branches with the files two of them share; in an app it merges the other PCs' `main`, puts `engine/` on the commit the app records and moves the app's `main`. An app's `main` is a showcase too: the engine commit it records is always on a branch of the engine's origin (push the game branch before the app), and `/sync engine` from the app merges a newer release tag into its game branch (migration, pointer commit). `/sync` runs no tests: `alltests` is the owner's and the deploy gate. `/sync adopt` puts a repository (in an app also its `engine/`) on its branches; a new app on a PC that is already on them cuts the game branch in `engine/` (section 3) and the PC branch in the app after its first commit (section 7).

## 2. Run the script

```bash
python3 tools/newapp/new_app.py ../<repo> --name <Name> --license <mit|apache-2.0|beerware|proprietary> --holder "<holder>" \
    --engine-branch main --git-name "<the name>" --git-email "<the email>" --remote <url> --todo-area <area> --no-input
```

- **The engine** comes from `--engine-url` (default: `origin` of the checkout that runs the script) and `--engine-branch` (default: the branch of that checkout, which on a PC with a name is its PC branch). Name `main` unless the app needs engine work that is not on it yet. The branch has to be on that repository, and the template is taken from it.
- **The identity is set twice: in the app and in the submodule.** `engine/` is a repository of its own with its own config (`.git/modules/engine/config`). Engine work is committed from inside the submodule (todo branches, docs), and without its own setting those commits take the global identity. Check both before the first commit:
  ```bash
  git config --show-origin user.email           # file:.git/config
  git -C engine config --show-origin user.email # file:.../.git/modules/engine/config
  ```
  Both must show a local file, not `~/.gitconfig`, and the address the owner gave. The setting is not versioned: **every new clone needs the four `git config` commands again**, which the app's `README.md` says. Do not write the address itself into any committed file.
- If a commit was already made with the wrong identity, stop and tell the owner. A fix (`git commit --amend --reset-author`, or a rebase of the commits not pushed yet) needs the owner's yes. A commit that is already pushed stays as it is unless the owner decides otherwise.
- Without `--todo-area` nothing of the app needs the store, a token or the owner's branch names.

## 3. What the script leaves to do

- **The remote repository** is the owner's to create. `--remote` adds it as `origin`; nothing is pushed. `.gitmodules` records `--engine-url` as it was given: change a local path before the repository is shared (`git submodule set-url engine <url>`).
- **The game branch**, on a PC with a name (section 1), at the commit the pointer records: `git -C engine switch -c <area>/<user>/<pc>`.
- **`THIRD_PARTY_NOTICES.md`**, when the app gets libraries, fonts or assets of others: the tables of the engine's file of the same name, paths relative to the app root; the release build adds its rows to the engine's in `THIRD_PARTY_NOTICES.txt` next to the executable. A row marked `ships on the web` goes into a web page's file only (`<App>.notices.txt`). A server program (`be_add_headless_executable`) takes the table into `<Target>.notices.txt` next to it. `python3 engine/CI/scripts/check_third_party_notices.py --root .` checks it when the app has the engine's tree layout (`external/`, `src/Modules/`), otherwise `engine/CI/scripts/third_party_notices_bundle.py verify` on the built file does.
- **A prototype** made on a web editor page: export its edits (File > Export Changes), then `python3 engine/tools/webedit/apply_edits.py <zip> --as-app Bagi<Name> --dry-run`. A file the template already wrote (`config/SceneConfig.xml` above all) is a conflict: delete it first, then run without `--dry-run`. The template's test clicks the template's own scene, so it goes or is rewritten with that scene. The skill [`script-port`](.claude/skills/script-port/SKILL.md) has the steps, and moves the mechanics that took off from scripts to C++.

## 4. `.claude/`: the shared skills and the app's rules

The skills and agents are **one copy, in the engine**. The script links them into the app; it does not copy them: `build`, `clang-format`, `strip-pch-includes`, `content-edit` and `script-port`, and with `--todo-area` also `todo-loop`, `todo-merge`, `todo-add`, `todo-db`, `sync` and the agents `todo-architect`, `todo-classifier`, `todo-developer` and `todo-reviewer`. Another skill is linked the same way (`ln -s ../../engine/.claude/skills/<skill> .claude/skills/<skill>`).

The links work only with the submodule initialised. Change a skill in the engine repository, never through the link in an app. Where Windows refuses symbolic links, git's index holds them and the tree holds text files: switch Developer Mode on and run `CI\setup_venv.bat`. `content-edit` also needs the engine's MCP server, registered once per machine (the app's `README.md`).

The rules are the app's own files, which the script writes and the app keeps true: `.claude/rules/build-project.md`, and with a todo area `todo-project.md` and `engine-and-todo.md`. Their headings are those of the engine's files, because the shared skills read them. No glob of the `paths:` of `todo-project.md` may match the skills' files: one over `.claude/skills/todo-*` loads the whole file when the loop reads `SPEC.md`.

`.claude/settings.json` is a copy of the engine's, so the app may add settings of its own; the logic of its hooks is a script of the engine and comes with `Update engine`. `.claude/settings.local.json` (permissions) is per machine and git-ignored. A useful start: allow `cmake`, `ctest`, `git switch/add/commit` and deny `git push`.

## 5. The todo store

The entries, plans and reviews of every area live in the todo store, the service of the owner's BagiTodo; `engine/tools/todo/` holds only the loader of its CLI ([tools/todo/CLAUDE.md](tools/todo/CLAUDE.md)). Nothing of it is in git. The app gets an area of its own.

The store holds only the todo entries, their plans and reviews. An app made from a clone configures, builds, tests and measures with no store, so the token of section 0 and this section may come later ([tools/todo/CLAUDE.md](tools/todo/CLAUDE.md), "Without the store"). An app that was made without `--todo-area` takes the files of `engine/tools/newapp/template/todo/` and the links of section 4 by hand.

1. `.env` (git-ignored), with the keys of `.env.example`: the address of the service and the app's own token, limited to its areas (the app's and `engine`), both from the owner. Do not print the token or write it anywhere else. `WORKER_TODO_API_TOKEN` is only for worker folders ([tools/todo/CLAUDE.md](tools/todo/CLAUDE.md), "Workers").
   A person the owner approved in BagiTodo needs no `.env`: `python3 engine/tools/todo/todo.py login https://<todo address>` (the address from the owner) saves a sign-in for the machine ([tools/todo/CLAUDE.md](tools/todo/CLAUDE.md), "A new contributor"); a `.env` with `TODO_API_URL` still comes first. `CI/setup_venv.*` offers this `login` at the end of its run.
2. `python3 engine/tools/todo/todo.py ping` must answer.
3. The area is the owner's step in the store (with the token that may reach it). Check it is there:
   ```bash
   python3 engine/tools/todo/todo.py area list
   python3 engine/tools/todo/todo.py list --area <area>     # empty at first
   ```
4. The first entries go in with `/todo-add` (or `todo.py add <id> --area <area> ...`), not as files. Plans and reviews are never committed (`todo.py plan get` / `put` refuse a path inside a git work tree).

## 6. Build and check

```bash
CI/setup_venv.sh                               # Windows: CI\setup_venv.bat; runs the engine's, the venv is engine/.venv
cmake --preset macos-debug                     # cmake --list-presets=build
cmake --build --preset macos-debug
ctest --preset macos-debug
```

- Release path: the sources stay XML; build the release preset, run `<Name>Cook` (`engine/src/Modules/BECore/Cook/CLAUDE.md`) and ship `cooked/<Name>/layer*/config` in place of `config/`.
- `ctest --preset <p>` runs 8 tests at once, so the app's own tests must be safe side by side (`engine/.claude/rules/tests-module.md`).
- `python3 engine/CI/scripts/check_session_hook.py --root .` exits 0: `.claude/settings.json` holds the engine's SessionStart hook.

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

**An APK with the editor** (optional, for the people who check a build on a phone and change a value in it): the same app built with preset `android-editor`, under its own package id and label, so it installs beside the player APK and is signed with the same key. Add two jobs beside the player's: a build `${python} engine/tools/mobile/apk_target.py --target Bagi<Name> --editor --area <area> --no-tests` whose artifact is `build/android-editor/apk/Bagi<Name>Editor.apk`, and a publish `${python} engine/tools/mobile/apk_target.py --target Bagi<Name> --editor --publish <name>-android-editor --publish-file --area <area>` with the same gate, tests job and `env` as the player's publish, its `TODO_PUBLISH_FILE` the editor build's artifact. The page `<name>-android-editor` on the site is the owner's step. It is for approved accounts only, like every app page: whoever has this APK can change the content it runs with.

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

- The script stages everything and commits nothing: once the identity of section 2 is checked, `git commit -m "Start Bagi<Name>"`. Then `git switch -c <user>/<pc>`: the app's own PC branch, from `main` (section 1).
- Before you say the work is done, check `git log --format='%an <%ae>'` in the app **and** in `engine/` (for any engine commit made during the setup). Every line must show the identity the owner gave.
- The agent never pushes and never creates remote repositories. It does not move `main` of the engine or of the app (that is the owner's `/sync`) and does not run `todo.py area set` without the owner.
- Later the pointer of `engine/` moves only as a commit of its own: by `todo-merge` after an engine branch is merged into the game branch, or by the app's `/sync engine` (`Update engine: <version>`).
- Before `Update engine`, with `engine/` on the new commit, `python3 engine/tools/changelog/changelog.py breaking --since pointer --repo engine` lists what the move breaks for the app, each with its `Adapt:` line and migration step (`engine/tools/changelog/CLAUDE.md`).

## What stays in the engine

Nothing in the engine names an app: no code, CMake or config, and there is no `games/` folder ([CLAUDE.md](CLAUDE.md), "Engine and apps"). An app's only trace in the engine is its game branches `<area>/<user>/<pc>` on origin (section 1). When the app needs something from the engine, that is an entry of the area `engine`, worked from the app's checkout in a branch `todo/<user>/<pc>/<id>` of `engine/`, cut from the game branch.
