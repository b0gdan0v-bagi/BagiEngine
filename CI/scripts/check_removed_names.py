#!/usr/bin/env python3
"""Holds the names that the rename of the engine's "game" (the product a repository ships) to "app" removed, and prints them as a table.

A branch or an app made before the rename merges cleanly and brings an old name back, which a build notices only for some of them: a
flag, a config key, a string on the wire or a file name is read by nobody and fails in silence. So every removed name is a row, `ROWS`,
and a tracked file (its text and its path) that holds one is a finding.

    python3 CI/scripts/check_removed_names.py --root .     # the check (ctest BagiRemovedNames)
    python3 CI/scripts/check_removed_names.py --table      # the rename table a game follows, as markdown

A row is the old name, the new one, a pattern and the paths that may keep the old name, each with its reason. A row whose old name no
pattern can tell from the word itself (a key `game`) has none and is in the table only. A path that ends with `/` is a folder. An
allowed path with no hit is a finding too: the list does not outlive its need. Every pattern must match only text that holds "game"
in some case, which is what lets a file without it be skipped. The word itself is no finding: a real game and a mechanic (a seated
game, `tools/rooms`) keep it.

Scanned: `git ls-files`, so an untracked file is not seen; `SKIPPED` names what keeps old names by design. Exit code 0 when clean, 1
with findings, 2 on a bad argument or when git cannot list the files. Standard library only.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import Iterable, Optional

EXIT_OK, EXIT_FINDINGS, EXIT_ERROR = 0, 1, 2

VENDORED = ("external/",) + tuple(
    f"src/Modules/{name}/" for name in ("EABase", "box2d", "JoltPhysics", "Luau", "fmt", "imgui", "pugixml", "RmlUi", "stb", "dr_libs", "tracy", "basisu")
)
# History, the migration that has to know the old names (with its tests and fixtures) and the check itself.
SKIPPED = VENDORED + (
    "changelog/",
    "CHANGELOG.md",
    "src/Modules/BECore/Migrate/Steps/",
    "tools/migrate/",
    "CI/scripts/check_removed_names.py",
    "CI/scripts/tests/test_check_removed_names.py",
)
SKIPPED_PATTERN = re.compile(r"tests/BECore/Migrat\w*Test\.cpp")

WIDE_NOTES = (
    "The control protocol is version 2: a client that names an old method, key, error code or root is refused.",
    "The content format is version 9: after the engine update run `python3 engine/tools/migrate/migrate.py <app folder>`; "
    "it rewrites the app's XML and `.jsonl` files and renames the files it knows.",
    "Registered type names follow the C++ ones (`list_types`, `describe_type`, `schema`, Luau stubs).",
    "Nothing has an alias: CMake ignores an argument it does not know, so a left-over `GAME_ROOT` or `GAME` changes a build without a message.",
    "The module `Games` and `tools/web/web_game.py` were renamed with no forwarding header and no old target: "
    "a left-over `GamesModule` or `<Games/...>` breaks the build of an app.",
)


@dataclass(frozen=True)
class Row:
    old: str
    new: str
    pattern: Optional[str] = None
    allowed: dict[str, str] = field(default_factory=dict)


@dataclass(frozen=True)
class Finding:
    path: str
    line: int
    message: str


def code(names: Iterable[str]) -> str:
    return ", ".join(f"`{name}`" for name in names)


def names(old: str, new: str, allowed: Optional[dict[str, str]] = None) -> Row:
    """Whole identifiers, both sides space separated."""
    words = old.split()
    pattern = r"(?<![A-Za-z0-9_])(?:" + "|".join(re.escape(word) for word in words) + r")(?![A-Za-z0-9_])"
    return Row(code(words), code(new.split()), pattern, allowed or {})


def flag(old: str, new: str, allowed: Optional[dict[str, str]] = None) -> Row:
    return Row(code([old]), new, re.escape(old) + r"(?![\w-])", allowed or {})


def text(old: str, new: str, pattern: Optional[str] = None, allowed: Optional[dict[str, str]] = None) -> Row:
    """A row whose cells are written as they are in the table."""
    return Row(old, new, pattern, allowed or {})


ROOMS_GAME = "a seated game of the room server, a mechanic that keeps the word"
MIGRATION = "the migration names the file it renames"

ROWS: tuple[Row, ...] = (
    # C++
    # A folder called Games is a real one (test data holds some), so the bare word is no hit: only the forms that name the module
    text("module `Games`: `GamesModule`, `<Games/...>`, `src/Modules/Games/`", "`Apps`: `AppsModule`, `<Apps/...>`, `src/Modules/Apps/`",
         r"(?<![A-Za-z0-9_])GamesModule(?![A-Za-z0-9_])|Modules/Games(?![A-Za-z0-9_])|(?:<|`|src/)Games(?:/|`)"
         r"|(?<![A-Za-z0-9_])Games/(?:CLAUDE\.md|(?:App|IApp|IControllableApp|ISeatedGame|Replay|Seated|SessionRecorder)\w*)"),
    names("IGame", "IApp"),
    names("IControllableGame", "IControllableApp"),
    # `BECore/GameManager/` (the folder of CoreManager) keeps its name
    text("`GameManager`", "`AppManager`", r"(?<![A-Za-z0-9_/<])GameManager(?![A-Za-z0-9_/])"),
    text("`GameControl*`, `RegisterGameControl`", "`AppControl*`, `RegisterAppControl`", r"(?<![A-Za-z0-9_])(?:Register)?GameControl\w*"),
    text(
        "`GameListAnswer` and the other `Game*Answer`, `GameListedGame`, `GameStateWithExtra`",
        "`AppListAnswer`, `App*Answer`, `AppListedApp`, `AppStateWithExtra`",
        r"(?<![A-Za-z0-9_])(?:Game(?:Actions?|List|Switch|State|Version|RunUntil)\w*Answer|GameListedGame|GameStateWithExtra)(?!\w)",
    ),
    names("GameText", "AppText"),
    text("`GameEditorTools`, `GameTool*`", "`AppEditorTools`, `AppTool*`", r"(?<![A-Za-z0-9_])(?:Game(?:EditorTools|Tools|Tool[A-Z]\w*)|ActiveGameTools)(?!\w)"),
    text("`GameCommand*`, `GameEditor*`, `GamePanel*`, `ActiveGameSourceModel`", "`AppCommand*`, `AppEditor*`, `AppPanel*`, `ActiveAppSourceModel`",
         r"(?<![A-Za-z0-9_])(?:k?Game(?:Command|EditorCommands|EditorPanels|Panel)\w*|ActiveGameSourceModel)"),
    text("`NewGamePanel*`, `NewGameTemplateRow`", "`NewAppPanel*`, `NewAppTemplateRow`", r"(?<![A-Za-z0-9_])NewGame(?:Panel|TemplateRow)\w*"),
    names("GetGameName SetGame FindGame FormatGameActionLabel", "GetAppName SetApp FindApp FormatAppActionLabel"),
    names("GameRoot GetGameRoot SetGameRoot", "AppRoot GetAppRoot SetAppRoot"),
    names("kGameRootName kNoActiveGame MakeNoActiveGameError", "kAppRootName kNoActiveApp MakeNoActiveAppError"),
    names("GamesConfig DefaultGameConfig kGamesConfig", "AppsConfig DefaultAppConfig kAppsConfig",
          {"src/Modules/BECore/Migrate/MigrationRun.cpp": MIGRATION, "src/Modules/BECore/Migrate/CLAUDE.md": MIGRATION,
           "tests/BECore/DiskFullMigrationTest.cpp": MIGRATION}),
    names("defaultGame", "defaultApp"),
    text("`GamePause`, `kGamePause`", "`PlayPause`, `kPlayPause`", r"(?<![A-Za-z0-9_])k?GamePause\w*"),
    names("kGamePlay kGameStep kGameTimeScale", "kPlayPlay kPlayStep kPlayTimeScale"),
    names("GameWidgetsConfig kGameWidgetsConfig", "PlayWidgetsConfig kPlayWidgetsConfig",
          {"src/Modules/BECore/Migrate/MigrationRun.cpp": MIGRATION, "src/Modules/BECore/Migrate/CLAUDE.md": MIGRATION}),
    text("`RunMode::Game`", "`RunMode::Play`", r"RunMode::Game(?!\w)"),
    text("`MemTag::Game`", "`MemTag::App`", r"MemTag::Game(?!\w)"),
    text("`EditorCommandCategory::Game`", "`EditorCommandCategory::App`", r"EditorCommandCategory::Game(?!\w)"),
    text("`EditorDocumentScope::Game`, `ParticlePresetOrigin::Game`, `FieldHelpFile::Game`, `FieldHelpSource::Game`",
         "the same enums' `App`", r"(?:EditorDocumentScope|ParticlePresetOrigin|FieldHelpFile|FieldHelpSource)::Game(?!\w)"),
    text("`BagiContentRoots::kGame`, `PackageLayout::kGameFolder`", "`kApp`, `kAppFolder`", r"BagiContentRoots::kGame(?!\w)|(?<![A-Za-z0-9_])kGameFolder(?!\w)"),
    text("`ReplayHeader::game`", "`ReplayHeader::app`"),
    # the control protocol
    names("list_games switch_game", "list_apps switch_app", {"tests/BECore/AppControlTest.cpp": "the case that the old method names are unknown"}),
    names("no_active_game NO_ACTIVE_GAME_CODE", "no_active_app NO_ACTIVE_APP_CODE"),
    names("unknown_game", "unknown_app", {
        "src/Modules/Rooms/": ROOMS_GAME,
        "tools/rooms/": ROOMS_GAME,
        ".claude/rules/rooms-protocol.md": ROOMS_GAME,
        ".claude/rules/rooms-records.md": ROOMS_GAME,
    }),
    names("gameType", "appType"),
    text("control root `game` (`root(\"game\")`, `\"root\": \"game\"`, `bind=\"game\"`)", "`app`",
         r"""(?<![A-Za-z0-9_])root\(["']game["']\)|["']root["']: ?["']game["']|root=["']game["']|bind=["']game["'.]"""),
    text("editor document scope `game`", "`app`", r"""["']scope["']: ?["']game["']|scope=["']game["']"""),
    text("control answers' key `game`", "`app`"),
    text("ArtGen preset source `game`, `kGameSource`, `SOURCE_GAME`", "`app`, `kAppSource`, `SOURCE_APP`", r"(?<![A-Za-z0-9_])(?:kGameSource(?:Name)?|SOURCE_GAME)(?!\w)"),
    text("`gameRoot` of `artgen_state`, `game_root`", "`appRoot`, `app_root`", r"(?<![A-Za-z0-9_])_?(?:gameRoot|game_root)(?![A-Za-z0-9_])"),
    # editor ids
    text("command and view ids `view.game`, `gamePanel.*`", "`view.app`, `appPanel.*`", r"view\.game(?!\w)|(?<![A-Za-z0-9_])gamePanel(?![A-Za-z0-9_])"),
    text("command ids `game.play`, `game.pause`, `game.step`, `game.timeScale`", "`play.play`, `play.pause`, `play.step`, `play.timeScale`",
         r"(?<![\w.])game\.(?:play|pause|step|timeScale)(?!\w)"),
    text("panel view paths `hasGame`, `gameName`", "`hasApp`, `appName`", r"(?<![A-Za-z0-9_])hasGame(?![A-Za-z0-9_])|panel\.gameName(?!\w)"),
    text("panel category `Game`", "`App`", r"category=\"Game\""),
    # CMake
    text("`be_add_game_*`", "`be_add_app_*`", r"(?<![A-Za-z0-9_])be_add_game_\w*"),
    names("be_game_notices_table", "be_app_notices_table"),
    text("`GAME_ROOT`, `GAME_WEB_ROOT`, `GAME_NOTICES` (also inside `BAGI_`, `BE_WEB_` and `ARG_` names)", "`APP_ROOT`, `APP_WEB_ROOT`, `APP_NOTICES`",
         r"(?<![A-Za-z0-9])\w*(?<![A-Za-z0-9])GAME_(?:ROOT|WEB_ROOT|WEB_WEB_ROOT|NOTICES)(?![A-Za-z0-9])"),
    names("BE_WEB_GAME_WEB_ROOT", "BE_WEB_APP_WEB_ROOT"),
    text("`GAME` of `be_link_content_roots`", "`APP`", r"be_link_content_roots\([^)\n]* GAME "),
    # Python and the tools
    names("GameSession GameProcess GameLaunchError", "AppSession AppProcess AppLaunchError"),
    names("launch_game quit_game selected_game find_game", "launch_app quit_app selected_app find_app"),
    names("game_log build_game_command add_game_arguments built_games", "app_log build_app_command add_app_arguments built_apps"),
    text("module `game_process`", "`app_process`", r"(?<![A-Za-z0-9])game_process(?![A-Za-z0-9])"),
    names("remember_game_root schema_from_game check_game_panel_window", "remember_app_root schema_from_app check_app_panel_window"),
    names("game_docs", "app_docs"),
    names("game_lost", "app_lost"),
    names("game_bundle_id game_zip_name game_application_config", "play_bundle_id play_zip_name play_application_config"),
    text("`package(game=...)` of `tools/export`", "`package(play=...)`", r"(?<![\w.])package\([^)\n]*(?<![A-Za-z0-9_])game="),
    names("GameBuild", "AppBuild"),
    names("GAME_FOLDER", "APP_FOLDER"),
    names("BAGI_ROOMS_TEST_GAMES kTestGamesVariable", "BAGI_ROOMS_TEST_APPS kTestAppsVariable"),
    text("`Target.game`, key `game` of a deploy target in `web/targets.json`", "`Target.app`, key `app`"),
    text("key `game` of the arena project file", "`app`"),
    # flags
    flag("--game", "`--play` (run the app in Play mode), `--app` (name an executable)", {
        "tools/rooms/": ROOMS_GAME,
        "src/Modules/RoomClient/probe/": ROOMS_GAME,
        "tests/BECore/RunModeTest.cpp": "a word that is no flag of the run mode, as the case wants",
    }),
    flag("--test-games", "`--test-apps`"),
    flag("--game-root", "`--app-root` (ArtGen), `--app-notices` (the notices script)"),
    flag("--game-notices", "`--app-notices`"),
    flag("--as-game", "`--as-app`"),
    flag("--game-flag", "`--app-flag`"),
    flag("--game-exe", "`--app-exe`"),
    # files
    text("`web_game.py`, `test_web_game.py` of `tools/web`", "`web_app.py`, `test_web_app.py`", r"(?<![A-Za-z0-9])web_game(?![A-Za-z0-9])"),
    text("rules `games-replay.md`, `games-editor-tools.md`", "`apps-replay.md`, `apps-editor-tools.md`", r"games-(?:replay|editor-tools)(?![\w-])"),
    text("`NEW_GAME.md`", "`NEW_APP.md`", r"(?<![A-Za-z0-9_])NEW_GAME(?![A-Za-z0-9_])"),
    text("`GameParticlePresets.xml`, `GameFieldHelpConfig.xml`", "`AppParticlePresets.xml`, `AppFieldHelpConfig.xml`", r"Game(?:ParticlePresets|FieldHelpConfig)",
         {"src/Modules/BECore/Migrate/MigrationRun.cpp": MIGRATION, "src/Modules/BECore/Migrate/CLAUDE.md": MIGRATION}),
    text("`GameBindings.xml` of a new project", "`AppBindings.xml`", r"(?<![A-Za-z0-9_])GameBindings(?![A-Za-z0-9_])"),
    # the sync model
    text("\"game branch\" of the engine (`<area>/<user>/<pc>`)", "app branch", r"(?i)\bgame[ _-]branch",
         {".claude/skills/sync/SKILL.md": "the store id of the release entry, `engine-merge-game-branches`",
          ".claude/skills/todo-loop/SPEC.md": "copied as it is from BagiTodo, the wording is fixed there"}),
    text("`/sync merge-games`", "`/sync merge-apps`", r"merge-games(?![\w-])"),
    text("`game_branches` of `pc_sync.py status --json`", "`app_branches`", r"(?<![A-Za-z0-9_])game_branches(?![A-Za-z0-9_])"),
    text("guide page `test-a-game.md`", "`test-an-app.md`", r"test-a-game(?![\w-])"),
    # data
    text("`mode=\"Game\"` of a widgets config", "`mode=\"Play\"`", r"mode=\"Game\""),
    text("`<context game=\"...\">` of a bindings document", "`<context app=\"...\">`", r"<context\s[^>\n]*(?<![\w])game=\""),
    text("key `game` of a `.jsonl` scenario or replay header", "`app`"),
    text("folder `content/game` of an exported package", "`content/app`", r"content/game(?!\w)"),
    text("key `game` of the QA report `report.json`", "`app` (report version 2)"),
)


