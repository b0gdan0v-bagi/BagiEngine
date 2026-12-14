"""The animations of hand-written exports as clips: the spellings of 3.8 and 4.x, the merge of curves into keys, the warnings and refusals."""

import pytest

import spine_clips
import spine_import
from skeleton_xml import render

BEZIER = (0.25, 0.0, 0.75, 1.0)


def convert(animation: dict, version: str = "4.1.24", **parts) -> tuple[object, list[str]]:
    """The one clip of an export of the bone `arm` and the slots `a`, `b`, `c`, and what was warned about."""
    source = {
        "skeleton": {"spine": version},
        "bones": [{"name": "arm"}],
        "slots": [{"name": name, "bone": "arm", "color": "80808080"} for name in "abc"],
        "events": {"step": {"int": 3, "float": 1.5, "string": "left"}},
        "animations": {"walk": animation},
    } | parts
    warnings = spine_import.Warnings()
    skeleton = spine_import.Converter(source, "", warnings).convert("out")
    render(skeleton)  # what these tests convert must be writable too
    return skeleton.clips[0], warnings.lines()


def bone(**timelines) -> dict:
    return {"bones": {"arm": timelines}}


def slot(**timelines) -> dict:
    return {"slots": {"a": timelines}}


def channel(animation: dict, name: str, version: str = "4.1.24") -> list:
    return getattr(convert(animation, version)[0].boneTimelines[0], name)


def point_of_curve(controls: tuple, values: tuple, s: float) -> tuple[float, float]:
    """A point of the cubic from (0, values[0]) to (1, values[1]) at the parameter s: no solving, so it owes nothing to the importer."""
    cx1, cy1, cx2, cy2 = controls
    weights = ((1 - s) ** 3, 3 * (1 - s) ** 2 * s, 3 * (1 - s) * s**2, s**3)
    x = sum(weight * control for weight, control in zip(weights, (0.0, cx1, cx2, 1.0)))
    y = sum(weight * control for weight, control in zip(weights, (values[0], values[0] + cy1 * (values[1] - values[0]), values[0] + cy2 * (values[1] - values[0]), values[1])))
    return x, y


def linear_value(keys: list, time: float, field: str) -> float:
    before = max((key for key in keys if key.time <= time), key=lambda key: key.time)
    after = next((key for key in keys if key.time > time), before)
    share = 0.0 if after is before or before.curve == "Stepped" else (time - before.time) / (after.time - before.time)
    return getattr(before, field) + (getattr(after, field) - getattr(before, field)) * share


def test_the_same_motion_spelled_as_3_8_and_as_4_x_is_the_same_clip():
    old = bone(rotate=[{"curve": 0.25, "c3": 0.75}, {"time": 1, "angle": 90}], translate=[{"curve": 0.25, "c3": 0.75}, {"time": 1, "x": 4, "y": 2}])
    old |= slot(color=[{"color": "000000ff", "curve": 0.25, "c3": 0.75}, {"time": 1, "color": "ff0000ff"}])
    new = bone(rotate=[{"curve": [0.25, 0, 0.75, 90]}, {"time": 1, "value": 90}], translate=[{"curve": [0.25, 0, 0.75, 4, 0.25, 0, 0.75, 2]}, {"time": 1, "x": 4, "y": 2}])
    new |= slot(rgba=[{"color": "000000ff", "curve": [0.25, 0, 0.75, 1, 0.25, 0, 0.75, 0, 0.25, 0, 0.75, 0, 0.25, 1, 0.75, 1]}, {"time": 1, "color": "ff0000ff"}])

    old_clip, old_warnings = convert(old, "3.8.99")
    new_clip, new_warnings = convert(new)

    assert old_clip == new_clip and old_warnings == new_warnings == []
    rotate = old_clip.boneTimelines[0].rotate
    assert (rotate[0].curve, rotate[0].cx1, rotate[0].cy1, rotate[0].cx2, rotate[0].cy2) == ("Bezier", *BEZIER)
    assert [key.v0 for key in rotate] == [0, -90]
    assert [(key.curve, key.v0) for key in old_clip.slotTimelines[0].color] == [("Bezier", 0), ("Linear", 255)]


