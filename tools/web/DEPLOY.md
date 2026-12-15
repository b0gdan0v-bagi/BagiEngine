# Deploying a web build

`build_and_deploy.py` builds a game for the web, packages it and uploads it to a Railway service or to a page of a site ("A site page"). Two ways to start it: by hand in a working copy, and by a named **target** (`--target`), which builds in a checkout of its own at `origin/<base>` and is what an agent of the studio page starts. A third way is a job of the CI: `web_target.py` builds a target's package in the worktree the job gets and later publishes that same file (pipeline `demo` of `pipelines.toml`; "A build that is kept", "Publish of a kept build"). Nothing in the tests or the loop deploys anything.

## A hand run

It works from the root of a project that has the web presets (the engine, or a game that carries it as `engine/`; `--source-dir` names another). It needs the Emscripten SDK (`python CI/scripts/setup_emsdk.py` installs it once per machine, about 2 GB; the presets find it), and for `--deploy` the Railway CLI logged in (`railway login`, `railway link`), or `RAILWAY_TOKEN`; the script writes no secret and reads the variables of a service only for an editor page ("The editor page"). Defaults: the page in `<source>/build/<preset>/bin` (a single-thread preset's own: its libraries lack `-pthread`), the package in `<source>/dist` (in the engine's `.gitignore`; a game adds it to its own), the staging in `<source>/build/web-deploy`. The staging is emptied first (only inside `<source>/build`; another `--stage-dir` must be empty or absent, else exit 2) and then holds only `Dockerfile`, `serve.py` and a fresh copy of `dist/` without the folders that hold `bagi-package.txt` (packages of `tools/export`); `railway up` gets it with `--path-as-root`, so it never uploads a linked parent such as the engine root. `--single-thread` adds `-single-thread` to the preset name and packages that `build/<preset>/bin` (`--build-dir` wins) with `--single-thread`. Exit 2: the SDK is missing (also with `--dry-run`; the line says to run `setup_emsdk.py`), `--deploy` finds no `railway` on PATH, a program cannot start or the staging fails.

**The gate:** `--deploy` stops before the build unless HEAD of the source has a green full test run and the tree is HEAD (`tools/alltests/CLAUDE.md`); `--skip-alltests` deploys anyway and says so, `--dry-run` only reports it. A hand run never starts the tests: it refuses and says how to start them.

