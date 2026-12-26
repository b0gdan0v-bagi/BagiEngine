"""
The part of the rig that needs no Blender: standard library only, so it runs inside Blender and outside it. Above all it finds
the joints of a standing humanoid in the triangles of a watertight proxy of the whole model, or says why it is not one.

Axes are Blender's: Z up, the model faces -Y (the glTF front +Z), its left is +X. `fit(vertices, triangles)` returns a dict of
landmarks in the axes and units of the input: `hips`, `spine`, `chest`, `neck`, `head`, `head_top`, and for each side `.L` / `.R`
`clavicle`, `shoulder`, `elbow`, `wrist`, `hand_tip`, `hip`, `knee`, `ankle`, `ball`, `toe_tip`. The two sides are mirrored to
their mean. It raises FitError with one sentence for anything that is not a humanoid in a T or A pose.

The work is done on a copy normalised to a height of 1 with the floor at 0, so every threshold below is a share of the height.
"""

import math

REFUSAL_TAIL = "only a humanoid standing in a T or A pose can be rigged; non-humanoid models are out of scope"
SIDES = ((1, "L"), (-1, "R"))

# A model this many times wider or deeper than tall is not standing.
LYING_EXTENT = 2.0
# Cross-sections are cut this far apart.
SLICE_STEP = 0.005
# A loop smaller than a square of this side is a crumb of the proxy, not a limb.
MIN_LOOP_SIDE = 0.012
# A loop enclosing less takes the centre of its box: its centroid divides by the area, which a sliver nearly lacks.
MIN_CENTROID_AREA = MIN_LOOP_SIDE**2 * 0.25

# Where two separate legs must be seen, and no other thing.
LEG_LEVELS = (0.08, 0.1, 0.13)
# The legs must have joined the torso below this height.
MAX_CROTCH = 0.65
# The hip joints sit this far above the crotch, where the legs join.
HIP_ABOVE_CROTCH = 0.035
# The legs' centres under the hips are read this far below the crotch.
THIGH_DROP = 0.025
ANKLE_HEIGHT = 0.05
# The ankle's place across the floor is read this far above it, where the foot has ended.
ANKLE_PROBE = 0.04
# The knee, between the hip joint (0) and the ankle (1).
KNEE_SHARE = 0.5
# Vertices below this height and this close to the ankle in X are the foot.
FOOT_HEIGHT = 0.06
FOOT_HALF_WIDTH = 0.09
# The feet point backwards when they reach this many times farther behind the ankles than before them.
BACKWARD_RATIO = 1.3
# The ball of the foot, between the ankle (0) and the toe tip (1), and the height of the ball and the tip.
BALL_SHARE = 0.6
TOE_HEIGHT = 0.022

# A section of an arm across X is never this tall, and one that grows by MERGE_JUMP past MERGE_MIN_SECTION has met the torso.
MAX_ARM_SECTION = 0.22
MERGE_JUMP = 1.5
MERGE_MIN_SECTION = 0.13
# The farthest a section's centre moves between two slices of one arm.
MAX_CENTRE_STEP = 0.06
# The shortest free part of an arm, and the steepest it may hang from the horizontal.
MIN_FREE_ARM = 0.13
MAX_ARM_DROOP_DEGREES = 65.0
# The part of the free arm the axis is fitted on, as shares of its span in X from the tip: the hand and the armpit are left out.
AXIS_FROM = 0.3
AXIS_TO = 0.95
# The torso's half width is read this far below the armpit; the shoulder joint sits this far outside of it.
ARMPIT_DROP = 0.025
SHOULDER_OUT = 0.015
CLAVICLE_OUT = 0.02
# The hand tip is sought among the vertices this near the arm's outermost one.
HAND_REACH = 0.1
# Shares of the way from the shoulder to the hand tip: where a narrowing of the wrist is looked for, and the wrist without one.
WRIST_FROM = 0.65
WRIST_TO = 0.88
WRIST_SHARE = 0.77
# A narrowing is a wrist when the hand beyond it is this many times its area.
WRIST_NARROWING = 1.2
# The elbow, between the shoulder (0) and the wrist (1).
ELBOW_SHARE = 0.54

