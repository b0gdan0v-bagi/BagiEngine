"""A new project folder for `BagiPlayer` (tools/player/CLAUDE.md), with what a data-only app needs before its editor can change anything: no
method of the control API creates a content file. Its content is written here, or copied from a template of tools/player/templates/.

Standard library only.
"""

import re
import shutil
import xml.etree.ElementTree as ElementTree
from pathlib import Path
from typing import Any, Sequence
from xml.sax.saxutils import quoteattr

_BECORE = Path(__file__).resolve().parents[2] / "src" / "Modules" / "BECore"
TEMPLATES_DIR = Path(__file__).resolve().parents[1] / "player" / "templates"
CONTENT_VERSION_HEADER = _BECORE / "Config" / "ContentVersion.h"
ENGINE_VERSION_HEADER = _BECORE / "Utils" / "EngineVersion.h"
PROJECT_MANIFEST = "project.xml"  # kProjectManifestFile
SCENE_CONFIG = "config/SceneConfig.xml"
BINDINGS_DOCUMENT = "AppBindings"
BINDINGS_FILE = f"config/{BINDINGS_DOCUMENT}.xml"
DEFAULT_SCENES = ("Main",)

_CONTENT_VERSION = re.compile(r"kContentVersion\s*=\s*(\d+)\s*;")
_ENGINE_VERSION = [re.compile(rf"#define\s+BE_ENGINE_VERSION_{part}\s+(\d+)") for part in ("MAJOR", "MINOR", "PATCH")]
_SCENE_NAME = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")

# Written into every new project (the C++ writer does the same, `src/Modules/BECore/FileSystem/ProjectAgentConfig.h`, which a test keeps equal
# to these): a template folder cannot carry dot names. They point a terminal agent at the editor's MCP server through the shell's
# `BAGI_MCP_URL` / `BAGI_MCP_TOKEN` and hold no token; `AGENTS.md` tells the agent what the folder is.
PROJECT_AGENT_HEADER = _BECORE / "FileSystem" / "ProjectAgentConfig.h"
AGENT_FILES = {
    ".mcp.json": r"""{
  "mcpServers": {
    "bagi-editor": {
      "type": "http",
      "url": "${BAGI_MCP_URL:-http://127.0.0.1:8767/mcp}",
      "headers": {
        "Authorization": "Bearer ${BAGI_MCP_TOKEN}"
      }
    }
  }
}
""",
    "opencode.json": r"""{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "servers": {
      "bagi-editor": {
        "type": "remote",
        "oauth": false,
        "url": "{env:BAGI_MCP_URL}",
        "headers": {
          "Authorization": "Bearer {env:BAGI_MCP_TOKEN}"
        }
      }
    }
  }
}
""",
    ".gemini/settings.json": r"""{
  "context": {
    "fileName": ["AGENTS.md", "GEMINI.md"]
  },
  "mcpServers": {
    "bagi-editor": {
      "httpUrl": "$BAGI_MCP_URL",
      "headers": {
        "Authorization": "Bearer $BAGI_MCP_TOKEN"
      }
    }
  }
}
""",
    "AGENTS.md": r"""# This folder is a BagiEngine app

It is an app project: `project.xml`, `config/` (scenes, bindings, node files) and `assets/` (pictures, sounds, screens, scripts). The BagiEngine editor is open on it, and its MCP server `bagi-editor` is connected to this agent.

If the tools of `bagi-editor` are missing, say so and ask the person to press Copy setup in the editor. The shell that started this agent needs BAGI_MCP_URL and BAGI_MCP_TOKEN.

- Start with `guide()` and search with `howto(query)`. The server also offers prompts for the common tasks.
- Read `project_notes()` first. After a change that made a section of the notes false, update it with `project_note_write`: a note is written to disk at once.
- Change the app through the tools of the server. Never edit `project.xml`, `config/*.xml`, node files or `.ui.xml` files by hand, and write no engine code.
- Write scripts with `script_write`.
- Keep what assets are made from (generator scripts, `.blend` files) in `sources/`: no export takes that folder.
- Save only when the person asks.
""",
    "CLAUDE.md": r"""@AGENTS.md
""",
}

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


_DECLARATION = '<?xml version="1.0" encoding="UTF-8"?>\n'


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


def template_ids(templates: Path = TEMPLATES_DIR) -> list[str]:
    """The templates a project can be made from: the project folders of `templates`, by the name of each."""
    return sorted(manifest.parent.name for manifest in templates.glob(f"*/{PROJECT_MANIFEST}") if not manifest.parent.name.startswith("."))