By hand without the script: `cmake --build --preset macos-release --target BagiStressCook` (the page has no shader tools: a desktop build cooks them), `cmake --preset web-release -DENGINE_WEB_SHADER_DIR=build/macos-release/cooked/BagiStress`, `cmake --build --preset web-release --target BagiStress`, `package.py build/web-release/bin dist`, `serve.py --root dist` (http://localhost:8080). Single-thread: the preset `web-release-single-thread`, `package.py build/web-release-single-thread/bin dist-single --single-thread`, `serve.py --root dist-single`. A threaded page over plain `http://` from a host other than `localhost` is never isolated: use `localhost` or https. The Railway service is made once (`railway add --service bagi-web`, a domain, `railway link`); its settings (Dockerfile, `/healthz`) are the game's Railway IaC partial (BagiMahjong: `web/.railway/railway.ts`). To close it: `railway variables --service <name> --set BASIC_AUTH_USER=<user> --set BASIC_AUTH_PASSWORD=<password>` and redeploy (the server reads them at start).

## Targets: `<project>/web/targets.json`

`--target NAME` reads the file next to the game's `web/app.json`, from the project that runs the script (not from the fetched checkout: the name is refused before any network use). The engine ships three, all pages of the engine's site for the editor page of its demo scene (`tools/demo/CLAUDE.md`): `engine-demo`, `engine-workplace` and `engine-demo-preview` ("Channels"); a game owns its own file. A target is of one of two kinds: a **Railway service** (`service` and `address`) or a **page of a site** (`site` and `page`); keys of both kinds in one target are refused.

```json
{"format": 1, "targets": {
  "mahjong-editor": {"game": "BagiMahjong", "preset": "web-editor", "service": "studio-mahjong", "address": "studio-mahjong.bagiz.dev"},
  "engine-demo": {"game": "BagiDemo", "preset": "web-editor", "site": "engine.bagiz.dev", "page": "demo"}}}
```

- **Required in both kinds:** `game` (`[A-Za-z0-9_]+`, the CMake target), `preset` (`web-[a-z0-9-]+`; a `-single-thread` suffix keeps its meaning). **A Railway service:** `service` (`[a-z0-9][a-z0-9-]*`, the Railway service), `address` (a lower-case host name: no scheme, port or path). **A site page:** `site` (a host name like `address`), `page` (`[a-z0-9][a-z0-9-]*`, a page the site lists). **Optional:** `base` (the branch the checkout is cut from, default `main`), `area` (the todo area passed to `alltests.py --area`, default `engine`), `release` (`true`: releases only, "Publish of a kept build"; a JSON boolean, default false), for a site page `access` (`open`, the default, `approved`, or `owner`: "A site page", "An owner's preview page"), and `smoke`, the options of `web_target.py --smoke` (`{"expect": [...], "allow": [...], "click": false, "edits": true}`: console patterns that must appear and error-level ones that are allowed, one line each, not starting with `-`, whether check 3 clicks, and whether the smoke adds `--edits`, check 11 of the edit layer, which needs a page built with the editor, a `web-editor` preset, and `git` on the machine for its apply step; every key optional). A Railway service may add `project` (the project's id, a UUID) with `environment` (a name that cannot start with `-`), both or neither: they go to every `railway` command of a hand deploy and of a Publish as `--project` and `--environment`, except when `RAILWAY_TOKEN` is set, since a project token carries its own. Target names are `[a-z0-9][a-z0-9-]*`.
- **Strict on purpose:** unknown keys, duplicate keys, a file over 64 KiB and any value that does not match its pattern are exit 2 before anything runs. Every value reaches a command as one argument, never through a shell, and none can start with `-`.
- **`--target` takes no free options.** `--game`, `--preset`, `--service`, `--single-thread`, `--build-dir`, `--app`, `--dist`, `--stage-dir`, `--skip-alltests` and `--alltests-results` together with it are exit 2: the target is the whole description of a deploy, so whoever starts it cannot add arguments, and the gate cannot be skipped. Allowed: `--deploy`, `--dry-run`, `--source-dir`, `--status-file`, `--checkout-dir`. `--target` implies `--fetch`.
- A dry run prints `target <name>: <game>, <preset>, <service>, <address>` (a site page: `<game>, <preset>, site <site>, page <page>`) and the steps; a site page's steps end with the lines of "A site page" only with `--deploy` (`--target <name> --deploy --dry-run`): without it a dry run prints the git and build steps and no upload lines.

## Channels

One build of pipeline `demo` (the tar of job `web`) goes to three pages of the engine's site:

| Page (target) | Who opens it | What gets to it |
|---------------|--------------|-----------------|
| `demo` (`engine-demo`) | everybody | a release commit of `main` (tag `v<X.Y.Z>`) that passed the gate `try` and the tests; job `publish-web` skips the others |
| `workplace` (`engine-workplace`) | approved accounts | every commit of `main` that passed `try` and the tests; job `publish-workplace` |
| `demo-preview` (`engine-demo-preview`) | the owner | every build of `main`, untested, to be tried at `try`; job `preview` |

The site owns the list of its pages and the rule of each (`service/pages.py` of its repository): a page `workplace` is a commit there, and until it is deployed `publish-workplace` fails with 404.

The workplace's host is the one meant to take problem reports, but the site does not take reports yet: the page shows "Report a problem" only where the host says so with `X-Bagi-Report` (`CLAUDE.md`, "Problem reports"), and until the site's side is done (an entry of area `enginesite`) no host sends it, so no page shows the button.

## The checkout (`--fetch`, implied by `--target`)

The build runs in a **detached git worktree of the project's repository** at `origin/<base>`, not in the owner's working copy, so the page and the server (`package.py`, `serve.py`, `Dockerfile`) of one commit travel together. Where: `~/.cache/bagi-web-deploy/<repository>/checkout` (`BAGI_WEB_DEPLOY_HOME` moves the parent; `--checkout-dir` names another folder). It is a worktree rather than a clone so that one fetch updates both and the `alltests` results file (keyed by the folder of the main checkout) is shared: a commit green by `/alltests` is green here.

- **The only git commands** (`deploy_checkout.py`, each printed before it runs): `fetch --quiet origin +refs/heads/<base>:refs/remotes/origin/<base>` in the project, `rev-parse`, `worktree add --detach` (a new folder) or `checkout --force --detach` and `clean -fdq` (an existing one), then in the checkout `submodule sync --recursive` and `submodule update --init --recursive --force`. **Never** a push, a pull, a merge, a reset, a branch switch, `clean -x` or `--remote`: the engine submodule stays at the commit the game records. The project's own branches, index and working tree are not touched; ignored files in the checkout (`build/`, the venvs) survive `clean`, which makes the second run fast.
- A folder that is not a worktree of the same repository is refused and kept (exit 2). The checkout is the project of the run: `build/`, `dist/`, `web/app.json` and the staging are its own, the tool files come from its engine (`<checkout>/engine` when it holds `tools/web/package.py`, else the checkout), and the engine's own `setup_emsdk.py` is the first build step: it installs the version that engine pins when the machine lacks it, and does nothing otherwise.
- One run at a time: a lock file `deploy.lock` next to the checkout; a second run is **refused** at once (exit 2, the pid of the first), it does not wait.
- `--dry-run` prints the git commands with `<origin/<base>>` for the commit and runs none.

## The gate in checkout mode

**A release target** (`release: true`, "Publish of a kept build") is asked first: `--target NAME --deploy` stops right after the fetch (exit 2, the status file `failed` at stage `fetch`) when the commit of `origin/<base>` has no tag `v<X.Y.Z>`, before the tests and the build. The checkout is a worktree of the project's repository and shares its tags, and git's fetch of the base brings the tags origin has on it. A run without `--deploy` does not ask; a dry run says the tag is asked after the fetch.

With `--deploy` the commit of the checkout needs a green full test run. When the results file has none (or a non-green one), the run starts `<checkout engine>/tools/alltests/alltests.py --repo <checkout> --commit <sha> --area <area>` itself (stage `tests`, printed), asks the gate again and goes on only on green. Red stops before the build, exit 2, with `alltests is red for commit <sha> (failed: A, B)`; an `alltests.py` that exits 1 (an error, nothing recorded) is exit 2 with its code. A green record already there starts nothing. An uncommitted change in the checkout is refused without a run (a clean checkout is the contract, a dirty one a bug). A dry run says `alltests gate: asked after the fetch, on origin/<base>`.

`--fetch` by hand (without a target) with `--skip-alltests` keeps the old gate and starts no tests. **`--fetch` with `--alltests-results` is unsupported:** `alltests.py` always records into its own default results file, so a run that looks for another file ends with "no result"; leave the option out.

## The status file (`--status-file FILE`)

A JSON object rewritten whole, through a temp file and `os.replace`, at every change; a dry run and a run without the option write nothing. A file that cannot be written is reported once on stderr and does not stop the deploy. Nothing from the environment is written.

```json
{"format": 1, "target", "stages": ["fetch","tests","build","package","deploy"], "stage", "state": "running|done|failed",
 "commit", "engineCommit", "service", "address", "url", "answer", "failedTests", "error", "startedAt", "updatedAt"}
```

- `stages` lists what this run goes through: `fetch` only in checkout mode, `tests` there with `--deploy` (and no `--skip-alltests`), `deploy` only with `--deploy`; configure and build are stage `build`, `package.py` is `package`, the staging and `railway up` are `deploy`.
- `state: failed` carries the `stage` it stopped in and a one-line `error` (and `failedTests` after a red run). **`done` at the stage `deploy` means `railway up --detach` accepted the upload, not that the page is live;** `url` is `https://<address>`, set from the target. **For a site page** `done` means the site answered 200 and has switched the page; `service` is null, `address` is the site, `url` is `https://<site>/<page>/` and `answer` is the site's JSON object (only its documented keys `page`, `game`, `threads`, `editor`, `commits`, `uploadedAt`, `bytes`; null otherwise).

## A site page

A target with `site` and `page` sends the package to the site's `PUT https://<site>/api/v1/builds/<page>` (the contract is the site's `docs/builds.md`; `site_upload.py`). The gate, the fetch, the build and the packaging are those of every target; the Railway CLI, the staging and the access check of "The editor page" are not used, because the site owns the rule of the page. The skill `deploy-editor` runs this on the owner's word.

- **The upload:** the package folder becomes one uncompressed tar made with `tarfile` (files at its root; no `._*` or `.DS_Store`; a link or another kind of file is refused), in a temp folder that is removed in every case. The run prints the files, bytes and sha256, the `PUT` line and the site's answer. The body is streamed with a known `Content-Length`; the timeout counts each socket operation (`UPLOAD_TIMEOUT_SECONDS` of `site_upload.py`), not the whole upload. A redirect is not followed, so the token goes only to the site named by the target.
- **The access:** the upload names the rule the target expects in `X-Expected-Access` (`open`, `approved` or `owner`, the target's `access`). The site owns the rule of a page (`service/pages.py`) and refuses (422) an upload whose expected rule differs, so a closed game never goes up to an open page because one side was written wrong; a site that does not know the header ignores it. An APK of `tools/mobile/apk_target.py` goes to `PUT /api/v1/apps/<page>` with `approved` (`tools/mobile/CLAUDE.md`, "Build targets"); a macOS app zip of `tools/export/app_target.py` goes to the same path, `application/zip`, `approved`.
- **The token** is `ENGINE_SITE_UPLOAD_TOKEN` in the environment, else in `<project>/.env` (the project that runs the script, not the fetched checkout; when the project is a linked worktree, such as a CI job's clean worktree, its main checkout's `.env`, `site_upload.main_checkout`; `.env.example` has the block). A real `--deploy` looks for it before the fetch and the build, since a build takes minutes; a dry run reads none and names the variable and the file. It goes into one header and is in no output, status file, error text or command.
- **The answers:** 200 is the switch (`done`). Otherwise exit 2 with the status and the site's `detail`: 400 the body or its sha256 is wrong; 401 the token is missing or not the site's; 404 the site has no such page (a commit in the site's `service/pages.py`); 408 the body stopped for 60 s; 409 another upload runs, try again; 411 no `Content-Length`; 413 above `BUILD_UPLOAD_MAX_MB` of the site; 422 the package does not agree with its `manifest.json` (the detail names the file); 503 the site has no token set; 507 its volume cannot be written. A broken connection, a timeout and a refused TLS name their error type only. **A 502, 503 or 504 and a connection that cannot be made or broke are tried again** (the site restarts when it is deployed), each time from the first byte on a new connection, after 5, 10, 20, 40 and 45 s (`RETRY_WAIT_SECONDS`, about two minutes); a line per try is printed, and after the last try the error of that try is the exit 2 text, with the count. The package goes by its sha256 and the site switches the page only when all of it arrived, so a second upload is safe. Any other status and a timeout stop at once.

## The editor page

`--preset web-editor` (by hand or in a target) builds the page with the editor and packages it into `<source>/build/web-editor-dist`; `dist/` is not touched. It is a debug build: tens of MB of `.wasm` (`CLAUDE.md`, "The package").

```bash
python tools/web/build_and_deploy.py --game BagiDemo --preset web-editor
python tools/web/serve.py --root build/web-editor-dist --host 127.0.0.1      # this machine only, http://localhost:8080
python tools/web/build_and_deploy.py --game BagiDemo --preset web-editor --deploy --service <editor service>
```

- **Set the access first** (`ACCESS.md`): Basic, or sign-in with `SIGNIN_ALLOW`, on a service of its own. A hand `--deploy` without `--service` is exit 2, also with `--dry-run`; a package that says `editor` under another preset name needs `--service` too.
- **The question:** after the build and before the staging the script runs `railway variable list --service <name> --json` where `railway up` will run (the same project and environment: linked, or the target's) and applies the rule of `serve.py` to the answer. No door, settings the server would not start with, a failed command or an answer that is not a JSON object of strings: exit 2, nothing staged or uploaded. A variable the CLI does not return (sealed) counts as unset. `--dry-run` says that the question would be asked and asks nothing; `--skip-alltests` skips the test gate only.
- The test gate is the one of the release page.

## Commits in the manifest

`package.py --commit NAME=SHA` (repeatable; `NAME` `[a-z][a-z0-9-]*`, `SHA` 7 to 64 lower-case hex digits) writes `commits: {name: sha}` into `manifest.json`; without the option the key is absent. The deploy script passes `engine` (HEAD of `<project>/engine` in a game, else of the project) and `game` (HEAD of the project; the same sha in the engine) whenever git answers for a folder that is the top of a repository, so a reader of the deployed `manifest.json` can say "outdated" by comparing them with `origin/<base>`. `serve.py` ignores the key (of the manifest it reads `threads` and `editor`).

## A build that is kept (`web_target.py`)

`web_target.py --target NAME` is the build command of the job `web` of pipeline `demo` of `pipelines.toml` (the target `engine-demo`): it makes the package and leaves it as one file, and uploads nothing. Run it in the root of the project (`--root` names another folder). Exit 0, 1 (one `error:` line) or 2 (a bad argument); `--dry-run` prints the target, the SDK, the commands and the tar, runs and writes nothing and reads no secret.

- **What it reads:** the target of `<root>/web/targets.json` (the game, the preset, the area of the test run) and the folder as it is: no fetch and no checkout of its own.
- **The SDK** is the machine's, in the folder of the version this engine pins, as the presets find it; when it is not installed, the engine's `setup_emsdk.py` installs it there first (about 2 GB, once per machine), and the line says so. A Python the SDK brought goes to the configure and the build as `EMSDK_PYTHON`. The folder is outside every worktree, so the `git clean -ffdx` of a CI job's worktree never reaches it.
- **The shaders** are cooked first by this OS's release preset (`cmake --preset <host>`, `cmake --build --preset <host> --target <Game>Cook` in the worktree: `shader_cook.py`; a host with none stops the run before anything is removed) and the configure gets `-DENGINE_WEB_SHADER_DIR=<worktree>/build/<host>/cooked/<Game>`; `--shader-dir <folder>` takes a cook that exists and runs none. `build_and_deploy.py` has the same option and the same step.
- **The venvs** of the main checkout are linked into a worktree before the configure, as `alltests` does, and after the tree's state is read: such a link can itself show as a change of the submodule.
- **What it leaves:** an earlier tar and package folder of the target go first; `package.py` writes `build/web-target/<name>-dist` (never `dist/`) and `build/web-target/<name>.tar` holds its files, written under a temporary name, with the count, bytes and sha256 printed. A failed step leaves no tar. A tree with uncommitted changes records **no commits** in the manifest, and the run says that such a package cannot be published.
- **`--smoke`:** after `package.py` and before the tar, the browser smoke (`tests/web_smoke.py`) runs on the package with the target's `smoke` options, under the Python of the machine's Playwright venv (`CI/scripts/setup_web_venv.py`, `tests/CLAUDE.md`, "The browser smoke"), which the run installs before the build when it is missing; a venv inside a checkout does not count. A setup that fails stops the run before the build; a failed smoke, or one that skips (77: Playwright or the browser missing), leaves no tar, so nothing later in a pipeline gets a page that did not start. The web job of pipeline `demo` passes it, so its browser also runs check (11) on `engine-demo`; the publish jobs do not (they are the command plus `--publish-file`).
- **The end:** the full test run of HEAD starts in the background (`tools/alltests/publish_gate.py`, the target's `area`; none on a `todo/` branch; a run that cannot start is one line, not a failed build; `--no-tests` starts none, for a pipeline that has the run as a job), and the last line is `BUILD_VERSION=<commit count>-<short sha>`.

## Publish of a kept build (`web_target.py --publish-file`)

`web_target.py --target NAME --publish-file [TAR]` is the command of the jobs `preview`, `publish-workplace` and `publish-web` of pipeline `demo`, which hand it the tar of the job `web` through `TODO_PUBLISH_FILE`, `TODO_BUILD_BRANCH` and `TODO_BUILD_SHA` in their `env`; without a path it takes `TODO_PUBLISH_FILE`. It sends exactly that tar: nothing is built or fetched, no venv is linked, and it writes only under `build/`, so the tree stays clean for the gate. Exit codes as the build; the last line of a success is `published: <url>`.

**The refusals**, cheapest first, all before the gate, which may take most of the time limit of the job:

1. the target; the tar is a file; `TODO_BUILD_TARGET`, when set, is the target; the branch (`TODO_BUILD_BRANCH`, else the checked-out one) is no `todo/` one; for a target with `release`, HEAD of this folder carries a release tag (below);
2. `manifest.json` of the tar names the target's `game` and, as `commits`, exactly those of HEAD of this folder and of its engine, so a build of another commit, or of a tree with uncommitted changes, never goes out under a green commit;
3. the credential of the destination (below);
4. the gate (`tools/alltests/publish_gate.py`): HEAD is `TODO_BUILD_SHA` (when set); a commit without a result gets the full test run, started or waited for; a red result or a changed tree refuses. The tar's sha256 is taken first and must be the same after the gate.

**A release target** (`release: true` in the target) takes only a commit that carries a tag `v<X.Y.Z>`, annotated or lightweight, as `/sync` makes them. The tag has to be on the very commit, and the tags are those of the local repository: nothing is fetched, so a machine that did not run `/sync` fetches them first. Without one the publish is refused before any token is read or test asked; `--skip-unreleased` (a publish only) makes it exit 0 instead, print `skipped: ...` and send nothing, which is how a pipeline job passes over the commits that are no release. A skip needs no tar and no token, but it still checks `TODO_BUILD_SHA` first, so a folder at the wrong commit fails.

**A site page:** the token of "A site page", from the environment or the main checkout's `.env`; the file goes up as it is, with the target's access. No Railway and no access check.

**An owner's preview page** (a site page with `access` `owner`, such as `engine-demo-preview`): the CI's gate sends the build there so the owner tries it before Approve, while the tests run, so step 4 keeps only `TODO_BUILD_SHA` and asks no test result: waiting for the full run would hold the gate as long as the tests. Steps 1 to 3 and the sha256 check stay, and the site refuses (422) the upload unless the page is the owner's, so an open page never gets an untested build this way. The pages that everybody sees are still published only behind the gate (pipeline `demo` of `pipelines.toml`).

**A Railway service:** `railway` is on PATH. `RAILWAY_TOKEN` comes from the environment, else from the main checkout's `.env`, and is handed only to the environment of the `railway` processes. Without one the machine's login is used: `railway whoami` has to succeed (`railway login`), and the project is the target's `project` / `environment`, else the one `railway status` finds linked to this folder (the CLI links per folder, so the worktree of a CI job needs its own `railway link`). What `whoami` and `status` print names the owner's account, so it is captured and dropped; one line says which credential is used. After the gate:

- an editor page (by the preset or the manifest) passes the access check of "The editor page";
- `build/web-deploy` is emptied, the tar is extracted into its `dist/` (only files and folders under plain relative names, else the whole tar is refused) and joined by `Dockerfile` and `serve.py` of this folder's engine;
- `railway up <staging> --path-as-root --no-gitignore --service <name> --detach` runs with stdin closed and a time limit.

**`published:`** means for a site page that the site answered 200 and switched it; for a Railway service only that Railway **accepted the upload**: the page is live when the deployment is up, which nothing here checks.

**`--publish-file --dry-run`** needs no tar: it prints the target, the tar it would take, what the release rule says of HEAD (with `--skip-unreleased`, that the publish would be skipped), what the gate says now (it starts and reports nothing), the destination and which variable and `.env` would be read. It reads no token, uses no network and writes nothing.

## What stays the owner's

The upload token of the site and its list of pages (`BUILD_UPLOAD_TOKEN`, `service/pages.py`, `BUILD_UPLOAD_MAX_MB` live in the site's repository), the Railway services and domains, `railway login` or `RAILWAY_TOKEN`, the project a Publish deploys to (the target's keys, the token's or a `railway link` of the publish folder) and the first `setup_emsdk.py` install on the machine that deploys, the game's own `web/targets.json`, and the studio hub's access to the page's `manifest.json` when the service is behind Basic or sign-in (`ACCESS.md`): it needs a credential for that read. One manual check once a targets file exists: `python tools/web/build_and_deploy.py --target <name> --deploy --dry-run`.
