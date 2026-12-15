"""The editor's MCP journal as the eval reads it: what the agent called and what failed (`src/Modules/RemoteControl/CLAUDE.md`).

The journal is the editor's own record of each `tools/call`, so the numbers do not depend on what the agent says it did. It
cuts long answers at a character, so it cannot tell how much text the model received; that comes from the agent's stream
(`eval_agent.py`). Standard library only; nothing here reads the token file that lies beside the journal.
"""

import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

JOURNAL_FOLDER = "journal"
JOURNAL_GLOB = "mcp-*.jsonl"
TRUNCATED_MEMBER = "truncated"  # the one member of the marker line the editor writes after its size limit


@dataclass
class JournalSummary:
    calls: int = 0
    failed: int = 0
    byTool: dict[str, int] = field(default_factory=dict)
    sequence: list[str] = field(default_factory=list)  # tool names in the order of the calls
    durationMs: float = 0.0
    truncated: bool = False  # the editor stopped writing at its size limit: the counts are a lower bound
    skipped: int = 0  # lines that are no call: not JSON, the marker, no `tool`


def read_journal(folder: Path) -> JournalSummary:
    """Sums up every `<folder>/journal/mcp-*.jsonl` in name order (the names are dates, so oldest first). A missing folder is an empty journal."""
    summary = JournalSummary()
    for path in sorted((folder / JOURNAL_FOLDER).glob(JOURNAL_GLOB)):
        try:
            text = path.read_text(encoding="utf-8", errors="replace")
        except OSError:
            summary.skipped += 1
            continue
        for line in text.splitlines():
            if line.strip():
                _add_line(summary, line)
    return summary


def _add_line(summary: JournalSummary, line: str) -> None:
    try:
        entry = json.loads(line)
    except ValueError:
        summary.skipped += 1
        return
    if not isinstance(entry, dict):
        summary.skipped += 1
        return
    if entry.get(TRUNCATED_MEMBER) is True:
        summary.truncated = True
    tool = entry.get("tool")
    if not isinstance(tool, str):
        summary.skipped += 1
        return
    summary.calls += 1
    summary.byTool[tool] = summary.byTool.get(tool, 0) + 1
    summary.sequence.append(tool)
    if entry.get("ok") is not True:
        summary.failed += 1
    duration = entry.get("ms")
    if isinstance(duration, (int, float)) and not isinstance(duration, bool):
        summary.durationMs += duration