# The neck has ended where the section above is this many times the narrowest one, and spans the sections within NECK_SPAN.
NECK_GROWTH = 1.3
NECK_SPAN = 1.35
MIN_HEAD_HEIGHT = 0.07
# The bones of the back, between the hips (0) and the neck (1).
SPINE_SHARE = 0.23
CHEST_SHARE = 0.45

# The farthest a joint of one side may be from the mirror of the other's.
MAX_ASYMMETRY = 0.08


class FitError(Exception):
    """The model is not a humanoid the fit takes; the sentence says why."""


def _refuse(reason):
    raise FitError(f"{reason}: {REFUSAL_TAIL}")


class _Loop:
    """A closed line of a cross-section in the two axes of its plane."""

    def __init__(self, points):
        self.points = points
        self.low = [min(point[i] for point in points) for i in range(2)]
        self.high = [max(point[i] for point in points) for i in range(2)]
        area = x = y = 0.0
        for (ax, ay), (bx, by) in zip(points, points[1:] + points[:1]):
            cross = ax * by - bx * ay
            area += cross
            x += (ax + bx) * cross
            y += (ay + by) * cross
        self.area = abs(area) * 0.5
        if self.area > MIN_CENTROID_AREA:
            self.centre = (x / (3.0 * area), y / (3.0 * area))
        else:
            self.centre = tuple((self.low[i] + self.high[i]) * 0.5 for i in range(2))

    def size(self, axis):
        return self.high[axis] - self.low[axis]

    def contains(self, point):
        x, y = point
        inside = False
        for (ax, ay), (bx, by) in zip(self.points, self.points[1:] + self.points[:1]):
            if (ay > y) != (by > y) and x < ax + (y - ay) / (by - ay) * (bx - ax):
                inside = not inside
        return inside


class _Slicer:
    """Cross-sections of the mesh across one axis. The plane's two axes are the other two, in the order X, Y, Z."""

    BIN = 0.02

    def __init__(self, vertices, triangles, axis):
        self.vertices = vertices
        self.axis = axis
        self.plane = tuple(i for i in range(3) if i != axis)
        self.bins = {}
        for triangle in triangles:
            values = [vertices[i][axis] for i in triangle]
            for key in range(math.floor(min(values) / self.BIN), math.floor(max(values) / self.BIN) + 1):
                self.bins.setdefault(key, []).append(triangle)

    def loops(self, level):
        """The outer loops of the section at `level`, crumbs left out."""
        points = {}
        links = {}
        axis = self.axis
        u, v = self.plane
        for triangle in self.bins.get(math.floor(level / self.BIN), ()):
            above = [self.vertices[i][axis] > level for i in triangle]
            if above[0] == above[1] == above[2]:
                continue
            crossed = []
            for first, second in ((0, 1), (1, 2), (2, 0)):
                if above[first] == above[second]:
                    continue
                a, b = sorted((triangle[first], triangle[second]))
                if (a, b) not in points:
                    start, end = self.vertices[a], self.vertices[b]
                    t = (level - start[axis]) / (end[axis] - start[axis])
                    points[(a, b)] = (start[u] + (end[u] - start[u]) * t, start[v] + (end[v] - start[v]) * t)
                crossed.append((a, b))
            links.setdefault(crossed[0], []).append(crossed[1])
            links.setdefault(crossed[1], []).append(crossed[0])
        loops = []
        seen = set()
        # An open chain (a hole in the mesh) is walked from one of its ends.
        for start in sorted(links, key=lambda key: len(links[key])):
            if start in seen:
                continue
            chain = []
            key = start
            while key is not None:
                seen.add(key)
                chain.append(points[key])
                key = next((other for other in links[key] if other not in seen), None)
            if len(chain) >= 3:
                loop = _Loop(chain)
                if loop.size(0) * loop.size(1) >= MIN_LOOP_SIDE**2:
                    loops.append(loop)
        return [
            loop for loop in loops if not any(other.area > loop.area and other.contains(loop.points[0]) for other in loops)
        ]


def _nearest(loops, point):
    return min(loops, key=lambda loop: math.dist(loop.centre, point), default=None)


def _lerp(a, b, t):
    return a + (b - a) * t


def _central(loops, x):
    """The loop of the torso, the neck or the head in a horizontal section: the one around the middle, else the nearest to it."""
    around = [loop for loop in loops if loop.low[0] <= x <= loop.high[0]]
    if around:
        return max(around, key=lambda loop: loop.area)
    return min(loops, key=lambda loop: abs(loop.centre[0] - x), default=None)


