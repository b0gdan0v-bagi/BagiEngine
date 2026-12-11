"""The chat's art tools against a fake editor: every refusal sends nothing to the art session, and no path reaches a paid provider."""

import pytest

import agentchat_artgen
from agentchat_artgen import ToolRefused, accept_image, generate_image, generate_status
from bagi_control_client import ControlError

FREE = {"name": "icons", "kind": "image", "provider": "comfyui", "title": "Icons"}
FREE_DEFAULT_PROVIDER = {"name": "plain", "kind": "image"}
PAID_BY_ROW = {"name": "gem-row", "kind": "image", "provider": "comfyui", "price": {"perImage": 0.04}}
PAID_BY_PROVIDER = {"name": "gem", "kind": "image", "provider": "gemini"}
SPENDING_PROVIDER = {"name": "metered", "kind": "image", "provider": "metered"}
NO_PROVIDER_ROW = {"name": "ghost", "kind": "image", "provider": "nowhere"}
SOUND = {"name": "boom", "kind": "audio", "provider": "comfyui"}
BROKEN = {"name": "broken", "kind": "image", "provider": "comfyui", "error": "no workflow"}
PROVIDERS = [
    {"name": "comfyui", "state": "ready"},
    {"name": "gemini", "state": "ready", "price": {"perImage": 0.04}},
    {"name": "metered", "state": "ready", "spend": {"today": 0, "perRun": 1, "perDay": 2}},
]
PRESETS = [FREE, FREE_DEFAULT_PROVIDER, PAID_BY_ROW, PAID_BY_PROVIDER, SPENDING_PROVIDER, NO_PROVIDER_ROW, SOUND, BROKEN]
VARIANTS = [{"seed": 11, "path": "/out/11.png", "kind": "image", "provenance": "/out/11.artgen.json"}, {"seed": 12, "path": "/out/12.png"}]
ACCEPTED = {"sprite": "key", "texturePath": "assets/artgen/key.png", "width": 64, "height": 64, "png": "/x/key.png", "processing": {}}
MUTATING = ("artgen_generate", "artgen_accept")


class FakeEditor:
    """Answers the art methods from a Python state and keeps every request."""

    def __init__(self, connected=True, presets=PRESETS, providers=PROVIDERS, run=None, library=("hero",)):
        self.connected = connected
        self.presets = presets
        self.providers = providers
        self.run = run if run is not None else {}
        self.library = library
        self.requests = []
        self.states_read = 0

    def __call__(self, method, params):
        self.requests.append((method, params))
        if method == "artgen_state":
            self.states_read += 1
            return {"service": {"connected": self.connected, "state": "ready", "reason": "", "presets": self.presets, "providers": self.providers}, "run": self.run}
        if method == "artgen_generate":
            return {"id": 3, "serviceConnected": self.connected}
        if method == "artgen_accept":
            return ACCEPTED
        if method == "doc_snapshot":
            if self.library is None:
                raise ControlError("unknown_document", "no library")
            return {"document": "library:sprites", "snapshot": {"sprites": [{"name": name} for name in self.library]}}
        raise AssertionError(f"unexpected {method}")

    def sent(self, *methods):
        return [request for request in self.requests if request[0] in methods]


def done_run(variants=VARIANTS):
    return {"id": 3, "state": "Done", "preset": "icons", "subject": "a key", "count": 2, "image": 2, "step": 1, "steps": 1, "error": "", "variants": variants}


def test_a_free_preset_starts_a_run_with_the_named_params_and_nothing_else():
    editor = FakeEditor()

    answer = generate_image(editor, "icons", "  a brass key ", 3, 7)

    assert editor.sent(*MUTATING) == [("artgen_generate", {"preset": "icons", "subject": "a brass key", "count": 3, "seed": 7})]
    assert answer == {"started": True, "run": {"id": 3, "serviceConnected": True}}


