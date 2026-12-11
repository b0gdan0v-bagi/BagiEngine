"""A stand-in for the `claude_agent_sdk` module: the names and fields of its types (read from the SDK's own `types.py`, release 0.2.191), a `query`
that plays a scripted list of messages and records what it was given. A test injects `make_module(...)` as `sys.modules["claude_agent_sdk"]`
or hands it to the backend's constructor."""

import asyncio
import types
from dataclasses import dataclass, field
from typing import Any


@dataclass
class TextBlock:
    text: str


@dataclass
class ToolUseBlock:
    id: str
    name: str
    input: dict[str, Any]


@dataclass
class ToolResultBlock:
    tool_use_id: str
    content: Any = None
    is_error: bool | None = None


@dataclass
class ThinkingBlock:
    thinking: str
    signature: str = ""


@dataclass
class UserMessage:
    content: Any
    uuid: str | None = None


@dataclass
class AssistantMessage:
    content: list
    model: str = "fake-model"
    message_id: str | None = None
    session_id: str | None = None


@dataclass
class SystemMessage:
    subtype: str = "init"
    data: dict = field(default_factory=dict)


@dataclass
class ResultMessage:
    subtype: str = "success"
    duration_ms: int = 1
    duration_api_ms: int = 1
    is_error: bool = False
    num_turns: int = 1
    session_id: str = "sdk-session-1"
    total_cost_usd: float | None = 0.0123
    usage: dict | None = field(default_factory=lambda: {"input_tokens": 120, "output_tokens": 34})
    result: str | None = None
    errors: list | None = None


@dataclass
class StreamEvent:
    uuid: str
    session_id: str
    event: dict


@dataclass
class ClaudeAgentOptions:
    """The fields the backend sets, with the SDK's own names; one it does not know is a TypeError, as in the SDK."""

    tools: Any = None
    allowed_tools: list = field(default_factory=list)
    system_prompt: Any = None
    mcp_servers: Any = field(default_factory=dict)
    strict_mcp_config: bool = False
    permission_mode: str | None = None
    resume: str | None = None
    max_turns: int | None = None
    max_budget_usd: float | None = None
    disallowed_tools: list = field(default_factory=list)
    model: str | None = None
    cwd: Any = None
    env: dict = field(default_factory=dict)
    include_partial_messages: bool = False
    setting_sources: list | None = None


def text_events(message_id, pieces, session_id="sdk-session-1"):
    """What `include_partial_messages` makes of one text message: the stream events, then the whole assistant message."""
    events = [
        StreamEvent("u", session_id, {"type": "message_start", "message": {"id": message_id}}),
        StreamEvent("u", session_id, {"type": "content_block_start", "index": 0, "content_block": {"type": "text", "text": ""}}),
    ]
    events += [StreamEvent("u", session_id, {"type": "content_block_delta", "index": 0, "delta": {"type": "text_delta", "text": piece}}) for piece in pieces]
    events.append(AssistantMessage([TextBlock("".join(pieces))], message_id=message_id, session_id=session_id))
    return events


def make_module(messages=None, fail=None, sleep=False):
    """A module with the SDK's names. `messages` are played by every `query`; `fail` is an exception raised after them; `sleep` waits forever
    after them (a run to cancel; `module.sleep` can be changed later). `calls` holds (prompt, options) per query."""
    module = types.ModuleType("claude_agent_sdk")
    module.calls = []
    module.messages = list(messages or [])
    module.sleep = sleep
    for cls in (TextBlock, ToolUseBlock, ToolResultBlock, ThinkingBlock, UserMessage, AssistantMessage, SystemMessage, ResultMessage, StreamEvent, ClaudeAgentOptions):
        setattr(module, cls.__name__, cls)

    async def query(*, prompt, options=None, transport=None):
        module.calls.append((prompt, options))
        for message in module.messages:
            yield message
        if fail is not None:
            raise fail
        if module.sleep:
            await asyncio.sleep(3600)

    module.query = query
    return module
