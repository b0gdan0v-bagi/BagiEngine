"""Pooling: the cells of portions over different seeds as one (`tools/arena/CLAUDE.md`, "Pooling")."""

from __future__ import annotations

import math

from arena_api import ArenaError, Cell, Cells, Entry


def pool_metric(cells: list[Cell]) -> Cell | None:
    """One metric over different seeds: the means weighted by the seeds, the half-widths as of independent samples. A cell of
    no seeds says nothing; None when no other is left."""
    held = [cell for cell in cells if cell.seeds]
    seeds = sum(cell.seeds for cell in held)
    if not seeds:
        return None
    mean = sum(cell.mean * cell.seeds for cell in held) / seeds
    half = math.sqrt(sum((cell.half * cell.seeds) ** 2 for cell in held)) / seeds
    return Cell(mean, half, seeds)


def _pool_metrics(portions: list[dict]) -> dict:
    names = dict.fromkeys(name for metrics in portions for name in metrics)  # in the order they first appear
    pooled = {name: pool_metric([metrics[name] for metrics in portions if name in metrics]) for name in names}
    return {name: cell for name, cell in pooled.items() if cell is not None}


def pool(portions: list[Cells]) -> Cells:
    """The answers of portions of the same participants, in the order they were asked for, as one: every metric of every
    participant, its own and its paired ones apart."""
    if not portions or any(len(portion) != len(portions[0]) for portion in portions):
        raise ArenaError("pooling needs at least one portion, all of the same participants")
    entries = []
    for index in range(len(portions[0])):
        own = _pool_metrics([portion[index].own for portion in portions])
        paired = None if index == 0 else _pool_metrics([portion[index].paired for portion in portions])
        entries.append(Entry(own, paired))
    return Cells(entries)
