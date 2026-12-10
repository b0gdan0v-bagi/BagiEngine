"""A stand-in for the `claude` program: records how it was started and prints scripted stream-json lines (the shapes of its documentation).

Started as `[python, fake_claude.py]` through the `command` setting. The environment names what it does:
FAKE_CLAUDE_RECORD  a file the run writes {argv, cwd, environ} to, as JSON
FAKE_CLAUDE_MODE    text | unstreamed | tool | tool_failed | is_error | noise | exit | sleep | stubborn | no_result
"""

import json
import os
import signal
import sys
import time

SESSION = "session-1"


def emit(obj):
    print(json.dumps(obj), flush=True)


def init():
    emit({"type": "system", "subtype": "init", "session_id": SESSION, "tools": []})


def stream_text(message_id, pieces):
    emit({"type": "stream_event", "event": {"type": "message_start", "message": {"id": message_id, "role": "assistant"}}})
    emit({"type": "stream_event", "event": {"type": "content_block_start", "index": 0, "content_block": {"type": "text", "text": ""}}})
    for piece in pieces:
        emit({"type": "stream_event", "event": {"type": "content_block_delta", "index": 0, "delta": {"type": "text_delta", "text": piece}}})
    emit({"type": "assistant", "message": {"id": message_id, "role": "assistant", "content": [{"type": "text", "text": "".join(pieces)}]}})


def result(text, is_error=False, subtype="success"):
    emit({
        "type": "result", "subtype": subtype, "is_error": is_error, "result": text, "session_id": SESSION,
        "total_cost_usd": 0.0123, "usage": {"input_tokens": 120, "output_tokens": 34},
    })


def tool_use(identifier, name="mcp__bagi__scene_tree", tool_input=None):
    emit({"type": "assistant", "message": {"id": "msg-tool", "role": "assistant", "content": [
        {"type": "tool_use", "id": identifier, "name": name, "input": tool_input or {"depth": 2}}]}})


def tool_result(identifier, content, is_error=False):
    emit({"type": "user", "message": {"role": "user", "content": [
        {"type": "tool_result", "tool_use_id": identifier, "content": content, "is_error": is_error}]}})


def main():
    record = os.environ.get("FAKE_CLAUDE_RECORD")
    if record:
        with open(record, "w", encoding="utf-8") as stream:
            json.dump({"argv": sys.argv[1:], "cwd": os.getcwd(), "environ": dict(os.environ)}, stream)
    mode = os.environ.get("FAKE_CLAUDE_MODE", "text")
    init()
    if mode == "text":
        stream_text("msg-1", ["Hel", "lo ", "there"])
        result("Hello there")
    elif mode == "unstreamed":
        emit({"type": "assistant", "message": {"id": "msg-1", "content": [{"type": "text", "text": "Whole text"}]}})
        result("Whole text")
    elif mode == "tool":
        stream_text("msg-1", ["Looking."])
        tool_use("toolu_1", tool_input={"depth": 2, "note": "x" * 400})
        tool_result("toolu_1", [{"type": "text", "text": '{"name": "Root"}\n  with lines'}])
        stream_text("msg-2", ["Done."])
        result("Done.")
    elif mode == "tool_failed":
        tool_use("toolu_1", name="mcp__bagi__edit_begin", tool_input={"label": "x"})
        tool_result("toolu_1", "edit_open: a group is open", is_error=True)
        result("went on")
    elif mode == "is_error":
        result("Not logged in. Please run /login", is_error=True)
    elif mode == "noise":
        print("this is not json", flush=True)
        emit({"type": "rate_limit_event", "info": {}})
        emit({"type": "assistant", "message": {"id": "msg-1", "content": [{"type": "thinking", "thinking": "hm"}, {"type": "text", "text": "ok"}]}})
        emit({"type": "stream_event", "event": {"type": "ping"}})
        result("ok")
    elif mode == "exit":
        print("something on stdout", flush=True)
        print("claude: the login expired\nsecond line", file=sys.stderr, flush=True)
        sys.exit(3)
    elif mode == "no_result":
        stream_text("msg-1", ["partial"])
    elif mode == "stubborn":
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        stream_text("msg-1", ["waiting"])
        while True:
            time.sleep(0.1)
    elif mode == "sleep":
        stream_text("msg-1", ["waiting"])
        while True:
            time.sleep(0.1)


if __name__ == "__main__":
    main()
