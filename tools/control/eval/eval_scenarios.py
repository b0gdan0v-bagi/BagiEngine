"""Scenarios of the editor's MCP eval: loading a file of them and judging one against a running editor.

A scenario is a request a person types (`prompt`), the control calls that prepare the editor (`setup`), the control reads
that decide whether the agent did it (`checks`, judged by `scenario.evaluate`, never by what the agent said), a budget of
calls and a `solution` (control calls that make the checks pass with no model). One file is one group, JSON lines. A scenario may name a
`project` (a template) or a `checkout` (a game's executable, the agent works in a copy of the engine's files) and the `untouched` files of it,
for an agent that works in a folder with its file tools.
Standard library and the control client only; no process is started here.
"""

import json
import re
from dataclasses import dataclass, field, replace
from pathlib import Path
from typing import Any, Protocol

import bagi_project
import scenario as control_scenario
from bagi_control_client import ControlError

DEFAULT_TIMEOUT_SECONDS = 300.0  # one agent run, more than a slow model needs for a handful of calls
SCENARIO_SUFFIX = ".jsonl"
TMP_PLACEHOLDER = "{tmp}"  # in a flag or a param: the scenario's scratch folder
ID_PATTERN = re.compile(r"^[a-z0-9-]+$")
SCENARIO_MEMBERS = ("id", "group", "title", "prompt", "flags", "setup", "checks", "solution", "budget", "timeoutSeconds", "project", "checkout", "untouched")
REPOSITORY_ROOT = Path(__file__).resolve().parents[3]  # what a `checkout` scenario copies and its `untouched` paths are relative to
REQUIRED_MEMBERS = ("id", "group", "title", "prompt", "checks", "solution", "budget")
CALL_MEMBERS = ("method", "params")
CHECK_MEMBERS = ("method", "params", "expect", "note")
BUDGET_MEMBERS = ("calls",)
# What a check can say about one answer; the other members of `scenario.EXPECT_MEMBERS` need a player around the call.
CHECK_EXPECT_MEMBERS = ("error", "result", "equal", "pointers")
FAILURE_PARAMS_SHOWN = 120  # characters of a check's params in a failure line


class EvalScenarioError(Exception):
    """A scenario file or a scenario that cannot be used; the text says where (file and line) and what."""

    def __init__(self, message: str, line: int | None = None, source: str | None = None):
        self.message = message
        self.line = line
        self.source = source
        place = ":".join(str(part) for part in (source, line) if part is not None)
        super().__init__(f"{place}: {message}" if place else message)

    def located(self, line: int | None, source: str | None) -> "EvalScenarioError":
        return EvalScenarioError(self.message, line, source)


class ControlCaller(Protocol):
    """What the judging needs of a `BagiControlClient`."""

    def call(self, method: str, params: dict[str, Any] | None = None) -> Any: ...


@dataclass
class Call:
    method: str
    params: dict[str, Any] | None = None


@dataclass
class Check:
    method: str
    expect: dict[str, Any]
    params: dict[str, Any] | None = None
    note: str | None = None


@dataclass
class EvalScenario:
    id: str
    group: str
    title: str
    prompt: str
    checks: list[Check]
    solution: list[Call]
    budget_calls: int
    flags: list[str] = field(default_factory=list)
    setup: list[Call] = field(default_factory=list)
    timeout_seconds: float = DEFAULT_TIMEOUT_SECONDS
    project: str | None = None  # a template of `bagi_project`: the agent works in a project made from it, with its built-in file tools
    checkout: str | None = None  # a game executable's name: the editor of that game runs and the agent works in a copy of the engine's tracked files
    untouched: list[str] = field(default_factory=list)  # files of the project or the checkout that must hold the same bytes after the agent ran
    source: str = ""  # the file and line it came from, for messages


@dataclass
class CheckReport:
    passed: bool
    failures: list[str] = field(default_factory=list)


