"""Typed reads of parsed JSON from a source file: a value of another type is an error naming its place, never a traceback. Standard library only."""

import re

from skeleton_xml import WHITE, Color, SkeletonError, quote


class Warnings:
    """What the conversion dropped or approximated: each (place, sentence) once, in the order it was met."""

    def __init__(self):
        self._lines: dict[tuple[str, str], None] = {}

    def add(self, where: str, what: str) -> None:
        self._lines[(where, what)] = None

    def lines(self) -> list[str]:
        return [f"warning: {where}: {what}" for where, what in self._lines]


def as_object(value: object, where: str) -> dict:
    if not isinstance(value, dict):
        raise SkeletonError(where, "expected an object")
    return value


def member(owner: dict, key: str, where: str) -> dict:
    return as_object(owner.get(key, {}), f"{where} {key}")


def array(owner: dict, key: str, where: str) -> list:
    value = owner.get(key, [])
    if not isinstance(value, list):
        raise SkeletonError(f"{where} {key}", "expected a list")
    return value


def to_number(value: object, where: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise SkeletonError(where, "expected a number")
    try:
        return float(value)
    except OverflowError:
        raise SkeletonError(where, "the number is too large") from None


def number(owner: dict, key: str, default: float, where: str) -> float:
    return to_number(owner.get(key, default), f"{where} {key}")


def numbers(owner: dict, key: str, where: str) -> list[float]:
    return [to_number(value, f"{where} {key}") for value in array(owner, key, where)]


def whole(value: object, where: str) -> int:
    result = to_number(value, where)
    if not result.is_integer():
        raise SkeletonError(where, "expected a whole number")
    return int(result)


def string(owner: dict, key: str, default: str, where: str) -> str:
    value = owner.get(key)
    if value is None:
        return default
    if not isinstance(value, str):
        raise SkeletonError(f"{where} {key}", "expected a text")
    return value


def required(owner: dict, key: str, where: str) -> str:
    value = string(owner, key, "", where)
    if not value:
        raise SkeletonError(where, f"no '{key}'")
    return value


def color(owner: dict, key: str, where: str) -> Color:
    """`RRGGBBAA`, alpha may be left out."""
    text = string(owner, key, "", where)
    if not text:
        return WHITE
    if not re.fullmatch(r"[0-9a-fA-F]{6}([0-9a-fA-F]{2})?", text):
        raise SkeletonError(f"{where} {key}", f"{quote(text)} is not a colour RRGGBBAA")
    channels = [int(text[at : at + 2], 16) for at in range(0, len(text), 2)]
    return Color(*channels, *([255] if len(channels) == 3 else []))
