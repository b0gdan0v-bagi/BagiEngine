"""The checks of the writer that no export of the importer's tests reaches: the clips and the size of the file."""

import pytest

import skeleton_xml
from skeleton_xml import Bone, BoneTimeline, Clip, DrawOrderKey, Key, Skeleton, SkeletonError, Skin, Slot, render


def with_clip(**parts) -> Skeleton:
    return Skeleton(bones=[Bone("root")], slots=[Slot("a"), Slot("b")], skins=[Skin("default")], clips=[Clip("walk", duration=2000.0, **parts)])


def rotate(*keys: Key) -> Skeleton:
    return with_clip(boneTimelines=[BoneTimeline(0, rotate=list(keys))])


@pytest.mark.parametrize(
    "skeleton, sentence",
    [
        # 1000.000001 and 1000.000002 are one number in the single precision the engine keeps
        (rotate(Key(time=1000.000001), Key(time=1000.000002)), "does not come after"),
        (rotate(Key(time=2001.0)), "outside 0 to"),
        (rotate(Key(curve="Bezier", cx1=1.5)), "bezier control"),
        (rotate(Key(v0=float("inf"))), "not a finite number"),
        (with_clip(drawOrder=[DrawOrderKey(order=[0, 0])]), "every slot once"),
    ],
)
def test_a_clip_the_engine_refuses_is_not_written(skeleton, sentence):
    with pytest.raises(SkeletonError, match=sentence) as raised:
        render(skeleton)
    assert "clip 'walk'" in raised.value.where


def test_a_file_over_the_readers_size_is_not_written(monkeypatch):
    monkeypatch.setattr(skeleton_xml, "MAX_XML_DOCUMENT_BYTES", 64)
    with pytest.raises(SkeletonError, match="the reader takes"):
        render(with_clip())
