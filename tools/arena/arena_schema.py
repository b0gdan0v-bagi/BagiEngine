"""The schema of a task file: the common fields merged with the game's and the kind's, the schema file for an editor, and a
validator of the part of JSON Schema (draft-07) the runner supports."""

from __future__ import annotations

import json
import re

from arena_api import ArenaError

DRAFT = "http://json-schema.org/draft-07/schema#"
SHOWN_VALUE_LENGTH = 60


def _is_integer(value) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _is_number(value) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def _is_names(value) -> bool:
    return isinstance(value, list) and all(isinstance(name, str) for name in value)


def _is_count(value) -> bool:
    return _is_integer(value) and value >= 0


def _is_pattern(value) -> bool:
    try:
        re.compile(value)
    except (re.error, TypeError):
        return False
    return True


TYPES = {
    "object": lambda value: isinstance(value, dict),
    "array": lambda value: isinstance(value, list),
    "string": lambda value: isinstance(value, str),
    "integer": _is_integer,
    "number": _is_number,
    "boolean": lambda value: isinstance(value, bool),
    "null": lambda value: value is None,
}
# Each keyword the validator enforces, with what its own value must be.
KEYWORDS = {
    "type": lambda value: isinstance(value, str) and value in TYPES,
    "properties": lambda value: isinstance(value, dict),
    "required": _is_names,
    "additionalProperties": lambda value: value is False,
    "enum": lambda value: isinstance(value, list) and bool(value),
    "const": lambda value: True,
    "items": lambda value: isinstance(value, dict),
    "minItems": _is_count,
    "uniqueItems": lambda value: isinstance(value, bool),
    "minimum": _is_number,
    "maximum": _is_number,
    "minLength": _is_count,
    "pattern": _is_pattern,
}
ANNOTATIONS = ("title", "description", "markdownDescription", "enumDescriptions", "default", "examples", "$comment")

COMMON_FIELDS = {
    "$schema": {"type": "string"},
    "title": {"type": "string", "minLength": 1},
    "description": {"type": "string"},
    "kind": {"type": "string"},
    "portionCells": {"type": "integer", "minimum": 1, "description": "participant x seed pairs of a portion, over the adapter's"},
}
COMMON_REQUIRED = ("title", "kind")
RANGE_FIELDS = {
    "name": {"type": "string", "minLength": 1},
    "first": {"type": "integer", "minimum": 0},
    "seeds": {"type": "integer", "minimum": 2},
    "judged": {"type": "boolean", "default": False, "description": "gives a verdict, so its seeds must be fresh"},
    "others": {"type": "string"},
}
RANGE_REQUIRED = ("name", "first", "seeds")
REPLACEABLE_RANGE_FIELDS = ("others",)


def parse(text: str):
    """The value of a JSON text; a repeated key and a number that is not finite are refused with `ValueError`."""

    def unique(pairs):
        found = {}
        for key, value in pairs:
            if key in found:
                raise ValueError(f"the key '{key}' is repeated")
            found[key] = value
        return found

    def refuse(constant):
        raise ValueError(f"'{constant}' is not a JSON number")

    return json.loads(text, object_pairs_hook=unique, parse_constant=refuse)


def check_schema(schema, where: str) -> None:
    """Refuses a schema with anything `validate` would pass over, so nobody believes a constraint is checked when it is not."""
    if not isinstance(schema, dict):
        raise ArenaError(f"{where} must be a schema object")
    for key, value in schema.items():
        if key in ANNOTATIONS:
            continue
        if key not in KEYWORDS:
            raise ArenaError(f"{where}: the keyword '{key}' is not supported (supported: {', '.join(KEYWORDS)})")
        if not KEYWORDS[key](value):
            raise ArenaError(f"{where}: the value of '{key}' is not supported: {_shown(value)}")
    for name, inner in schema.get("properties", {}).items():
        check_schema(inner, f"{where}.properties.{name}")
    if "items" in schema:
        check_schema(schema["items"], f"{where}.items")


def _shown(value) -> str:
    text = json.dumps(value, ensure_ascii=False, default=repr)
    return text if len(text) <= SHOWN_VALUE_LENGTH else text[:SHOWN_VALUE_LENGTH] + "..."


def _same(left, right) -> bool:
    """Equality of JSON values: unlike Python's, true is not 1."""
    if isinstance(left, bool) or isinstance(right, bool):
        return left is right
    if isinstance(left, list):
        return isinstance(right, list) and len(left) == len(right) and all(map(_same, left, right))
    if isinstance(left, dict):
        return isinstance(right, dict) and left.keys() == right.keys() and all(_same(left[key], right[key]) for key in left)
    return left == right