def test_3_8_turns_the_shortest_way_and_4_x_as_written():
    keys = [{"angle": 170}, {"time": 1, "angle": -170}, {"time": 2, "angle": 10}]
    assert [key.v0 for key in channel(bone(rotate=keys), "rotate", "3.8.99")] == [-170, -190, -370]
    assert [key.v0 for key in channel(bone(rotate=[{"value": 170}, {"time": 1, "value": -170}]), "rotate")] == [-170, 170]


def test_a_half_turn_of_3_8_goes_forwards():
    assert [key.v0 for key in channel(bone(rotate=[{}, {"time": 1, "angle": -180}]), "rotate", "3.8.99")] == [0, -180]


def test_axes_with_different_curves_are_baked_to_follow_both():
    other = (0.5, 0.0, 0.5, 1.0)
    curve = [0.25, 0, 0.75, 10, 0.5, 0, 0.5, 20]
    clip, warnings = convert(bone(translate=[{"curve": curve}, {"time": 1, "x": 10, "y": 20}]))
    keys = clip.boneTimelines[0].translate

    assert len(keys) == 31 and all(key.curve == "Linear" for key in keys)
    for step in range(1, 20):
        time, x = point_of_curve(BEZIER, (0, 10), step / 20)
        assert linear_value(keys, time, "v0") == pytest.approx(x, abs=0.02)
        time, y = point_of_curve(other, (0, -20), step / 20)
        assert linear_value(keys, time, "v1") == pytest.approx(y, abs=0.05)
    assert warnings == ["warning: clip 'walk' bone 'arm' translate: the curves do not fit one curve a key, baked into linear keys"]


def test_equal_curves_of_two_axes_stay_one_bezier():
    keys = channel(bone(translate=[{"curve": [0.5, 0, 1.5, 10, 0.5, 0, 1.5, -20]}, {"time": 2, "x": 10, "y": -20}]), "translate")
    assert [(key.curve, key.cx1, key.cx2) for key in keys] == [("Bezier", 0.25, 0.75), ("Linear", 0, 1)]


def test_a_stepped_axis_beside_a_linear_one_jumps_at_the_end():
    keys = channel(bone(translatex=[{"curve": "stepped"}, {"time": 1, "value": 5}], translatey=[{}, {"time": 1, "value": 30}]), "translate")

    assert (keys[-2].time, keys[-2].curve, keys[-2].v0) == (0.999, "Stepped", 0)
    assert keys[-2].v1 == pytest.approx(-29.97)
    assert (keys[-1].time, keys[-1].v0, keys[-1].v1) == (1, 5, -30)
    assert all(key.v0 == 0 for key in keys[:-1])


def test_a_bezier_that_another_axis_splits_is_baked():
    keys, warnings = convert(bone(translatex=[{"curve": [0.5, 0, 0.5, 8]}, {"time": 1, "value": 8}], translatey=[{}, {"time": 0.5, "value": 2}]))
    line = keys.boneTimelines[0].translate
    assert len(warnings) == 1 and len(line) == 31
    assert linear_value(line, 0.5, "v0") == pytest.approx(4)  # the symmetric curve is at its middle halfway


def test_a_bulge_between_equal_values_is_baked():
    keys = channel(bone(rotate=[{"value": 5, "curve": [0.25, 45, 0.75, 45]}, {"time": 1, "value": 5}]), "rotate")
    assert min(key.v0 for key in keys) == pytest.approx(-35, abs=0.1)  # 3/4 of the way to the controls, negated
    assert keys[0].v0 == keys[-1].v0 == -5


def test_a_value_that_does_not_change_asks_nothing_of_the_curve():
    keys, warnings = convert(bone(translate=[{"curve": [0.25, 0, 0.75, 10, 0.1, 0, 0.9, 0]}, {"time": 1, "x": 10}]))
    assert warnings == [] and [key.curve for key in keys.boneTimelines[0].translate] == ["Bezier", "Linear"]