def load(path: Path) -> list[EvalScenario]:
    """Reads one scenario file; EvalScenarioError (with the file and the line) for anything the format does not allow."""
    source = str(path)
    try:
        text = path.read_text(encoding="utf-8")
    except (OSError, UnicodeDecodeError) as error:
        raise EvalScenarioError(f"cannot read the scenarios: {error}", source=source) from error
    scenarios: list[EvalScenario] = []
    seen: dict[str, int] = {}
    for number, line in enumerate(text.splitlines(), start=1):
        if not line.strip():
            continue
        try:
            try:
                value = json.loads(line)
            except json.JSONDecodeError as error:
                raise EvalScenarioError(f"not JSON ({error.msg} at column {error.colno})") from error
            if not isinstance(value, dict):
                raise EvalScenarioError("a line has to be a JSON object")
            parsed = _parse_scenario(value, path.stem)
        except EvalScenarioError as error:
            raise error.located(number, source) from error
        if parsed.id in seen:
            raise EvalScenarioError(f"duplicate id \"{parsed.id}\" (first on line {seen[parsed.id]})", number, source)
        seen[parsed.id] = number
        scenarios.append(replace(parsed, source=f"{source}:{number}"))
    return scenarios


def load_all(folder: Path) -> list[EvalScenario]:
    """Every `*.jsonl` of the folder in name order; an id is unique over all files."""
    if not folder.is_dir():
        raise EvalScenarioError("the scenario folder does not exist", source=str(folder))
    scenarios: list[EvalScenario] = []
    first_seen: dict[str, str] = {}
    for path in sorted(folder.glob(f"*{SCENARIO_SUFFIX}")):
        for loaded in load(path):
            if loaded.id in first_seen:
                raise EvalScenarioError(f"duplicate id \"{loaded.id}\" (first in {first_seen[loaded.id]})", source=loaded.source)
            first_seen[loaded.id] = loaded.source
            scenarios.append(loaded)
    return scenarios


def expand_tmp(item: EvalScenario, tmp: str) -> EvalScenario:
    """The scenario with `{tmp}` replaced by the scratch folder in its flags and in every string of its calls and checks."""
    return replace(
        item,
        flags=_expanded(item.flags, tmp),
        setup=[Call(call.method, _expanded(call.params, tmp)) for call in item.setup],
        checks=[Check(check.method, _expanded(check.expect, tmp), _expanded(check.params, tmp), check.note) for check in item.checks],
        solution=[Call(call.method, _expanded(call.params, tmp)) for call in item.solution],
    )


def read_files(root: Path, paths: list[str]) -> dict[str, bytes | None]:
    """The bytes of each file under `root` (None for a file that is not there), the state `changed_files` compares with."""
    contents: dict[str, bytes | None] = {}
    for path in paths:
        try:
            contents[path] = (root / path).read_bytes()
        except OSError:
            contents[path] = None
    return contents


def changed_files(before: dict[str, bytes | None], root: Path) -> list[str]:
    """One failure line for each file of `before` that is not byte for byte what it was; the content files are the editor's to write, never the agent's."""
    failures: list[str] = []
    for path, was in before.items():
        now = read_files(root, [path])[path]
        if now != was:
            failures.append(f"untouched: {path} was {'deleted' if now is None else 'changed'} by hand, not through the editor's tools")
    return failures


def run_setup(client: ControlCaller, item: EvalScenario) -> None:
    """Plays `setup`; a call that is answered with an error is an EvalScenarioError (the scenario cannot be started)."""
    _play(client, item.setup, item, "setup")


def run_solution(client: ControlCaller, item: EvalScenario) -> None:
    """Plays `solution`, what a perfect agent would do; an error answer is an EvalScenarioError."""
    _play(client, item.solution, item, "solution")


def judge(client: ControlCaller, item: EvalScenario) -> CheckReport:
    """Makes every check's call and lets `scenario.evaluate` decide; keeps the first failing expectation of each check."""
    failures: list[str] = []
    for index, check in enumerate(item.checks, start=1):
        failure = control_scenario.evaluate(check.expect, _outcome(client, check.method, check.params))
        if failure is not None:
            note = f" ({check.note})" if check.note else ""
            failures.append(f"check {index}{note}: {check.method} {_params_text(check.params)}\n  {failure}")
    return CheckReport(not failures, failures)