def validate(value, schema: dict, path: str = "") -> list[str]:
    """What of `value` breaks a schema that passed `check_schema`: one line each, starting with the path."""

    def at(message: str) -> str:
        return f"{path}: {message}" if path else message

    kind = schema.get("type")
    if kind and not TYPES[kind](value):
        return [at(f"must be of type {kind}, not {_shown(value)}")]
    problems = []
    if "const" in schema and not _same(value, schema["const"]):
        problems.append(at(f"must be {_shown(schema['const'])}, not {_shown(value)}"))
    if "enum" in schema and not any(_same(value, allowed) for allowed in schema["enum"]):
        problems.append(at(f"must be one of {', '.join(map(_shown, schema['enum']))}, not {_shown(value)}"))
    if isinstance(value, str):
        if len(value) < schema.get("minLength", 0):
            problems.append(at(f"must have at least {schema['minLength']} characters"))
        if "pattern" in schema and not re.search(schema["pattern"], value):
            problems.append(at(f"{_shown(value)} does not match '{schema['pattern']}'"))
    if _is_number(value):
        if "minimum" in schema and value < schema["minimum"]:
            problems.append(at(f"{value} is below the minimum {schema['minimum']}"))
        if "maximum" in schema and value > schema["maximum"]:
            problems.append(at(f"{value} is above the maximum {schema['maximum']}"))
    if isinstance(value, list):
        if len(value) < schema.get("minItems", 0):
            problems.append(at(f"must have at least {schema['minItems']} items"))
        if schema.get("uniqueItems") and any(_same(item, other) for index, item in enumerate(value) for other in value[:index]):
            problems.append(at("must not hold an item twice"))
        if "items" in schema:
            for index, item in enumerate(value):
                problems += validate(item, schema["items"], f"{path}[{index}]")
    if isinstance(value, dict):
        properties = schema.get("properties", {})
        problems += [at(f"the key '{key}' is missing") for key in schema.get("required", []) if key not in value]
        for key, item in value.items():
            if key in properties:
                problems += validate(item, properties[key], f"{path}.{key}" if path else key)
            elif schema.get("additionalProperties") is False:
                problems.append(at(f"unknown key '{key}'"))
    return problems


def _checked_fields(fields, where: str, common: dict, replaceable: tuple = ()) -> tuple[dict, list]:
    """The properties and required names of the fields a game or a kind adds beside the `common` ones."""
    if not isinstance(fields, dict) or not set(fields) <= {"properties", "required"}:
        raise ArenaError(f"{where} must be {{'properties': {{...}}, 'required': [...]}}")
    properties, required = fields.get("properties", {}), fields.get("required", [])
    if not isinstance(properties, dict) or not _is_names(required):
        raise ArenaError(f"{where}: 'properties' must be an object and 'required' a list of names")
    for name, schema in properties.items():
        if name in common and name not in replaceable:
            raise ArenaError(f"{where} redefines the common field '{name}'")
        check_schema(schema, f"{where}.properties.{name}")
    for name in required:
        if name not in properties and name not in common:
            raise ArenaError(f"{where} requires '{name}', which is no field")
    return properties, required


def _object(properties: dict, required) -> dict:
    return {"type": "object", "properties": properties, "required": list(dict.fromkeys(required)), "additionalProperties": False}


def range_object(game_fields: dict) -> dict:
    """The schema of a seed range with the game's range fields."""
    properties, required = _checked_fields(game_fields, "range_fields()", RANGE_FIELDS, REPLACEABLE_RANGE_FIELDS)
    return _object({**RANGE_FIELDS, **properties}, [*RANGE_REQUIRED, *required])


def task_schema(kind: str, kind_fields: dict, game_fields: dict) -> dict:
    """The schema of a task of one kind."""
    game_properties, game_required = _checked_fields(game_fields, "task_fields()", COMMON_FIELDS)
    kind_properties, kind_required = _checked_fields(kind_fields, f"the fields of the kind '{kind}'", COMMON_FIELDS)
    twice = sorted(set(game_properties) & set(kind_properties))
    if twice:
        raise ArenaError(f"the task field '{twice[0]}' is defined by task_fields() and by the kind '{kind}'")
    properties = {**COMMON_FIELDS, "kind": {"const": kind}, **game_properties, **kind_properties}
    return _object(properties, [*COMMON_REQUIRED, *game_required, *kind_required])


def schema_text(schemas: dict[str, dict]) -> str:
    """The schema file of a game: a task is valid under the schema of one of its kinds. The same schemas give the same bytes."""
    document = {"$schema": DRAFT, "anyOf": [schemas[kind] for kind in sorted(schemas)]}
    return json.dumps(document, indent=2, sort_keys=True, ensure_ascii=False) + "\n"