class _Legs:
    def __init__(self, up):
        levels = [up.loops(level) for level in LEG_LEVELS]
        if any(len(loops) != 2 for loops in levels):
            _refuse("the model does not stand on two legs")
        first, second = levels[0]
        if abs(first.centre[1] - second.centre[1]) > abs(first.centre[0] - second.centre[0]):
            _refuse("the model faces sideways (its front must be +Z)")
        self.middle = sum(loop.centre[0] for loops in levels for loop in loops) / (2 * len(levels))
        # Each side's loop centre by level, followed from the lowest level up to the crotch
        self.track = {1: [], -1: []}
        centres = {sign: loop.centre for sign, loop in zip((1, -1), sorted(levels[0], key=lambda loop: -loop.centre[0]))}
        level = LEG_LEVELS[0]
        self.crotch = None
        while level <= MAX_CROTCH and self.crotch is None:
            loops = up.loops(level)
            found = {sign: _nearest(loops, centres[sign]) for sign in centres}
            if found[1] is None:
                break
            if found[1] is found[-1]:
                self.crotch = level
                break
            for sign, loop in found.items():
                centres[sign] = loop.centre
                self.track[sign].append((level, loop.centre))
            level += SLICE_STEP
        if self.crotch is None:
            _refuse("the model has no two legs that join a torso")

    def centre(self, sign, level):
        """The centre of the leg's section at the level nearest to `level`."""
        return min(self.track[sign], key=lambda entry: abs(entry[0] - level))[1]


def _foot(vertices, legs, sign):
    """The ankle's (x, y) and how far the foot reaches: (ankle, toe y, heel y)."""
    ankle = legs.centre(sign, ANKLE_HEIGHT + ANKLE_PROBE)
    foot = [v for v in vertices if v[2] < FOOT_HEIGHT and abs(v[0] - ankle[0]) < FOOT_HALF_WIDTH]
    if not foot:
        _refuse("the model does not stand on two legs")
    return ankle, min(v[1] for v in foot), max(v[1] for v in foot)


class _Arm:
    """The free part of one arm, followed in sections across X from its outermost point to where it meets the body."""

    def __init__(self, across, vertices, middle, crotch, sign):
        self.sign = sign
        self.tip = tip = max((v for v in vertices if v[2] > crotch), key=lambda v: sign * v[0])
        # (x, y, z, area, height) of each section
        self.sections = []
        centre = (tip[1], tip[2])
        tallest = 0.0
        x = tip[0] - sign * SLICE_STEP * 0.5
        while sign * (x - middle) > 0.0:
            loop = _nearest(across.loops(x), centre)
            if loop is None:
                if self.sections:
                    break
                x -= sign * SLICE_STEP
                continue
            height = loop.size(1)
            merged = height > MAX_ARM_SECTION or (height > MERGE_MIN_SECTION and height > tallest * MERGE_JUMP)
            if merged or (self.sections and math.dist(loop.centre, centre) > MAX_CENTRE_STEP):
                break
            centre = loop.centre
            tallest = height
            self.sections.append((x, centre[0], centre[1], loop.area, height))
            x -= sign * SLICE_STEP
        if len(self.sections) < 4:
            self._refuse()
        self._fit_axis()

    def _refuse(self):
        _refuse("the model has no two arms standing clear of the body (an arm merged with the torso, or hanging against it)")

    def _fit_axis(self):
        """Least squares of y and z over x."""
        outer, inner = self.sections[0][0], self.sections[-1][0]
        chosen = [
            s for s in self.sections if AXIS_FROM <= abs(s[0] - outer) / max(abs(inner - outer), SLICE_STEP) <= AXIS_TO
        ]
        if len(chosen) < 3:
            self._refuse()
        mean = [sum(s[i] for s in chosen) / len(chosen) for i in range(3)]
        spread = sum((s[0] - mean[0]) ** 2 for s in chosen)
        self.mean = mean
        self.slope = [sum((s[0] - mean[0]) * (s[i] - mean[i]) for s in chosen) / spread for i in (1, 2)]
        droop = math.degrees(math.atan(abs(self.slope[1])))
        length = abs(inner - outer) * math.hypot(1.0, *self.slope)
        if droop > MAX_ARM_DROOP_DEGREES or length < MIN_FREE_ARM:
            self._refuse()

    def armpit(self):
        """The height of the underside of the arm where it meets the body."""
        x, _y, z, _area, height = self.sections[-1]
        return z - height * 0.5

    def on_axis(self, x):
        return (x, self.mean[1] + self.slope[0] * (x - self.mean[0]), self.mean[2] + self.slope[1] * (x - self.mean[0]))

    def centre(self, x):
        """The centre of the section at `x`, on the axis where no section was taken."""
        nearest = min(self.sections, key=lambda s: abs(s[0] - x))
        if abs(nearest[0] - x) > SLICE_STEP * 2:
            return self.on_axis(x)
        return (x, nearest[1], nearest[2])

    def hand_tip(self, vertices, shoulder):
        direction = (self.sign, self.sign * self.slope[0], self.sign * self.slope[1])
        scale = math.hypot(*direction)
        direction = tuple(c / scale for c in direction)
        length = max(
            sum((v[i] - shoulder[i]) * direction[i] for i in range(3))
            for v in vertices
            if math.dist(v, self.tip) < HAND_REACH
        )
        return tuple(shoulder[i] + direction[i] * length for i in range(3))

    def wrist_x(self, shoulder_x, tip_x):
        """The narrowest section before a wider hand, else a share of the arm."""
        span = tip_x - shoulder_x
        window = [s for s in self.sections if WRIST_FROM <= (s[0] - shoulder_x) / span <= WRIST_TO]
        if len(window) >= 3:
            narrowest = min(window[1:-1], key=lambda s: s[3])
            beyond = [s[3] for s in window if self.sign * (s[0] - narrowest[0]) > 0.0]
            if beyond and max(beyond) > narrowest[3] * WRIST_NARROWING:
                return narrowest[0]
        return shoulder_x + span * WRIST_SHARE