def _outcome(client: ControlCaller, method: str, params: dict[str, Any] | None) -> control_scenario.Outcome:
    try:
        return control_scenario.Outcome(result=client.call(method, params))
    except ControlError as error:
        return control_scenario.Outcome(error_code=error.code, error_message=error.message)


def _play(client: ControlCaller, calls: list[Call], item: EvalScenario, what: str) -> None:
    for index, call in enumerate(calls, start=1):
        try:
            client.call(call.method, call.params)
        except ControlError as error:
            raise EvalScenarioError(f"{what} call {index} ({call.method}) was refused: {error}", source=item.source or None) from error


def _params_text(params: dict[str, Any] | None) -> str:
    text = json.dumps(params, ensure_ascii=False, sort_keys=True) if params is not None else ""
    return text if len(text) <= FAILURE_PARAMS_SHOWN else text[:FAILURE_PARAMS_SHOWN] + "..."


def _expanded(value: Any, tmp: str) -> Any:
    if isinstance(value, str):
        return value.replace(TMP_PLACEHOLDER, tmp)
    if isinstance(value, list):
        return [_expanded(item, tmp) for item in value]
    if isinstance(value, dict):
        return {key: _expanded(item, tmp) for key, item in value.items()}
    return value


def _parse_scenario(value: dict[str, Any], stem: str) -> EvalScenario:
    _only_members(value, SCENARIO_MEMBERS, "a scenario")
    for name in REQUIRED_MEMBERS:
        if name not in value:
            raise EvalScenarioError(f"a scenario needs \"{name}\"")
    scenario_id = _text(value, "id")
    if not ID_PATTERN.match(scenario_id):
        raise EvalScenarioError(f"\"id\" has to match {ID_PATTERN.pattern}, not \"{scenario_id}\"")
    group = _text(value, "group")
    if group != stem:
        raise EvalScenarioError(f"\"group\" is \"{group}\" but the file is {stem}{SCENARIO_SUFFIX}: a group is the file's name")
    flags = value.get("flags", [])
    if not isinstance(flags, list) or not all(isinstance(flag, str) for flag in flags):
        raise EvalScenarioError("\"flags\" has to be a list of strings")
    setup = value.get("setup", [])
    if not isinstance(setup, list):
        raise EvalScenarioError("\"setup\" has to be a list")
    checks = [_parse_check(item) for item in _list(value, "checks")]
    if not checks:
        raise EvalScenarioError("\"checks\" is empty: nothing would judge the agent")
    project, checkout, untouched = _parse_folder(value)
    timeout = value.get("timeoutSeconds", DEFAULT_TIMEOUT_SECONDS)
    if isinstance(timeout, bool) or not isinstance(timeout, (int, float)) or timeout <= 0:
        raise EvalScenarioError("\"timeoutSeconds\" has to be a positive number")
    return EvalScenario(
        id=scenario_id,
        group=group,
        title=_text(value, "title"),
        prompt=_text(value, "prompt"),
        checks=checks,
        solution=[_parse_call(item, "solution") for item in _list(value, "solution")],
        budget_calls=_parse_budget(value["budget"]),
        flags=list(flags),
        setup=[_parse_call(item, "setup") for item in setup],
        timeout_seconds=float(timeout),
        project=project,
        checkout=checkout,
        untouched=untouched,
    )


