"""The animations of a glTF file as clips: how the keys are chosen, what spells an angle and a mirror, events, warnings and refusals."""

import pytest

import gltf_clips
from make_gltf_fixtures import FLOAT, about, animate
from test_gltf_import import chain, convert, refusal

STILL = (0.0, 0.0, 0.0)
UP = (0.0, 1.0, 0.0)  # the rest place of b1 in b0: a metre along it
ONE = (1.0, 1.0, 1.0)
TURN = (1, "rotation", [0.0, 1.0], [about(2, 0.0), about(2, 30.0)])


def animated(*channels, **members):
    """`chain()` with one animation: b0 is node 0, b1 node 1 a metre along it, the skinned mesh node 2."""
    glb = chain()
    animate(glb, list(channels), **members)
    return glb


def clip_of(glb):
    skeleton, lines = convert(glb.bytes())
    (clip,) = skeleton.clips
    return clip, lines


def keys(clip, bone: int, channel: str) -> list[tuple]:
    """`(time, v0, v1, curve)` of a channel, empty without one."""
    line = next((line for line in clip.boneTimelines if line.bone == bone), None)
    return [(key.time, key.v0, key.v1, key.curve) for key in getattr(line, channel)] if line else []


def value_at(channel: list[tuple], time: float) -> tuple[float, float]:
    """What the engine makes of the keys."""
    before = [key for key in channel if key[0] <= time][-1]
    after = next((key for key in channel if key[0] > time), None)
    if after is None or before[3] == "Stepped":
        return before[1], before[2]
    place = (time - before[0]) / (after[0] - before[0])
    return tuple(a + (b - a) * place for a, b in zip(before[1:3], after[1:3]))


def test_a_key_a_frame_that_a_line_gives_is_dropped_and_what_stays_at_the_setup_has_no_channel():
    frames = [frame / 30 for frame in range(31)]
    clip, lines = clip_of(
        animated(
            (1, "rotation", frames, [about(2, 60.0 * time) for time in frames]),
            (1, "translation", frames, [UP] * 31),
            (1, "scale", frames, [(1.0, 2.0, 1.0)] * 31),
            (0, "rotation", frames, [about(2, 0.0)] * 31),
        )
    )
    assert [line.bone for line in clip.boneTimelines] == [1]
    assert [(time, v0, curve) for time, v0, _, curve in keys(clip, 1, "rotate")] == [(0, 0, "Linear"), (1, -60, "Linear")]
    assert keys(clip, 1, "scale") == [(0, 2, 1, "Linear")]
    assert not keys(clip, 1, "translate") and not keys(clip, 1, "shear")
    assert (clip.name, clip.duration, lines) == ("clip0", 1.0, [])


def test_a_long_drift_below_the_tolerance_is_not_trimmed_away():
    times = [float(at) for at in range(400)]
    clip, _ = clip_of(animated((1, "translation", times, [(0.0, 1.0 + 1e-6 * at, 0.0) for at in range(400)])))
    assert value_at(keys(clip, 1, "translate"), 399.0)[0] == pytest.approx(100 * 1e-6 * 399, abs=0.01)


def test_a_step_is_a_stepped_key():
    clip, _ = clip_of(animated((1, "translation", [0.0, 0.5, 1.0], [UP, (0.0, 2.0, 0.0), UP], "STEP")))
    assert keys(clip, 1, "translate") == [(0, 0, 0, "Stepped"), (0.5, 100, 0, "Stepped"), (1, 0, 0, "Linear")]


def test_a_jump_after_a_moving_stretch_stays_a_jump():
    glb = chain()
    # A node between the bones that is none: it moves b1 along a line, b1 itself jumps
    glb.document["nodes"][0]["children"] = [glb.add("nodes", {"name": "between", "children": [1]})]
    animate(glb, [(3, "translation", [0.0, 1.0], [STILL, UP]), (1, "translation", [0.0, 1.0], [UP, (0.0, 3.0, 0.0)], "STEP")])
    translate = keys(clip_of(glb)[0], 1, "translate")
    assert [(time, v0, curve) for time, v0, _, curve in translate] == [(0, 0, "Linear"), (0.999, 99.9, "Stepped"), (1, 300, "Linear")]


