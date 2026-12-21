"""
The picks of a CI run into the game, through the editor's own Accept (tools/artgen/ci/CLAUDE.md). Standard library only.

The editor's Accept takes a variant of a run in work: its file and provenance exactly as a service reported them, wherever they lie.
`import_picks()` plays the service's side of the editor's documented contract (src/Widgets/ArtGen/CLAUDE.md, "The contract") for the
downloaded files (a model's from where `artgen_picks` found it), one run per preset and kind (models that cannot share a run get a
further one): `artgen_generate` with the pick's own preset content as a draft (so the editor reads the `accept` and `atlas` settings
the CI run used), `artgen_poll` to take the request, `artgen_image` per pick, `artgen_done`, then `artgen_accept` per pick. Nothing
is generated and the bridge is not involved; the game's files are written by the editor.

`launch_editor()` starts the game's own Debug editor, headless on the manual clock, in a throw-away `BAGI_EDITOR_DIR`: the person's
running editor is never used, since two editors on one game would write the same files.
"""

import contextlib
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "control"))

import artgen_picks  # noqa: E402
import artgen_service  # noqa: E402
from artgen_picks import PicksError, PicksRefused  # noqa: E402
from bagi_control_client import ControlError  # noqa: E402

REQUEST_WAIT_S = 10.0
REQUEST_POLL_S = 0.05
RUN_MODE_EDITOR = "Editor"
SERVICE_NAME = "ci-picks"
SERVICE_STATE_READY = "ready"


class ImportFailed(PicksError):
    """The editor refused or failed a step; the message names what it said and which picks were accepted before (they stay)."""


def _clash(members, pick):
    """Why `pick` cannot be of the run of `members`, None when it can."""
    for _, other in members:
        if other.preset_data != pick.preset_data:
            return f"{other.path.name} and {pick.path.name} were made by different contents of the preset '{pick.preset}': take them in two steps"
        if other.seed == pick.seed:
            return f"{other.path.name} and {pick.path.name} have the same seed {pick.seed}: the editor finds a picture by it"
    return None


def groups_of(picks):
    """The picks as `[((preset name, kind), [(index into picks, pick), ...])]` in the order of `picks`. A group is one run of the
    editor: it has one draft, and its seeds are the keys the editor finds a variant by. Models that cannot share a run go into a
    further one, since the marks of one folder of pictures cannot be taken in two steps; a PicksRefused for two pictures or sounds
    of one group whose preset content differs or whose seed is the same."""
    groups = []
    for index, pick in enumerate(picks):
        key = (pick.preset, pick.kind)
        for members in (members for other, members in groups if other == key):
            clash = _clash(members, pick)
            if clash is None:
                members.append((index, pick))
                break
            if pick.kind != artgen_picks.KIND_MODEL:
                raise PicksRefused(clash)
        else:
            groups.append((key, [(index, pick)]))
    return groups


def failed(error, accepted, what):
    done = f"accepted before (they stay in the game): {', '.join(accepted)}" if accepted else "nothing was accepted"
    code = f" ({error.code})" if isinstance(error, ControlError) else ""
    message = error.message if isinstance(error, ControlError) else str(error)
    return ImportFailed(f"the editor refused {what}{code}: {message}; {done}")


def import_picks(editor, picks, names, report=None, wait_s=REQUEST_WAIT_S, sleep=time.sleep):
    """Accepts each pick as its name through `editor` (anything with `call(method, params)`); returns the editor's answers in the
    order of `picks`. `report(pick, name, answer)` is called after each Accept. The files are checked before the first call; an
    editor's refusal ends the import with an ImportFailed that names the picks already accepted."""
    groups = groups_of(picks)
    answers = [None] * len(picks)
    accepted = []
    status = {"state": SERVICE_STATE_READY, "reason": "", "generator": SERVICE_NAME, "presets": [], "workflows": []}
    editor.call("artgen_poll", status)  # the service counts as connected from its first poll
    for (preset, _), members in groups:
        first = members[0][1]
        try:
            run = editor.call("artgen_generate", {"preset": first.preset_data, "presetName": preset, "subject": first.subject,
                                                  "count": min(len(members), artgen_service.MAX_COUNT), "seed": first.seed})
            request_id = run["id"]
            deadline = time.monotonic() + wait_s
            while True:
                request = editor.call("artgen_poll", status).get("request")
                if request:
                    break
                if time.monotonic() > deadline:
                    raise ImportFailed(f"the editor did not hand the run of '{preset}' over in {wait_s:.0f} s")
                sleep(REQUEST_POLL_S)
            if request["id"] != request_id:
                raise ImportFailed(f"the editor handed over run {request['id']}, not {request_id}")
            for position, (_, pick) in enumerate(members):
                answer = editor.call("artgen_image", {"id": request_id, "image": position, "count": len(members), "seed": pick.seed,
                                                      "path": str(pick.path.resolve()), "provenance": str(pick.provenance_path.resolve()),
                                                      "kind": pick.kind})
                if answer.get("stale"):
                    raise ImportFailed(f"the editor took no report of {pick.path.name}: the run {request_id} is not the one in work")
            editor.call("artgen_done", {"id": request_id, "status": "ok"})
        except ControlError as error:
            raise failed(error, accepted, f"the run of '{preset}'") from error
        for index, pick in members:
            name = names[index]
            target = {"sprite": name} if pick.kind == artgen_picks.KIND_IMAGE else {"name": name}
            try:
                answer = editor.call("artgen_accept", {"seed": pick.seed, **target})
            except ControlError as error:
                raise failed(error, accepted, f"to accept {pick.path.name} as '{name}'") from error
            accepted.append(name)
            answers[index] = answer
            if report is not None:
                report(pick, name, answer)
    return answers


@contextlib.contextmanager
def launch_editor(exe, game_root):
    """Yields a `GameSession` of the game's Debug editor, started headless on the manual clock with its per-user files in a
    temporary folder. A PicksRefused for a build without the editor or an editor on another game than `game_root` (it writes into
    its own game). The editor is asked to quit when the block ends, and killed when it ends with an error."""
    import headless_check
    from bagi_session import GameSession, SessionError

    exe = Path(exe).expanduser().resolve()
    if not exe.is_file():
        raise PicksRefused(f"there is no game executable at {exe}: build the game's Debug editor first")
    session = GameSession()
    with headless_check.temporary_editor_directory():
        try:
            try:
                description = session.launch(str(exe), editor=True)
            except SessionError as error:
                raise ImportFailed(f"the editor did not start: {error}") from error
            if description["status"]["runMode"] != RUN_MODE_EDITOR:
                raise PicksRefused(f"{exe.name} has no editor: build the game's Debug editor (a preset with BE_WITH_EDITOR)")
            root = Path(session.call("artgen_state")["gameRoot"])
            if root.resolve() != Path(game_root).resolve():
                raise PicksRefused(f"{exe.name} works on the game {root}, not {Path(game_root).resolve()}: the editor writes into its own game")
            yield session
            session.quit()
        finally:
            session.close()