def _parse_folder(value: dict[str, Any]) -> tuple[str | None, str | None, list[str]]:
    """`project` (a template id) or `checkout` (a game executable) comes with `untouched` (files of it): a folder mode without the file
    check would judge nothing about the files, and the two folders are two ways to run the agent, never both."""
    if "project" in value and "checkout" in value:
        raise EvalScenarioError("\"project\" and \"checkout\" exclude each other: the agent works in one folder")
    if not any(name in value for name in ("project", "checkout", "untouched")):
        return None, None, []
    owner = "checkout" if "checkout" in value else "project"
    for name in (owner, "untouched"):
        if name not in value:
            raise EvalScenarioError(f"\"{owner}\" and \"untouched\" go together: \"{name}\" is missing")
    project = checkout = None
    if owner == "project":
        project = _text(value, "project")
        known = bagi_project.template_ids()
        if project not in known:
            raise EvalScenarioError(f"\"project\" is a template of the player ({', '.join(known)}), not \"{project}\"")
        base, holder = bagi_project.TEMPLATES_DIR / project, f"the template \"{project}\""
    else:
        checkout = _text(value, "checkout")
        base, holder = REPOSITORY_ROOT, "the checkout"
    paths = _list(value, "untouched")
    if not paths:
        raise EvalScenarioError("\"untouched\" is empty: no file would be judged")
    for path in paths:
        if not isinstance(path, str) or not path:
            raise EvalScenarioError("\"untouched\" has to be a list of file names")
        parts = path.split("/")
        if path.startswith("/") or "\\" in path or ".." in parts or "" in parts:
            raise EvalScenarioError(f"\"untouched\" names {path!r}: a path inside the {owner}, with /, no .. and no empty part")
        if not (base / path).is_file():
            raise EvalScenarioError(f"\"untouched\" names {path}, which {holder} has no file of: it would compare nothing")
    if len(set(paths)) != len(paths):
        raise EvalScenarioError("\"untouched\" names a file twice")
    return project, checkout, list(paths)


def _parse_call(item: Any, where: str) -> Call:
    if not isinstance(item, dict):
        raise EvalScenarioError(f"a call of \"{where}\" has to be an object")
    _only_members(item, CALL_MEMBERS, f"a call of \"{where}\"")
    return Call(_method(item, where), _params(item, where))


def _parse_check(item: Any) -> Check:
    if not isinstance(item, dict):
        raise EvalScenarioError("a check has to be an object")
    _only_members(item, CHECK_MEMBERS, "a check")
    expect = item.get("expect")
    if not isinstance(expect, dict):
        raise EvalScenarioError("a check needs \"expect\", an object")
    try:
        control_scenario.check_expect(expect)
    except control_scenario.ScenarioError as error:
        raise EvalScenarioError(f"check: {error.message}") from error
    for name in expect:
        if name not in CHECK_EXPECT_MEMBERS:
            raise EvalScenarioError(f"a check cannot use expect.{name} (usable: {', '.join(CHECK_EXPECT_MEMBERS)})")
    if not expect:
        raise EvalScenarioError("a check with an empty \"expect\" is vacuous: it would pass whatever the editor holds")
    note = item.get("note")
    if note is not None and not isinstance(note, str):
        raise EvalScenarioError("a check's \"note\" has to be a string")
    return Check(_method(item, "checks"), expect, _params(item, "checks"), note)


def _parse_budget(value: Any) -> int:
    if not isinstance(value, dict):
        raise EvalScenarioError("\"budget\" has to be an object like {\"calls\": 6}")
    _only_members(value, BUDGET_MEMBERS, "\"budget\"")
    calls = value.get("calls")
    if isinstance(calls, bool) or not isinstance(calls, int) or calls <= 0:
        raise EvalScenarioError("\"budget.calls\" has to be a positive integer")
    return calls


def _method(item: dict[str, Any], where: str) -> str:
    method = item.get("method")
    if not isinstance(method, str) or not method:
        raise EvalScenarioError(f"a call of \"{where}\" needs \"method\", the name of the control method as a string")
    return method


def _params(item: dict[str, Any], where: str) -> dict[str, Any] | None:
    params = item.get("params")
    if "params" in item and not isinstance(params, dict):
        raise EvalScenarioError(f"\"params\" of a call of \"{where}\" has to be an object")
    return params


def _text(value: dict[str, Any], name: str) -> str:
    text = value[name]
    if not isinstance(text, str) or not text.strip():
        raise EvalScenarioError(f"\"{name}\" has to be a non-empty string")
    return text


def _list(value: dict[str, Any], name: str) -> list[Any]:
    items = value[name]
    if not isinstance(items, list):
        raise EvalScenarioError(f"\"{name}\" has to be a list")
    return items


def _only_members(value: dict[str, Any], known: tuple[str, ...], where: str) -> None:
    for name in value:
        if name not in known:
            raise EvalScenarioError(f"unknown member \"{name}\" in {where} (known: {', '.join(known)})")