def test_a_turn_goes_on_past_a_half_and_a_full_turn():
    clip, _ = clip_of(animated((1, "rotation", [0.0, 1.0, 2.0, 3.0], [about(2, turn) for turn in (0.0, 150.0, 300.0, 450.0)])))
    assert [(time, v0) for time, v0, _, _ in keys(clip, 1, "rotate")] == [(0, 0), (3, -450)]
    assert not keys(clip, 1, "scale")


@pytest.mark.parametrize(
    "axis, value",
    [(1, "v0"), (0, "v1")],
    ids=["along the bone", "across it"],
)
def test_a_scale_through_zero_mirrors_one_axis_and_turns_nothing(axis, value):
    mirrored = tuple(-1.0 if at == axis else 1.0 for at in range(3))
    clip, lines = clip_of(animated((1, "scale", [0.0, 1.0, 2.0], [ONE, mirrored, ONE])))
    expected = (-1.0, 1.0) if value == "v0" else (1.0, -1.0)
    assert [(time, v0, v1) for time, v0, v1, _ in keys(clip, 1, "scale")] == [(0, 1, 1), (1, *expected), (2, 1, 1)]
    assert not keys(clip, 1, "rotate") and not keys(clip, 1, "shear")
    assert lines == []


def test_a_cubic_spline_is_baked_along_its_curve():
    # From rest to rest with a tangent of 4 along the bone at the start: at the middle it is 4 * (t^3 - 2t^2 + t) = 0.5 further
    values = [STILL, UP, (0.0, 4.0, 0.0), STILL, UP, STILL]
    clip, _ = clip_of(animated((1, "translation", [0.0, 1.0], values, "CUBICSPLINE")))
    translate = keys(clip, 1, "translate")
    assert len(translate) > 8
    assert value_at(translate, 0.5) == pytest.approx((50.0, 0.0), abs=0.2)
    assert value_at(translate, 0.25) == pytest.approx((56.25, 0.0), abs=0.2)


def test_times_closer_than_a_tenth_of_a_millisecond_are_one():
    clip, _ = clip_of(animated((1, "translation", [0.0, 1.0], [UP, (0.0, 2.0, 0.0)]), (1, "rotation", [0.0, 1.00005], [about(2, 0.0), about(2, 30.0)])))
    assert [key[0] for key in keys(clip, 1, "translate")] == [key[0] for key in keys(clip, 1, "rotate")] == [0, 1.00005]


def test_the_duration_counts_dropped_channels_and_events():
    events = [{"name": "late", "time": 3.0}]
    glb = chain()
    animate(glb, [(1, "rotation", [0.0, 1.0], [about(2, 0.0), about(2, 30.0)]), (2, "translation", [0.0, 2.0], [STILL, UP])])
    assert clip_of(glb)[0].duration == 2.0
    glb.document["animations"][0]["extras"] = {"events": events}
    assert clip_of(glb)[0].duration == 3.0


def test_what_a_clip_cannot_hold_warns():
    glb = chain()
    animate(glb, [(1, "translation", [0.0, 1.0], [UP, (0.0, 1.0, 0.5)]), (2, "translation", [0.0, 1.0], [STILL, UP])], name="sway")
    weights = {"input": glb.accessor("SCALAR", FLOAT, [0.0]), "output": glb.accessor("SCALAR", FLOAT, [0.0])}
    animation = glb.document["animations"][0]
    animation["channels"].append({"sampler": len(animation["samplers"]), "target": {"node": 2, "path": "weights"}})
    animation["samplers"].append(weights)
    clip, lines = clip_of(glb)
    assert clip.boneTimelines == []
    assert lines == [
        "warning: clip 'sway' node 'skin': its animation moves no bone, dropped",
        "warning: clip 'sway': the animation of morph target weights (shape keys) is not supported, dropped",
        "warning: bone 'b1': an animation moves it in depth, which is dropped",
    ]