def table() -> str:
    lines = ["| old | new |", "|-----|-----|"]
    lines += [f"| {row.old} | {row.new} |" for row in ROWS]
    lines += [""] + [f"- {note}" for note in WIDE_NOTES]
    return "\n".join(lines)


def covers(allowed: str, path: str) -> bool:
    return path.startswith(allowed) if allowed.endswith("/") else path == allowed


def tracked_files(root: Path) -> list[str]:
    listed = subprocess.run(["git", "-C", str(root), "ls-files", "-z"], capture_output=True, check=True).stdout
    return [path for path in listed.decode("utf-8", errors="surrogateescape").split("\0") if path]


def scanned(path: str) -> bool:
    return not path.startswith(SKIPPED) and not SKIPPED_PATTERN.fullmatch(path)


def check(root: Path, files: Iterable[str], rows: tuple[Row, ...] = ROWS) -> list[str]:
    """One line per finding, `path:line: message`; line 0 is a hit in the path itself."""
    compiled = [(row, re.compile(row.pattern)) for row in rows if row.pattern is not None]
    used: set[tuple[str, str]] = set()
    findings: list[Finding] = []

    def hit(path: str, line: int, row: Row) -> None:
        allowed = [a for a in row.allowed if covers(a, path)]
        used.update((row.old, a) for a in allowed)
        if not allowed:
            findings.append(Finding(path, line, f"{row.old} was removed, use {row.new}"))

    for path in files:
        if not scanned(path):
            continue
        for row, pattern in compiled:
            if pattern.search(path):
                hit(path, 0, row)
        file = root / path
        if not file.is_file():  # a submodule, or a file deleted and not yet staged
            continue
        data = file.read_bytes()
        if b"\0" in data:
            continue
        content = data.decode("utf-8", errors="replace")
        if "game" not in content.lower():
            continue
        for number, line in enumerate(content.split("\n"), 1):
            if "game" not in line.lower():
                continue
            for row, pattern in compiled:
                if pattern.search(line):
                    hit(path, number, row)
    problems = [f"{f.path}:{f.line}: {f.message}" for f in sorted(findings, key=lambda f: (f.path, f.line, f.message))]
    for row, _ in compiled:
        for allowed in row.allowed:
            if (row.old, allowed) not in used:
                problems.append(f"{allowed}: stale allow row of {row.old}: it has no hit, delete it")
    return problems


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=".", type=Path, help="the repository root")
    parser.add_argument("--table", action="store_true", help="print the rename table and exit")
    try:
        args = parser.parse_args(argv)
    except SystemExit as error:
        return EXIT_ERROR if error.code else EXIT_OK
    if args.table:
        print(table())
        return EXIT_OK
    try:
        files = tracked_files(args.root)
    except (OSError, subprocess.CalledProcessError) as error:
        print(f"git cannot list the files of --root {args.root}: {error}", file=sys.stderr)
        return EXIT_ERROR
    problems = check(args.root, files)
    for problem in problems:
        print(problem)
    if problems:
        print(f"{len(problems)} removed name finding(s) to fix")
    return EXIT_FINDINGS if problems else EXIT_OK


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
