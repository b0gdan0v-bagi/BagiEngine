"""The shaders a page or a phone takes: neither has the shader tools (slangc, spirv-cross), so a desktop build of the game cooks them
and the page's build reads `layer<k>/config/shaders/*.shaderbin` of that folder (cmake/BagiWeb.cmake, ENGINE_WEB_SHADER_DIR).

    cook_shader_dir(project, game, host_preset, runner)   # cmake --preset <host>, cmake --build --preset <host> --target <Game>Cook

The host preset is the release one of this machine's OS (`host_preset()`); `--shader-dir` of a tool names a folder that is cooked
already. `<Game>` is the `app` of `web/targets.json`, which is also the name of its desktop target. Standard library only."""

from __future__ import annotations

import platform
from pathlib import Path
from typing import Callable

# The desktop presets of an OS (tools/export/export.py reads them from here too); the cook of a shader needs no editor and no
# same-type-set condition, so the release one is enough
PRESET_PREFIXES = {"Darwin": "macos-", "Windows": "windows-clang-"}
COOK_CONFIG = "release"
COOK_SUFFIX = "Cook"
# `<Name>Cook` writes into build/<preset>/cooked/<Name> (src/Modules/BECore/Cook/CLAUDE.md)
COOKED_FOLDER = "cooked"
# The first layer of a cook is the engine's, and the engine always has shaders
ENGINE_SHADERS = Path("layer0") / "config" / "shaders"
SHADER_DIR_OPTION = "--shader-dir"
# The cache variable that names the cooked shaders of a page (cmake/BagiWeb.cmake)
WEB_SHADER_DIR_DEFINITION = "-DENGINE_WEB_SHADER_DIR="

# A command run in a folder; its exit code
Runner = Callable[[list[str], Path], int]


class ShaderCookError(Exception):
    """The shaders cannot be cooked; the message says what to do."""


def host_system() -> str:
    return platform.system()


def host_preset(system: str | None = None) -> str:
    """The desktop preset that cooks the shaders on `system` (this machine's by default)."""
    system = system or host_system()
    if system not in PRESET_PREFIXES:
        raise ShaderCookError(f"no desktop preset to cook the shaders on {system}: cook them on a machine that has one and pass {SHADER_DIR_OPTION} "
                              "<the folder of <desktop build>/cooked/<Game>>")
    return PRESET_PREFIXES[system] + COOK_CONFIG


def cook_commands(game: str, preset: str) -> list[list[str]]:
    """Configure and cook, to be run in the project."""
    return [["cmake", "--preset", preset], ["cmake", "--build", "--preset", preset, "--target", game + COOK_SUFFIX]]


def cooked_dir(project: Path, game: str, preset: str) -> Path:
    return project / "build" / preset / COOKED_FOLDER / game


def check_cooked(folder: Path, game: str) -> None:
    """The cook of `game` in `folder` holds the engine's shaders; ShaderCookError says what is missing."""
    if not (folder / ENGINE_SHADERS).is_dir():
        raise ShaderCookError(f"{folder} holds no {ENGINE_SHADERS.as_posix()}: it is not a cook of {game}; "
                              f"run cmake --build <desktop preset> --target {game}{COOK_SUFFIX}")


def plan(project: Path, game: str, shader_dir: Path | None, system: str | None = None) -> tuple[list[list[str]], Path]:
    """(the commands that cook the shaders, the folder that holds them): none to run when `shader_dir` names a folder that is cooked
    already, which is made absolute and checked (`check_cooked`: a folder that is no cook stops a dry run too). Nothing is run."""
    if shader_dir is not None:
        shader_dir = shader_dir.resolve()
        check_cooked(shader_dir, game)
        return [], shader_dir
    preset = host_preset(system)
    return cook_commands(game, preset), cooked_dir(project, game, preset)


def cook_shader_dir(project: Path, game: str, host: str, runner: Runner, dry_run: bool = False) -> Path:
    """Cooks `game` with the desktop preset `host` in `project` through `runner` and returns the cooked folder, which holds the engine's
    shaders. A step that fails is the error. `dry_run`: the runner is still called (it prints), and the folder is not looked at."""
    for command in cook_commands(game, host):
        code = runner(command, project)
        if code != 0:
            shown = " ".join(command)
            raise ShaderCookError(f"the cook of the shaders failed: `{shown}` exited with {code} (the lines above)")
    folder = cooked_dir(project, game, host)
    if not dry_run:
        check_cooked(folder, game)
    return folder