def create_project(folder: str | Path, name: str, scenes: Sequence[str] | None = None, template: str | None = None) -> dict[str, Any]:
    """Makes the project `name` in `folder`, which has to be new or empty, and answers `{folder, scenes, files}`.

    Without `template`: the manifest, the scenes (`scenes`, ["Main"] without it; each with an empty UI canvas and the bindings) and a bindings
    document with no rules; the first scene is the start scene. With `template`, one of template_ids(): a copy of that project with a manifest
    of its own, and `scenes` is refused."""
    if not str(folder).strip():
        raise ProjectError("name the folder of the project")
    if not name.strip() or not name.isprintable():
        raise ProjectError(f"the name of an app is a line of text, not {name!r}")
    if template is not None:
        if scenes is not None:
            raise ProjectError("a template brings its own scenes: leave scenes out")
        return _from_template(folder, name, template)
    scenes = DEFAULT_SCENES if scenes is None else scenes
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
        PROJECT_MANIFEST: _manifest(name, scenes[0]),
        SCENE_CONFIG: f'{_DECLARATION}<SceneManager contentVersion="{version}">\n  <scenes>\n{scene_entries}  </scenes>\n</SceneManager>\n',
        BINDINGS_FILE: f'{_DECLARATION}<Bindings>\n  <context ui="BindingUi" app="ProjectGame"/>\n</Bindings>\n',
        **AGENT_FILES,
    }
    root = _write_project(folder, {path: text.encode() for path, text in files.items()})
    return {"folder": str(root), "scenes": list(scenes), "files": [str(root / path) for path in files]}


def _manifest(name: str, start_scene: str) -> str:
    return f'{_DECLARATION}<project name={quoteattr(name)} startScene={quoteattr(start_scene)} engineVersion="{engine_version()}" contentVersion="{content_version()}"/>\n'


def _from_template(folder: str | Path, name: str, template: str) -> dict[str, Any]:
    known = template_ids()
    if template not in known:
        raise ProjectError(f"there is no template {template!r}: there are {', '.join(known) or 'none'}")
    source = TEMPLATES_DIR / template
    try:
        start_scene = ElementTree.parse(source / PROJECT_MANIFEST).getroot().get("startScene", "")
        scenes = [scene.get("name") for scene in ElementTree.parse(source / SCENE_CONFIG).getroot().iter("scene")]
        copied = sorted(path.relative_to(source) for path in source.rglob("*") if not path.is_dir())
        copied = [path for path in copied if path.as_posix() != PROJECT_MANIFEST and not any(part.startswith(".") for part in path.parts)]
        files = {path.as_posix(): (source / path).read_bytes() for path in copied}
    except (OSError, ElementTree.ParseError) as error:
        raise ProjectError(f"cannot read the template {template!r}: {error}") from error
    for path, text in AGENT_FILES.items():
        files.setdefault(path, text.encode())  # a file of the template stays
    # The manifest last, as the engine writes it: what a crash leaves half made is no project
    files[PROJECT_MANIFEST] = _manifest(name, start_scene).encode()
    root = _write_project(folder, files)
    return {"folder": str(root), "scenes": scenes, "files": [str(root / path) for path in files]}


def _write_project(folder: str | Path, files: dict[str, bytes]) -> Path:
    """Writes `files` in their order into `folder`, which has to be new or empty; a failure takes back what was written."""
    root = Path(folder).expanduser().resolve()
    try:
        existed = root.exists()
        if existed and (not root.is_dir() or any(root.iterdir())):
            raise ProjectError(f"{root} is not an empty folder: a new project goes into a folder of its own")
        try:
            for path, data in files.items():
                target = root / path
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(data)
        except OSError:
            _remove_half_made(root, existed)
            raise
    except OSError as error:
        raise ProjectError(f"cannot make the project in {root}: {error}") from error
    return root


def _remove_half_made(root: Path, keep_folder: bool) -> None:
    """All that is in `root` is what failed to become a project: the folder was new or empty."""
    if not keep_folder:
        shutil.rmtree(root, ignore_errors=True)
        return
    for entry in root.iterdir():
        if entry.is_dir() and not entry.is_symlink():
            shutil.rmtree(entry, ignore_errors=True)
        else:
            entry.unlink(missing_ok=True)
