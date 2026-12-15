"""Reading the editor's MCP journal: the shape `McpJournal` writes (`src/Modules/RemoteControl/CLAUDE.md`)."""

import json

import eval_journal

TOKEN = "s3cret-token-value"


def call(tool, ok=True, ms=2, **members):
    entry = {"t": "2026-12-15T10:00:00", "client": "mcp-client", "tool": tool, "params": {"a": 1}, "ok": ok, "ms": ms}
    entry.update({"result": "text"} if ok else {"error": "refused"})
    entry.update(members)
    return json.dumps(entry)


def write_journal(folder, name, *lines):
    journal = folder / "journal"
    journal.mkdir(exist_ok=True)
    (journal / name).write_text("\n".join(lines) + "\n", encoding="utf-8")


def test_calls_failures_tools_and_order_are_counted_over_files_in_name_order(tmp_path):
    write_journal(tmp_path, "mcp-2026-12-15_10-05-00.jsonl", call("scene_tree"), call("scene_get", ok=False, ms=5))
    write_journal(tmp_path, "mcp-2026-12-15_10-00-00.jsonl", call("guide"), call("scene_tree", ms=3))

    summary = eval_journal.read_journal(tmp_path)

    assert summary.calls == 4 and summary.failed == 1
    assert summary.byTool == {"guide": 1, "scene_tree": 2, "scene_get": 1}
    assert summary.sequence == ["guide", "scene_tree", "scene_tree", "scene_get"]
    assert summary.durationMs == 12 and not summary.truncated and summary.skipped == 0


def test_a_missing_folder_is_an_empty_journal(tmp_path):
    summary = eval_journal.read_journal(tmp_path / "never-made")
    assert summary == eval_journal.JournalSummary()


def test_bad_lines_and_the_marker_are_skipped_and_counted_never_fatal(tmp_path):
    write_journal(tmp_path, "mcp-a.jsonl", call("guide"), "{not json", "[1, 2]", json.dumps({"t": "x", "note": "no tool"}), json.dumps({"truncated": True}), "")

    summary = eval_journal.read_journal(tmp_path)

    assert summary.calls == 1 and summary.skipped == 4 and summary.truncated


def test_other_files_of_the_folder_are_not_read_and_the_token_never_is(tmp_path):
    (tmp_path / "mcp-token").write_text(TOKEN)
    (tmp_path / "journal").mkdir()
    (tmp_path / "journal" / "notes.txt").write_text(call("guide"))
    write_journal(tmp_path, "mcp-a.jsonl", call("scene_tree"))

    summary = eval_journal.read_journal(tmp_path)

    assert summary.sequence == ["scene_tree"]
    assert TOKEN not in repr(summary)


def test_a_call_without_ok_true_counts_as_failed(tmp_path):
    write_journal(tmp_path, "mcp-a.jsonl", json.dumps({"tool": "doc_set", "ms": 1}))
    assert eval_journal.read_journal(tmp_path).failed == 1
