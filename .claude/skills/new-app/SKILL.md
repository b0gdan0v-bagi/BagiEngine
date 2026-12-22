---
name: new-app
description: Sets up a new app repository on the engine together with the owner - asks the names, the licence, the remote and the commit identity, runs tools/newapp/new_app.py, cuts the owner's branches, connects the todo store and the CI jobs of an APK or a web page, and leaves the first commit to check. Use when the owner asks to make, start or set up a new app or game repository, says "new-app", "заведи новое приложение", "сделай новую игру", "создай репозиторий приложения".
---

# new-app

The person's side is [`NEW_APP.md`](../../../NEW_APP.md); this skill is what the agent adds on the owner's machine. Names: `<Name>` the app in CamelCase (`Chess`), `<area>` its id in the todo store in lower case (`chess`), `<repo>` the repository (`BagiEngine-<Name>`).

## 1. Ask first

Ask in one dialog and repeat the answers back before anything is written: `<Name>`, `<area>`, `<repo>`; the licence and the copyright holder (the script has no default); the remote URL (the owner creates the empty repository); the name and the email of the commits (passed to the script, never taken from the global config or another repository); whether the todo area and the app's token exist.

## 2. Run the script

```bash
python3 tools/newapp/new_app.py ../<repo> --name <Name> --license <mit|apache-2.0|beerware|proprietary> --holder "<holder>" \
    --engine-branch main --git-name "<name>" --git-email "<email>" --remote <url> --todo-area <area> --no-input
```

- `--engine-url` defaults to `origin` of this checkout, `--engine-branch` to its branch; name `main` unless the app needs engine work that is not on it yet. The template is taken from that branch.
- `--git-name` / `--git-email` set the identity in the app and in `engine/`, whose config is its own. The script prints both; if they are not what the owner said, stop.
- Without `--todo-area` the app needs no store, token or branch names, and section 4 is skipped.

## 3. Branches

The model (PC branches, the app branch `<area>/<user>/<pc>` of the engine, `main` as a showcase) is [`tools/sync/CLAUDE.md`](../../../tools/sync/CLAUDE.md), "The branch model". On a PC with a name:

- in `engine/`, at the commit the pointer records: `git -C engine switch -c <area>/<user>/<pc>`;
- after the first commit (`git commit -m "Start Bagi<Name>"`), in the app: `git switch -c <user>/<pc>`.

## 4. The todo store

The entries, plans and reviews live in the store, never in git ([`tools/todo/CLAUDE.md`](../../../tools/todo/CLAUDE.md)). Building and testing need none of it.

1. `.env` (git-ignored) with the keys of `.env.example`: the address and the app's token from the owner, limited to its area and `engine`. Never print the token or write it elsewhere. Or `python3 engine/tools/todo/todo.py login <address>` for a person the owner approved.
2. `python3 engine/tools/todo/todo.py ping` answers; `area list` shows `<area>` (creating it is the owner's step).
3. First entries with `/todo-add`.

An app made without `--todo-area` takes `engine/tools/newapp/template/todo/` and the todo skill links by hand. The rules files the script writes (`build-project.md`, `todo-project.md`, `engine-and-todo.md`) keep the engine's headings, because the shared skills read them; no glob in `paths:` of `todo-project.md` may match `.claude/skills/todo-*`.

## 5. CI jobs (only when asked)

- **An APK:** the owner's key and the jobs of `engine/tools/mobile/CLAUDE.md`, "Build targets", "An app's jobs". The site page `<name>-android` is the owner's step.
- **A web page:** a target in `web/targets.json` with `"area": "<area>"` and jobs as the engine's pipeline `demo` has them: `${python} engine/tools/web/web_target.py --target <name>-web --no-tests` (artifact `build/web-target/<name>-web.tar`), the tests job `${python} engine/tools/alltests/alltests.py --repo . --area <area> --main-checkout --commit ${sha} --wait --show-output` (`branches = ["main"]`), and `web_target.py --target <name>-web --publish-file` behind the owner's gate and the tests, with `TODO_PUBLISH_FILE`, `TODO_BUILD_BRANCH`, `TODO_BUILD_SHA` in its `env` (`engine/tools/web/DEPLOY.md`, "Targets: `<project>/web/targets.json`", "Publish of a kept build"). The destination, the secrets in the main checkout's `.env` and `build/` in `.gitignore` come first.
- **The editor in a browser** goes to a service of its own with its access set before the first deploy (`engine/tools/web/ACCESS.md`; `engine/tools/web/DEPLOY.md`, "The editor page"); the scripts refuse otherwise.

## 6. Before saying it is done

- `ctest --preset <p>` is green, and `python3 engine/CI/scripts/check_session_hook.py --root .` exits 0.
- `git log --format='%an <%ae>'` in the app and in `engine/` shows only the identity the owner gave; a wrong one is reported, and fixed only on the owner's yes.
- Nothing is pushed and no remote repository is created; `main` of either repository is the owner's `/sync`, `todo.py area set` is the owner's.