def test_a_control_time_off_by_rounding_is_clamped():
    keys = channel(bone(rotate=[{"curve": [0.0, 0, 0.034, 9]}, {"time": 0.0333, "value": 9}]), "rotate")
    assert keys[0].cx2 == 1


def test_a_late_first_key_has_the_setup_before_it():
    clip, warnings = convert(bone(scale=[{"time": 0.5, "x": 3, "y": 3}]) | slot(rgba=[{"time": 0.5, "color": "ff0000ff"}]))
    scale, color = clip.boneTimelines[0].scale, clip.slotTimelines[0].color
    assert [(key.time, key.v0, key.curve) for key in scale] == [(0, 1, "Stepped"), (0.5, 3, "Linear")]
    assert [(key.time, key.v0, key.v1, key.curve) for key in color] == [(0, 128, 128, "Stepped"), (0.5, 255, 0, "Linear")]
    assert warnings == []


def test_attachment_and_draw_order_get_no_key_at_0():
    clip, _ = convert(slot(attachment=[{"time": 0.5, "name": "x"}, {"time": 1}]) | {"drawOrder": [{"time": 0.5}]})
    assert [(key.time, key.name) for key in clip.slotTimelines[0].attachment] == [(0.5, "x"), (1, "")]
    assert [key.time for key in clip.drawOrder] == [0.5]


def test_rgb_and_alpha_make_one_colour_and_a_missing_part_is_the_setup_one():
    both = slot(rgb=[{"color": "ff0000"}, {"time": 1, "color": "00ff00"}], alpha=[{"value": 1}, {"time": 1, "value": 0.2}])
    keys = convert(both)[0].slotTimelines[0].color
    assert [(key.v0, key.v1, key.v2, key.v3) for key in keys] == [(255, 0, 0, 255), (0, 255, 0, pytest.approx(51))]

    keys = convert(slot(alpha=[{"value": 0}, {"time": 1, "value": 1}]))[0].slotTimelines[0].color
    assert [(key.v0, key.v1, key.v2, key.v3) for key in keys] == [(128, 128, 128, 0), (128, 128, 128, 255)]


@pytest.mark.parametrize("name, key", [("twoColor", "light"), ("rgba2", "light"), ("rgb2", "light")])
def test_a_two_colour_timeline_keeps_the_light_colour(name, key):
    clip, warnings = convert(slot(**{name: [{key: "ff0000" if name == "rgb2" else "ff0000ff", "dark": "000000"}]}))
    color = clip.slotTimelines[0].color[0]
    assert (color.v0, color.v1, color.v3) == (255, 0, 128 if name == "rgb2" else 255)
    assert warnings == [f"warning: clip 'walk' slot 'a': the dark colour of '{name}' is not supported, the light one is kept"]


def test_a_draw_order_moves_the_listed_slots_and_fills_in_the_others():
    offsets = [{"slot": "c", "offset": -2}]
    clip, _ = convert({"draworder": [{"offsets": offsets}, {"time": 1}]})
    assert [key.order for key in clip.drawOrder] == [[2, 0, 1], []]


@pytest.mark.parametrize("offsets", [[{"slot": "a", "offset": 3}], [{"slot": "a", "offset": -1}], [{"slot": "a", "offset": 1}, {"slot": "b"}], [{"slot": "a"}, {"slot": "a", "offset": 1}]])
def test_a_draw_order_that_collides_or_leaves_the_list_is_refused(offsets):
    with pytest.raises(spine_import.SkeletonError, match="cannot be moved there"):
        convert({"drawOrder": [{"offsets": offsets}]})


def test_an_event_takes_what_its_key_leaves_out_from_the_definition():
    events = [{"name": "step"}, {"time": 1, "name": "step", "int": -2, "float": 0, "string": "right"}]
    clip, warnings = convert({"events": events})
    assert [(event.time, event.intValue, event.floatValue, event.stringValue) for event in clip.events] == [(0, 3, 1.5, "left"), (1, -2, 0, "right")]
    assert warnings == []