def _arm_joints(arm, up, vertices, middle):
    sign = arm.sign
    torso = _central(up.loops(arm.armpit() - ARMPIT_DROP), middle)
    if torso is None:
        arm._refuse()
    shoulder = arm.on_axis(middle + sign * (torso.size(0) * 0.5 + SHOULDER_OUT))
    tip = arm.hand_tip(vertices, shoulder)
    wrist = arm.centre(arm.wrist_x(shoulder[0], tip[0]))
    elbow = arm.centre(_lerp(shoulder[0], wrist[0], ELBOW_SHARE))
    return {"shoulder": shoulder, "elbow": elbow, "wrist": wrist, "hand_tip": tip}


def _neck(up, middle, shoulder_z, top):
    """The levels the neck spans: (base, head's base)."""
    sections = []
    narrowest = None
    level = shoulder_z
    while level < top - MIN_HEAD_HEIGHT * 0.5:
        loop = _central(up.loops(level), middle)
        if loop is None:
            break
        sections.append((level, loop.area))
        if narrowest is None or loop.area < narrowest[1]:
            narrowest = (len(sections) - 1, loop.area)
        elif loop.area > narrowest[1] * NECK_GROWTH:
            break
        level += SLICE_STEP
    if narrowest is None or sections[-1][1] <= narrowest[1] * NECK_GROWTH:
        _refuse("the model has no head above the shoulders")
    low = high = narrowest[0]
    while low > 0 and sections[low - 1][1] <= narrowest[1] * NECK_SPAN:
        low -= 1
    while high + 1 < len(sections) and sections[high + 1][1] <= narrowest[1] * NECK_SPAN:
        high += 1
    if top - sections[high][0] < MIN_HEAD_HEIGHT:
        _refuse("the model has no head above the shoulders")
    return sections[low][0], sections[high][0]


def _mirrored(left, right, middle):
    """The mean of a left joint and the mirror of the right one, as the pair (left, right)."""
    out = (left[0] - middle + middle - right[0]) * 0.5
    y, z = (left[1] + right[1]) * 0.5, (left[2] + right[2]) * 0.5
    return (middle + out, y, z), (middle - out, y, z)


