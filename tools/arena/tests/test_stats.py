"""Pooling: portions over different seeds as one."""

import math

import pytest

import arena_api
import arena_stats
from arena_api import ArenaError, Cell, Cells, Entry


def test_cells_pool_by_their_seeds_with_the_half_widths_of_independent_samples():
    pooled = arena_stats.pool_metric([Cell(1.0, 0.3, 10), Cell(4.0, 0.4, 30)])
    # (1 * 10 + 4 * 30) / 40 and sqrt((0.3 * 10)^2 + (0.4 * 30)^2) / 40
    assert (pooled.mean, pooled.seeds) == (3.25, 40)
    assert math.isclose(pooled.half, math.sqrt(9 + 144) / 40)


def test_a_cell_of_no_seeds_says_nothing():
    assert arena_stats.pool_metric([Cell(100.0, 100.0, 0), Cell(2.0, 0.5, 5)]) == Cell(2.0, 0.5, 5)
    assert arena_stats.pool_metric([Cell(1.0, 0.1, 0)]) is None
    assert arena_stats.pool_metric([]) is None


def test_portions_pool_per_participant_and_metric_own_and_paired_apart():
    one = Cells([Entry({"reach": Cell(1.0, 0.0, 10)}), Entry({"reach": Cell(2.0, 0.0, 10)}, {"reach": Cell(1.0, 0.0, 10)})])
    two = Cells([Entry({"reach": Cell(3.0, 0.0, 30), "tally": Cell(7.0, 1.0, 30), "none": Cell(0.0, 0.0, 0)}),
                 Entry({"reach": Cell(6.0, 0.0, 30)}, {"reach": Cell(-3.0, 0.0, 30)})])
    first, second = arena_api.pool([one, two])
    assert first.paired is None
    assert first.own == {"reach": Cell(2.5, 0.0, 40), "tally": Cell(7.0, 1.0, 30)}
    assert list(first.own) == ["reach", "tally"]
    assert (second.own["reach"].mean, second.paired["reach"].mean) == (5.0, -2.0)


@pytest.mark.parametrize("portions", [[], [Cells([Entry({})]), Cells([Entry({}), Entry({}, {})])]])
def test_only_portions_of_the_same_participants_pool(portions):
    with pytest.raises(ArenaError, match="pooling"):
        arena_stats.pool(portions)
