"""The maths of the glTF importer: 3D affine transforms as glTF gives them and the 2D affine maps of the engine's bones. Standard library only."""

import math
from typing import NamedTuple

Vector = tuple[float, float, float]
Matrix = tuple[tuple[float, float, float, float], ...]  # the three rows of an affine transform; the fourth is 0 0 0 1

IDENTITY: Matrix = ((1.0, 0.0, 0.0, 0.0), (0.0, 1.0, 0.0, 0.0), (0.0, 0.0, 1.0, 0.0))
SINGULAR = 1e-12  # a determinant this small against the lengths of the columns is none
AFFINE_TOLERANCE = 1e-6
SLERP_AS_LINE = 0.9995  # the cosine of two quaternions from which the arc between them is a line
# The source is single precision: more decimals would only churn the diffs of the written file
SOURCE_DECIMALS = 4


def from_columns(values: tuple[float, ...]) -> Matrix | None:
    """The 16 numbers of a glTF matrix, column by column; None when its last row is not that of an affine transform."""
    if any(abs(value - expected) > AFFINE_TOLERANCE for value, expected in zip(values[3::4], (0.0, 0.0, 0.0, 1.0))):
        return None
    return tuple(tuple(values[column * 4 + row] for column in range(4)) for row in range(3))


def from_trs(translation: Vector, rotation: tuple[float, ...], scale: Vector) -> Matrix:
    """Scale, then the quaternion (x, y, z, w) of any length (zero is no rotation), then the translation."""
    length = math.hypot(*rotation)
    x, y, z, w = (value / length for value in rotation) if length > 0.0 else (0.0, 0.0, 0.0, 1.0)
    rows = (
        (1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - z * w), 2.0 * (x * z + y * w)),
        (2.0 * (x * y + z * w), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - x * w)),
        (2.0 * (x * z - y * w), 2.0 * (y * z + x * w), 1.0 - 2.0 * (x * x + y * y)),
    )
    return tuple((*(value * factor for value, factor in zip(row, scale)), offset) for row, offset in zip(rows, translation))


def slerp(a: tuple[float, ...], b: tuple[float, ...], progress: float) -> tuple[float, ...]:
    """From one unit quaternion to another the shorter way, `progress` from 0 to 1. The result is a unit one only up to its length."""
    cosine = sum(x * y for x, y in zip(a, b))
    if cosine < 0.0:  # the same turn, written the other way round
        b, cosine = tuple(-value for value in b), -cosine
    if cosine > SLERP_AS_LINE:
        return tuple(x + (y - x) * progress for x, y in zip(a, b))
    angle = math.acos(cosine)
    from_a, from_b = math.sin((1.0 - progress) * angle), math.sin(progress * angle)
    return tuple((x * from_a + y * from_b) / math.sin(angle) for x, y in zip(a, b))


def multiply(outer: Matrix, inner: Matrix) -> Matrix:
    """`inner` first."""
    return tuple(tuple(sum(row[k] * inner[k][column] for k in range(3)) + (row[3] if column == 3 else 0.0) for column in range(4)) for row in outer)


def transform(matrix: Matrix, point: Vector) -> Vector:
    x, y, z = point
    return tuple(row[0] * x + row[1] * y + row[2] * z + row[3] for row in matrix)


def column(matrix: Matrix, index: int) -> Vector:
    return tuple(row[index] for row in matrix)


def inverse(matrix: Matrix) -> Matrix | None:
    """None for a transform that flattens space."""
    a, b, c = (column(matrix, index) for index in range(3))
    cofactors = (_cross(b, c), _cross(c, a), _cross(a, b))
    determinant = sum(x * y for x, y in zip(a, cofactors[0]))
    if not abs(determinant) > SINGULAR * math.hypot(*a) * math.hypot(*b) * math.hypot(*c):
        return None
    offset = column(matrix, 3)
    rows = [tuple(value / determinant for value in row) for row in cofactors]
    return tuple((*row, -sum(x * y for x, y in zip(row, offset))) for row in rows)


def _cross(a: Vector, b: Vector) -> Vector:
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


class Affine(NamedTuple):
    """A 2D affine map as the images of the two axes and of the origin; `outer @ inner` applies `inner` first."""

    x_axis: tuple[float, float]
    y_axis: tuple[float, float]
    origin: tuple[float, float]

    def direction(self, vector: tuple[float, float]) -> tuple[float, float]:
        return (self.x_axis[0] * vector[0] + self.y_axis[0] * vector[1], self.x_axis[1] * vector[0] + self.y_axis[1] * vector[1])

    def apply(self, point: tuple[float, float]) -> tuple[float, float]:
        x, y = self.direction(point)
        return (x + self.origin[0], y + self.origin[1])

    def __matmul__(self, inner: "Affine") -> "Affine":
        return Affine(self.direction(inner.x_axis), self.direction(inner.y_axis), self.apply(inner.origin))

    def inverse(self) -> "Affine | None":
        """None for a map that flattens the plane."""
        (a, b), (c, d) = self.x_axis, self.y_axis
        determinant = a * d - b * c
        if not abs(determinant) > SINGULAR * math.hypot(a, b) * math.hypot(c, d):
            return None
        back = Affine((d / determinant, -b / determinant), (-c / determinant, a / determinant), (0.0, 0.0))
        x, y = back.direction(self.origin)
        return back._replace(origin=(-x, -y))


def decompose(local: Affine) -> tuple[float, float, float, float]:
    """
    `(rotation, scaleX, scaleY, shearY)`, degrees, of a bone's local map as the engine builds it (Skeleton2D/CLAUDE.md, "The pose") with a
    `shearX` of 0: a mirror is a negative `scaleY`.
    """
    (ax, ay), (bx, by) = local.x_axis, local.y_axis
    rotation = math.degrees(math.atan2(ay, ax))
    scale_y = math.copysign(math.hypot(bx, by), ax * by - ay * bx)
    shear_y = wrap(math.degrees(math.atan2(-bx / scale_y, by / scale_y)) - rotation) if scale_y != 0.0 else 0.0
    return rotation, math.hypot(ax, ay), scale_y, shear_y


def wrap(degrees: float) -> float:
    """The same angle in (-180, 180]."""
    result = math.remainder(degrees, 360.0)
    return 180.0 if result == -180.0 else result


def rounded(value: float) -> float:
    return round(value, SOURCE_DECIMALS)


def rounded_angle(degrees: float) -> float:
    """`rounded`, without the second spelling of half a turn."""
    result = rounded(degrees)
    return 180.0 if result == -180.0 else result
