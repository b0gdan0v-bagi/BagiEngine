"""A new project folder for `BagiPlayer` (tools/player/CLAUDE.md), with what a data-only game needs before its editor can change anything: no
method of the control API creates a content file.

Standard library only.
"""

import re
from pathlib import Path
from typing import Any, Sequence
from xml.sax.saxutils import quoteattr

_BECORE = Path(__file__).resolve().parents[2] / "src" / "Modules" / "BECore"
CONTENT_VERSION_HEADER = _BECORE / "Config" / "ContentVersion.h"
ENGINE_VERSION_HEADER = _BECORE / "Utils" / "EngineVersion.h"
PROJECT_MANIFEST = "project.xml"  # kProjectManifestFile
SCENE_CONFIG = "config/SceneConfig.xml"
BINDINGS_DOCUMENT = "GameBindings"
BINDINGS_FILE = f"config/{BINDINGS_DOCUMENT}.xml"
DEFAULT_SCENES = ("Main",)

_CONTENT_VERSION = re.compile(r"kContentVersion\s*=\s*(\d+)\s*;")
_ENGINE_VERSION = [re.compile(rf"#define\s+BE_ENGINE_VERSION_{part}\s+(\d+)") for part in ("MAJOR", "MINOR", "PATCH")]
_SCENE_NAME = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")

_SCENE = """\
    <scene type="Scene" name={name} viewWidth="1280" viewHeight="720">
      <nodes>
        <node name="Bindings">
          <components>
            <component type="BindingsComponent" document="{document}" />
          </components>
        </node>
        <node name="Screen" layer="10">
          <components>
            <component type="UICanvasComponent" space="SceneView" />
          </components>
        </node>
      </nodes>
    </scene>
"""


class ProjectError(Exception):
    """A project that cannot be made; the message says what to change."""


def content_version(header: Path = CONTENT_VERSION_HEADER) -> int:
    """The content format the engine of this checkout reads."""
    try:
        found = _CONTENT_VERSION.search(header.read_text(encoding="utf-8"))
    except OSError as error:
        raise ProjectError(f"cannot read the content version of the engine: {error}") from error
    if found is None:
        raise ProjectError(f"{header} states no kContentVersion")
    return int(found[1])


def engine_version(header: Path = ENGINE_VERSION_HEADER) -> str:
    """The version of the engine of this checkout, `MAJOR.MINOR.PATCH`."""
    try:
        text = header.read_text(encoding="utf-8")
    except OSError as error:
        raise ProjectError(f"cannot read the version of the engine: {error}") from error
    parts = [pattern.search(text) for pattern in _ENGINE_VERSION]
    if not all(parts):
        raise ProjectError(f"{header} states no engine version")
    return ".".join(part[1] for part in parts)


def create_project(folder: str | Path, name: str, scenes: Sequence[str] = DEFAULT_SCENES) -> dict[str, Any]:
    """Writes the manifest, the scenes (each with an empty UI canvas and the bindings) and a bindings document with no rules into `folder`,
    which has to be new or empty. The first scene is the start scene. Answers `{folder, scenes, files}`."""
    if not str(folder).strip():
        raise ProjectError("name the folder of the project")
    if not name.strip() or not name.isprintable():
        raise ProjectError(f"the name of a game is a line of text, not {name!r}")
    if not scenes:
        raise ProjectError("a project needs at least one scene")
    for scene in scenes:
        if not _SCENE_NAME.fullmatch(scene):
            raise ProjectError(f"the scene name {scene!r} has to be letters, digits and _, not starting with a digit")
    if len(set(scenes)) != len(scenes):
        raise ProjectError(f"two scenes have one name: {', '.join(scenes)}")

    version = content_version()
    scene_entries = "".join(_SCENE.format(name=quoteattr(scene), document=BINDINGS_DOCUMENT) for scene in scenes)
    files = {
        PROJECT_MANIFEST: f'<project name={quoteattr(name)} startScene={quoteattr(scenes[0])} engineVersion="{engine_version()}" contentVersion="{version}"/>\n',
        SCENE_CONFIG: f'<SceneManager contentVersion="{version}">\n  <scenes>\n{scene_entries}  </scenes>\n</SceneManager>\n',
        BINDINGS_FILE: '<Bindings>\n  <context game="ProjectGame"/>\n</Bindings>\n',
    }

    root = Path(folder).expanduser().resolve()
    try:
        if root.exists() and (not root.is_dir() or any(root.iterdir())):
            raise ProjectError(f"{root} is not an empty folder: a new project goes into a folder of its own")
        for path, text in files.items():
            target = root / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(f'<?xml version="1.0" encoding="UTF-8"?>\n{text}', encoding="utf-8", newline="\n")
    except OSError as error:
        raise ProjectError(f"cannot make the project in {root}: {error}") from error
    return {"folder": str(root), "scenes": list(scenes), "files": [str(root / path) for path in files]}