def _fit_normalised(vertices, triangles):
    up = _Slicer(vertices, triangles, 2)
    legs = _Legs(up)
    middle = legs.middle

    feet = {sign: _foot(vertices, legs, sign) for sign, _ in SIDES}
    forward = sum(ankle[1] - toe for ankle, toe, _heel in feet.values())
    backward = sum(heel - ankle[1] for ankle, _toe, heel in feet.values())
    if backward > forward * BACKWARD_RATIO:
        _refuse("the model's feet point backwards (its front must be +Z)")

    across = _Slicer(vertices, triangles, 0)
    hip_z = legs.crotch + HIP_ABOVE_CROTCH
    sides = {}
    for sign, side in SIDES:
        arm = _Arm(across, vertices, middle, legs.crotch, sign)
        joints = _arm_joints(arm, up, vertices, middle)
        ankle, toe_y, _heel = feet[sign]
        thigh = legs.centre(sign, legs.crotch - THIGH_DROP)
        knee_z = _lerp(hip_z, ANKLE_HEIGHT, KNEE_SHARE)
        joints["hip"] = (thigh[0], thigh[1], hip_z)
        joints["knee"] = (*legs.centre(sign, knee_z), knee_z)
        joints["ankle"] = (*ankle, ANKLE_HEIGHT)
        joints["ball"] = (ankle[0], _lerp(ankle[1], toe_y, BALL_SHARE), TOE_HEIGHT)
        joints["toe_tip"] = (ankle[0], toe_y, TOE_HEIGHT)
        sides[side] = joints

    for name in sides["L"]:
        left, right = sides["L"][name], sides["R"][name]
        if math.dist(left, (2 * middle - right[0], right[1], right[2])) > MAX_ASYMMETRY:
            _refuse("the two sides of the model differ too much")
        sides["L"][name], sides["R"][name] = _mirrored(left, right, middle)

    top = max(v[2] for v in vertices)
    shoulder_z = sides["L"]["shoulder"][2]
    neck_z, head_z = _neck(up, middle, shoulder_z, top)

    def back(level):
        loop = _central(up.loops(level), middle)
        if loop is None:
            _refuse("the model has no torso between its legs and its head")
        return (middle, loop.centre[1], level)

    landmarks = {
        "hips": (middle, (sides["L"]["hip"][1] + sides["R"]["hip"][1]) * 0.5, hip_z),
        "spine": back(_lerp(hip_z, neck_z, SPINE_SHARE)),
        "chest": back(_lerp(hip_z, neck_z, CHEST_SHARE)),
        "neck": back(neck_z),
        "head": back(head_z),
    }
    landmarks["head_top"] = (middle, landmarks["head"][1], top)
    torso_y = back(shoulder_z)[1]
    for sign, side in SIDES:
        sides[side]["clavicle"] = (middle + sign * CLAVICLE_OUT, torso_y, shoulder_z)
        for name, point in sides[side].items():
            landmarks[f"{name}.{side}"] = point
    return landmarks


def require_standing(low, high):
    """Refuses a model whose box, from `low` to `high`, is not that of something standing."""
    height = high[2] - low[2]
    if height <= 0.0 or max(high[0] - low[0], high[1] - low[1]) > height * LYING_EXTENT:
        _refuse("the model lies down")


def fit(vertices, triangles):
    """The landmarks of the humanoid whose watertight proxy is `vertices` ((x, y, z) each) and `triangles` (index triples)."""
    if not vertices or not triangles:
        _refuse("the model has no surface")
    low = [min(v[i] for v in vertices) for i in range(3)]
    high = [max(v[i] for v in vertices) for i in range(3)]
    require_standing(low, high)
    height = high[2] - low[2]
    origin = ((low[0] + high[0]) * 0.5, (low[1] + high[1]) * 0.5, low[2])
    normalised = [tuple((v[i] - origin[i]) / height for i in range(3)) for v in vertices]
    landmarks = _fit_normalised(normalised, triangles)
    return {name: tuple(point[i] * height + origin[i] for i in range(3)) for name, point in landmarks.items()}


def cut_weights(weights, count):
    """The `count` largest of {bone: weight}, each less the largest one left out, so that a vertex's weights change smoothly where
    two bones trade places at the cut (a plain cut creases the surface there). Not normalised."""
    ranked = sorted(weights.items(), key=lambda item: -item[1])
    if len(ranked) <= count:
        return dict(ranked)
    dropped = ranked[count][1]
    kept = {name: weight - dropped for name, weight in ranked[:count] if weight > dropped}
    # All equal: there is nothing to subtract from
    return kept or dict(ranked[:count])