def test_the_seed_is_left_out_when_not_given_and_a_preset_of_the_default_provider_is_free():
    editor = FakeEditor()

    generate_image(editor, "plain", "a key")

    assert editor.sent("artgen_generate") == [("artgen_generate", {"preset": "plain", "subject": "a key", "count": 4})]


@pytest.mark.parametrize(
    ("preset", "subject", "count", "seed", "reason"),
    [
        ("gem-row", "a key", 4, None, "paid"),
        ("gem", "a key", 4, None, "paid"),
        ("metered", "a key", 4, None, "paid"),
        ("ghost", "a key", 4, None, "paid"),
        ("boom", "a key", 4, None, "images"),
        ("broken", "a key", 4, None, "broken"),
        ("missing", "a key", 4, None, "icons"),
        ("", "a key", 4, None, "name"),
        ("icons", "   ", 4, None, "subject"),
        ("icons", "x" * (agentchat_artgen.MAX_SUBJECT_CHARS + 1), 4, None, "characters"),
        ("icons", "a key", 0, None, "count"),
        ("icons", "a key", 5, None, "count"),
        ("icons", "a key", True, None, "count"),
        ("icons", "a key", 2.5, None, "count"),
        ("icons", "a key", 4, "7", "seed"),
    ],
)
def test_a_refused_request_sends_no_run(preset, subject, count, seed, reason):
    editor = FakeEditor()

    with pytest.raises(ToolRefused, match=reason):
        generate_image(editor, preset, subject, count, seed)

    assert editor.sent(*MUTATING) == []


def test_the_message_for_an_unknown_preset_lists_only_the_free_image_presets():
    with pytest.raises(ToolRefused) as refusal:
        generate_image(FakeEditor(), "missing", "a key")

    assert str(refusal.value).endswith("icons, plain")


def test_a_service_that_is_not_connected_is_refused_with_what_the_person_does():
    editor = FakeEditor(connected=False)

    with pytest.raises(ToolRefused, match="Generate panel"):
        generate_image(editor, "icons", "a key")

    assert editor.sent(*MUTATING) == []


def test_a_service_with_no_provider_list_has_no_free_preset():
    editor = FakeEditor(providers=[])

    with pytest.raises(ToolRefused, match="paid or its provider"):
        generate_image(editor, "icons", "a key")

    assert editor.sent(*MUTATING) == []


def test_a_state_of_an_unexpected_shape_is_refused():
    with pytest.raises(ToolRefused):
        generate_image(lambda method, params: {"no": "service"}, "icons", "a key")


def test_the_editor_refusing_a_second_run_reaches_the_caller_untouched():
    def busy(method, params):
        if method == "artgen_generate":
            raise ControlError("artgen_busy", "a run is in work")
        return FakeEditor()(method, params)

    with pytest.raises(ControlError, match="artgen_busy"):
        generate_image(busy, "icons", "a key")


def test_the_status_is_compact_and_marks_which_presets_are_free():
    editor = FakeEditor(run=done_run())

    answer = generate_status(editor)

    assert answer["service"] == {"connected": True, "state": "ready", "reason": ""}
    assert {preset["name"]: preset["free"] for preset in answer["presets"]} == {
        "icons": True,
        "plain": True,
        "gem-row": False,
        "gem": False,
        "metered": False,
        "ghost": False,
        "boom": True,
        "broken": False,
    }
    assert answer["run"]["state"] == "Done"
    assert answer["run"]["variants"] == [{"seed": 11, "path": "/out/11.png", "kind": "image"}, {"seed": 12, "path": "/out/12.png", "kind": None}]
    assert "provenance" not in str(answer)


def test_a_run_whose_variants_are_not_a_list_is_a_refusal_not_a_crash():
    with pytest.raises(ToolRefused, match="not a list"):
        generate_status(FakeEditor(run=done_run({"seed": 11})))


def test_the_status_without_a_run_says_none():
    assert generate_status(FakeEditor())["run"] is None


class Clock:
    def __init__(self):
        self.now = 0.0
        self.sleeps = 0

    def __call__(self):
        return self.now

    def sleep(self, seconds):
        self.now += seconds
        self.sleeps += 1