def test_the_duration_counts_what_is_dropped():
    clip, _ = convert(bone(rotate=[{}, {"time": 1}]) | {"deform": {"default": {"a": {"a": [{"time": 2.5}]}}}})
    assert clip.duration == 2.5


@pytest.mark.parametrize(
    "animation, place, sentence",
    [
        ({"deform": {"default": {}}}, "clip 'walk'", "its 'deform' timelines"),
        ({"attachments": {"default": {}}}, "clip 'walk'", "its 'attachments' timelines"),
        ({"ik": {"leg": []}}, "clip 'walk'", "its 'ik' timelines"),
        ({"transform": {"leg": []}}, "clip 'walk'", "its 'transform' timelines"),
        ({"path": {"leg": {}}}, "clip 'walk'", "its 'path' timelines"),
        ({"paths": {"leg": {}}}, "clip 'walk'", "its 'paths' timelines"),
        ({"physics": {"leg": {}}}, "clip 'walk'", "its 'physics' timelines"),
        (bone(inherit=[{"inherit": "noScale"}]), "clip 'walk' bone 'arm'", "the timeline 'inherit'"),
        (slot(sparkle=[{}]), "clip 'walk' slot 'a'", "the timeline 'sparkle'"),
        ({"events": [{"name": "step", "volume": 0.5}]}, "event 'step'", "the sound of an event"),
    ],
)
def test_a_dropped_timeline_is_a_named_warning(animation, place, sentence):
    lines = convert(animation)[1]
    assert len(lines) == 1
    assert lines[0].startswith(f"warning: {place}: ") and sentence in lines[0]


def test_an_event_defined_with_a_sound_is_a_warning():
    assert convert({}, events={"hit": {"audio": "hit.wav"}})[1] == ["warning: event 'hit': the sound of an event ('audio', 'volume', 'balance') is not supported"]


@pytest.mark.parametrize(
    "animation, sentence",
    [
        ({"bones": {"leg": {}}}, "no bone 'leg'"),
        ({"slots": {"z": {}}}, "no slot 'z'"),
        ({"events": [{"name": "jump"}]}, "not defined"),
        ({"drawOrder": [{"offsets": [{"slot": "z"}]}]}, "no slot 'z'"),
        ({"drawOrder": [], "draworder": []}, "both"),
        (bone(rotate=[{"time": 1}, {"time": 1}]), "does not come after"),
        (bone(rotate=[{"time": -1}]), "not 0 to 3600"),
        (bone(rotate=[{"time": 1e9}]), "not 0 to 3600"),
        (bone(rotate=[{"value": float("inf")}, {"time": 1}]), "not a finite number"),
        (bone(rotate=[{"curve": "smooth"}, {"time": 1}]), "unknown curve"),
        (bone(rotate=[{"curve": [0, 0, 1]}, {"time": 1}]), "a curve of 3 numbers, expected 4"),
        (bone(translate=[{"curve": [0, 0, 1, 1]}, {"time": 1}]), "a curve of 4 numbers, expected 8"),
        (bone(rotate=[{"curve": [0, 0, 2, 1]}, {"time": 1, "value": 1}]), "outside the time of its segment"),
        (bone(rotate=[{"curve": [0, float("nan"), 1, 1]}, {"time": 1}]), "not a finite number"),
        (bone(translate=[{}], translatex=[{}]), "two timelines"),
        (slot(rgba=[{"color": "ffffffff"}], alpha=[{}]), "two timelines"),
        (slot(rgba=[{}]), "no 'color'"),
        (slot(alpha=[{"value": 2}]), "not 0 to 1"),
    ],
)
def test_a_broken_animation_is_refused(animation, sentence):
    with pytest.raises(spine_import.SkeletonError) as raised:
        convert(animation)
    assert sentence in str(raised.value) and "\n" not in str(raised.value)


def test_baking_stops_at_the_key_limit(monkeypatch):
    monkeypatch.setattr(spine_clips, "MAX_KEYS", 100)
    with pytest.raises(spine_import.SkeletonError, match="more than 100 keys"):
        convert(bone(rotate=[{"value": 1, "curve": [1, 40, 2, 40]}, {"time": 3600, "value": 1}]))
