"""The tools over the playtest scenarios of a project, control methods of the same names (`control-scenario-api.md`). Both the local server and the profiles
build them over their own `call(method, params)`."""

from collections.abc import Callable
from typing import Any


def make_scenario_tools(call: Callable[[str, dict[str, Any]], Any]) -> dict[str, Callable[..., Any]]:
    """The three tools by name; a member left out is not sent. The caller turns refusals into the text a model reads."""

    def scenario_list(name: str | None = None) -> dict[str, Any]:
        """Lists the playtest scenarios of the project: {scenarios: [{name, title?, error?}]}; with a name, {name, text, title?, error?}."""
        return call("scenario_list", {} if name is None else {"name": name})

    def scenario_write(name: str, text: str) -> dict[str, Any]:
        """Writes the playtest scenario `name` (the whole file, JSON lines), replacing it: {name, path, steps}. A refused text changes nothing."""
        return call("scenario_write", {"name": name, "text": text})

    def scenario_run(name: str | None = None, update: bool | None = None) -> dict[str, Any]:
        """Plays one scenario, or every one of the project, and answers {job, scenarios} at once: job_status follows it and its `result` is the report.

        update: true writes the missing and differing reference pictures. Refused while the app plays.
        """
        params: dict[str, Any] = {}
        if name is not None:
            params["name"] = name
        if update is not None:
            params["update"] = update
        return call("scenario_run", params)

    return {"scenario_list": scenario_list, "scenario_write": scenario_write, "scenario_run": scenario_run}


def make_job_status(call: Callable[[str, dict[str, Any]], Any]) -> Callable[..., Any]:
    """`job_status` for the local server, which has no other tool to follow a run with; a profile serves its own."""

    def job_status(id: str, wait: float = 0, since: int | None = None) -> dict[str, Any]:
        """Reads the job scenario_run answered: {id, kind, state, text, lines, logNext, result?, error?, ...}.

        state: running, succeeded, failed or cancelled. wait: seconds to wait for the end, 0 to 30; poll with it and never loop without it. since: the logNext of an earlier answer.
        """
        params: dict[str, Any] = {"id": id, "wait": wait}
        if since is not None:
            params["since"] = since
        return call("job_status", params)

    return job_status