def test_the_wait_looks_each_second_until_the_run_ends():
    editor = FakeEditor(run={"state": "Running", "variants": []})
    clock = Clock()

    def finish_after_three(method, params):
        if clock.sleeps == 3:
            editor.run = done_run()
        return editor(method, params)

    answer = generate_status(finish_after_three, 10, clock=clock, sleep=clock.sleep)

    assert answer["run"]["state"] == "Done"
    assert clock.sleeps == 3


def test_the_wait_ends_at_its_cap_with_the_run_still_running():
    editor = FakeEditor(run={"state": "Queued", "variants": []})
    clock = Clock()

    answer = generate_status(editor, 3600, clock=clock, sleep=clock.sleep)

    assert answer["run"]["state"] == "Queued"
    assert clock.sleeps == agentchat_artgen.MAX_WAIT_SECONDS


def test_no_wait_reads_the_state_once_and_a_finished_run_is_not_waited_for():
    editor = FakeEditor(run={"state": "Running", "variants": []})
    clock = Clock()
    generate_status(editor, 0, clock=clock, sleep=clock.sleep)
    editor.run = done_run()
    generate_status(editor, 10, clock=clock, sleep=clock.sleep)

    assert clock.sleeps == 0
    assert editor.states_read == 2


@pytest.mark.parametrize("wait", [-1, "5", True, None])
def test_a_bad_wait_is_refused(wait):
    with pytest.raises(ToolRefused, match="wait_seconds"):
        generate_status(FakeEditor(), wait)


def test_a_variant_of_the_finished_run_is_accepted_with_the_seed_and_the_sprite_only():
    editor = FakeEditor(run=done_run())

    answer = accept_image(editor, 11, "key")

    assert editor.sent("artgen_accept") == [("artgen_accept", {"seed": 11, "sprite": "key"})]
    assert answer == {"sprite": "key", "texturePath": "assets/artgen/key.png", "width": 64, "height": 64}


def test_an_existing_sprite_is_replaced_only_on_request():
    editor = FakeEditor(run=done_run())
    with pytest.raises(ToolRefused, match="replace=true"):
        accept_image(editor, 11, "hero")
    assert editor.sent("artgen_accept") == []

    accept_image(editor, 11, "hero", replace=True)

    assert len(editor.sent("artgen_accept")) == 1


def test_an_unreadable_library_leaves_the_check_to_the_editor():
    editor = FakeEditor(run=done_run(), library=None)

    accept_image(editor, 11, "hero")

    assert len(editor.sent("artgen_accept")) == 1


@pytest.mark.parametrize("sprite", ["", "a b", "a/b", "../x", "x" * 65, "ключ", "key\n", 5])
def test_a_bad_sprite_name_is_refused(sprite):
    editor = FakeEditor(run=done_run())

    with pytest.raises(ToolRefused, match="sprite"):
        accept_image(editor, 11, sprite)

    assert editor.sent("artgen_accept") == []


@pytest.mark.parametrize(
    ("run", "seed", "reason"),
    [
        ({}, 11, "no finished run"),
        ({"state": "Running", "variants": VARIANTS}, 11, "Running"),
        ({"state": "Failed", "variants": VARIANTS}, 11, "Failed"),
        (done_run(), 99, "11, 12"),
        (done_run([{"seed": 5, "path": "/out/5.flac", "kind": "audio"}]), 5, "sound"),
        (done_run("not a list"), 11, "not a list"),
    ],
)
def test_a_variant_that_cannot_be_accepted_sends_nothing(run, seed, reason):
    editor = FakeEditor(run=run)

    with pytest.raises(ToolRefused, match=reason):
        accept_image(editor, seed, "key")

    assert editor.sent("artgen_accept") == []


def test_the_seed_must_be_a_whole_number():
    with pytest.raises(ToolRefused, match="seed"):
        accept_image(FakeEditor(run=done_run()), "11", "key")
