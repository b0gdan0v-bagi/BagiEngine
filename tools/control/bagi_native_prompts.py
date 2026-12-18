"""The prompts of the editor's own MCP server: what a client lists as `prompts/list` of `assets/mcp/editor.json` (Claude Code shows them as
`/mcp__bagi-editor__<name>`).

A prompt is a short intro and the guide recipes that the task needs. The C++ server puts the message together when it is asked for, from the
recipes of the same file, so the guide stays the one text of how to do a thing; only `export_mcp.py` reads this file. Standard library only.
"""

from dataclasses import dataclass

# The one argument of every prompt: the person's own words about the task, optional
ARGUMENT = "request"
ARGUMENT_DESCRIPTION = "What you want done, in your own words"

# What a prompt's whole message may hold, the intro and the recipes together; the client puts it in front of the model
MAX_MESSAGE_BYTES = 6000

# What every intro says of the editor, so it is one wording
_EDITOR_OPEN = "The editor is open on the person's game and the tools of this server are the way to change it."
_NO_HAND_EDITS = "Never edit a content file by hand."


@dataclass(frozen=True)
class Prompt:
    """One prompt: a slug, an English title and description of a sentence each, an intro of two to four sentences and the recipes `(topic, recipe)`
    whose texts follow it, in order."""

    name: str
    title: str
    description: str
    intro: str
    reads: tuple[tuple[str, str], ...]


PROMPTS = (
    Prompt(
        name="change-the-scene",
        title="Change the scene",
        description="Change something in the scene that is open, with the editor's tools.",
        intro=f"Change what is in the open scene as the person asks. {_EDITOR_OPEN} {_NO_HAND_EDITS} Look at what is there before you write, and save only when the person asks.",
        reads=(("start", "this-session"), ("content", "read-before-you-write"), ("content", "write"), ("content", "check-and-save")),
    ),
    Prompt(
        name="add-an-object",
        title="Add an object",
        description="Add a node, a button or another object to the scene that is open.",
        intro=f"Add the object the person describes to the open scene. {_EDITOR_OPEN} {_NO_HAND_EDITS} Read the neighbouring nodes first, so the new one looks like them, and save only when the person asks.",
        reads=(("content", "read-before-you-write"), ("content", "write"), ("content", "addresses"), ("content", "a-ui-button")),
    ),
    Prompt(
        name="check-and-save",
        title="Check and save",
        description="Check the content for mistakes and save what is unsaved.",
        intro=f"Check the open content and save it. {_EDITOR_OPEN} {_NO_HAND_EDITS} Fix what the check reports through the tools, check again, and only then save.",
        reads=(("content", "check-and-save"), ("scenes", "unsaved-edits"), ("tools", "content_validate"), ("tools", "scene_save")),
    ),
    Prompt(
        name="write-a-script",
        title="Write a script",
        description="Write or change a Luau script of the game and see that it works.",
        intro=f"Write the script the person describes, or change the one they name. {_EDITOR_OPEN} Write it with the script tools, read the log after it runs and mend what it reports. {_NO_HAND_EDITS}",
        reads=(("scripts", "working-on-a-script"), ("scripts", "when-the-engine-calls-what"), ("scripts", "a-worked-mechanic")),
    ),
    Prompt(
        name="add-a-model",
        title="Add a model",
        description="Put a 3D model the person names on the scene, from their open Blender or the game's own models.",
        intro=f"Put the model the person names on the open scene. {_EDITOR_OPEN} {_NO_HAND_EDITS} Look in their open Blender first when it is connected, then in the game; ask before any library, generation or paid step.",
        reads=(("blender", "find-the-model"), ("blender", "export-from-blender"), ("blender", "import-and-place")),
    ),
)