def test_an_animated_child_of_a_flattened_bone_keeps_its_setup_place():
    clip, lines = clip_of(animated((0, "scale", [0.0, 1.0], [ONE, (0.0, 0.0, 0.0)]), TURN))
    assert lines == ["warning: clip 'clip0' bone 'b1': its parent is flattened, it keeps its setup place there"]
    assert keys(clip, 0, "scale")[-1][:3] == (1, 0, 0)


def test_events_keep_their_values_and_an_unknown_key_warns():
    events = [{"name": "hit", "time": 0.5, "int": 2.0, "float": 1.5, "string": "x", "sound": "boom"}, {"name": "hit"}]
    clip, lines = clip_of(animated((1, "rotation", [0.0], [about(2, 0.0)]), extras={"events": events}))
    assert [(event.name, event.time, event.intValue, event.floatValue, event.stringValue) for event in clip.events] == [
        ("hit", 0.5, 2, 1.5, "x"),
        ("hit", 0.0, 0, 0.0, ""),
    ]
    assert lines == ["warning: clip 'clip0' event 0: its key 'sound' is not supported, dropped"]


@pytest.mark.parametrize(
    "events, sentence",
    [
        (7, "clip 'clip0' events: expected a list, or a text that holds one"),
        ("[{", "clip 'clip0' events: the text does not parse as JSON"),
        ('{"name": "a"}', "expected a list"),
        ([1], "clip 'clip0' event 0: expected an object"),
        ([{"time": 1}], "no 'name'"),
        ([{"name": "a", "time": -1}], "the time -1 is not 0 to"),
        ([{"name": "a", "time": float("nan")}], "the time nan is not 0 to"),
        ([{"name": "a", "int": 1.5}], "expected a whole number"),
        ([{"name": "a", "int": 1 << 40}], "does not fit 32 bits"),
        ([{"name": "a", "float": "1"}], "expected a number"),
        ([{"name": "a", "string": 1}], "expected a text"),
    ],
)
def test_events_that_cannot_be_read_are_one_refusal(events, sentence):
    assert sentence in refusal(animated((1, "rotation", [0.0], [about(2, 0.0)]), extras={"events": events}).bytes())


@pytest.mark.parametrize(
    "channels, sentence",
    [
        ([(1, "rotation", [1.0, 1.0], [about(2, 0.0)] * 2)], "the key times do not rise"),
        ([(1, "rotation", [-1.0], [about(2, 0.0)])], "a key time is not 0 to"),
        ([(1, "rotation", [4000.0], [about(2, 0.0)])], "a key time is not 0 to"),
        ([(1, "rotation", [0.0, 1.0], [about(2, 0.0)])], "1 values for 2 keys of LINEAR"),
        ([(1, "translation", [0.0], [UP], "CUBICSPLINE")], "1 values for 1 keys of CUBICSPLINE"),
        ([TURN, TURN], "a second channel of the rotation of its node"),
    ],
    ids=["times stand", "a negative time", "too late", "values short", "no tangents", "twice"],
)
def test_a_broken_animation_is_one_refusal(channels, sentence):
    assert sentence in refusal(animated(*channels).bytes())


def test_more_animations_than_clips_are_refused(monkeypatch):
    monkeypatch.setattr(gltf_clips, "MAX_CLIPS", 0)
    assert "1 animations, the limit is 0 clips" in refusal(animated(TURN).bytes())


def test_an_animated_node_with_a_matrix_is_refused():
    glb = animated(TURN)
    glb.document["nodes"][1]["matrix"] = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1, 0, 1]
    assert "its node is animated and has a matrix" in refusal(glb.bytes())


@pytest.mark.parametrize("limit, sentence", [("MAX_SOURCE_KEYS", "keys in the source"), ("MAX_SAMPLED_MATRICES", "too long to convert")])
def test_an_animation_past_what_is_worked_through_is_refused(limit, sentence, monkeypatch):
    monkeypatch.setattr(gltf_clips, limit, 3)
    assert sentence in refusal(animated(TURN, (0, "rotation", [0.0, 1.0], [about(2, 0.0), about(2, 30.0)])).bytes())
