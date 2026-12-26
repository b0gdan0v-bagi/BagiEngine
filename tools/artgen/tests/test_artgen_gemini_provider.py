"""The Gemini provider from a preset to the files on disk, through the service, the command line and the bridge, over a fake API on
this machine (fake_gemini.py): what is asked, what is written and recorded, what a call costs and what stops it."""

import base64
import hashlib
import json
import math
import threading
from pathlib import Path

import pytest

import artgen
import artgen_bridge
import artgen_gemini
import artgen_gemini_api
import artgen_preset
import artgen_providers
import artgen_reference
import artgen_service
import artgen_spend
import comfyui_check
from artgen_alpha import read_alpha, read_colour
from artgen_cutout import encode_png
from artgen_gemini import GeminiGenerator, GeminiSettings, estimate_of
from artgen_gemini_api import GeminiClient
from artgen_generators import Cancelled, GenerationError, GeneratorState, RequestError, tiny_png
from fake_gemini import KEY, MODEL, USAGE, Answer, interaction, refusal
from test_artgen import game, write_preset  # noqa: F401
from test_artgen_bridge import FakeEditor, run_until

JPEG = (Path(__file__).parent / "fixtures" / "jpeg" / "key_420.jpg").read_bytes()  # a disc on a green key
SIDE = 64
DISC = (200, 60, 150)
GREEN_DISC = (40, 150, 70)  # for a magenta key
# USAGE at the prices of the facts: 100 input tokens and 1120 of an image
COST = (100 * 1.50 + 1120 * 30.00) / 1e6
ESTIMATE = (1120 * 30.00 + 1000 * 7.50) / 1e6  # of the default settings
GEMINI = {"preset": 1, "provider": "gemini", "prompt": "a {subject}, carved wood"}
ROOK = tiny_png(8, 8, (10, 20, 30))
WEBP = b"RIFF\x10\x00\x00\x00WEBPVP8 pretend"
# Reference pictures of the game: path -> (mime type, bytes)
PICTURES = {"art/rook.png": ("image/png", ROOK), "art/king.jpg": ("image/jpeg", JPEG), "art/queen.webp": ("image/webp", WEBP)}
SAYS = {"init": "Redraw the attached picture", "style": "shows a style only", "structure": "Keep the shape and the outline"}


def disc_png(key=(14, 236, 24), colour=DISC):
    """An opaque picture of a disc on a flat key, as a model might send it."""
    pixels = bytearray()
    for y in range(SIDE):
        for x in range(SIDE):
            cover = min(1.0, max(0.0, 20 - math.hypot(x + 0.5 - SIDE / 2, y + 0.5 - SIDE / 2) + 0.5))
            pixels += bytes(round(cover * a + (1 - cover) * b) for a, b in zip(colour, key))
    return encode_png(SIDE, SIDE, bytes(pixels))


@pytest.fixture(autouse=True)
def api(gemini_server, monkeypatch):
    """A key, and the fake as the address of every client made from now on, those of the command line and the bridge too."""
    monkeypatch.setenv("GEMINI_API_KEY", KEY)
    monkeypatch.setitem(artgen_gemini_api.FACTS, "baseUrl", gemini_server.url)
    return gemini_server


def preset_named(game, name="sprite_gemini", **changes):
    """A starter, or with `changes` a preset of the game."""
    if changes:
        write_preset(game, name, {**GEMINI, **changes})
    return artgen_preset.find_preset(name, game)


def run(game, preset=None, count=1, cancel=None, events=None, **keys):
    request = artgen_service.Request(preset or preset_named(game), "rook", count, 10, game.parent / "o", **keys)
    on_progress = None if events is None else events.append
    return artgen_service.generate(request, GeminiGenerator(), on_progress, cancel)


def spent():
    """USD of today in the ledger."""
    return artgen_spend.Ledger().spent() / artgen_spend.MICROS


def written(game):
    out = game.parent / "o"
    return sorted(path.name for path in out.iterdir()) if out.exists() else []


# --- end to end


@pytest.mark.parametrize("answer", [
    lambda: interaction(JPEG, mime="image/jpeg"),
    lambda: interaction(disc_png()),
], ids=["jpeg", "png"])
def test_the_starter_makes_cut_out_pictures_with_their_provenance(api, game, answer):
    api.answers += [answer(), answer()]
    events = []
    results = run(game, count=2, events=events)
    assert written(game) == ["rook_10.artgen.json", "rook_10.png", "rook_11.artgen.json", "rook_11.png"]
    assert [event["kind"] for event in events] == ["estimate", "image", "image", "spent"]
    assert events[0]["perImage"] == pytest.approx(ESTIMATE) and events[-1]["amount"] == pytest.approx(2 * COST, abs=1e-5)
    assert spent() == pytest.approx(2 * COST, abs=1e-5)
    for result in results:
        picture = result.path.read_bytes()
        assert read_alpha(picture) is not None and result.provenance["checks"]["passed"], result.provenance["checks"]
        record = json.loads(result.provenance_path.read_text(encoding="utf-8"))
        assert record == result.provenance
        assert (record["provider"], record["model"], record["models"]) == ("gemini", MODEL, {"model": [MODEL]})
        assert record["seedReproduces"] is False and record["interaction"] == "interaction-1"
        assert record["prompt"].startswith("rook, a single game sprite") and record["sentPrompt"].startswith(record["prompt"])
        assert "(#00FF00)" in record["sentPrompt"] and record["negative"] == "" and record["size"] == [1024, 1024]
        assert record["generator"] == {"name": "gemini", "version": "2026-05-20", "url": api.url}
        assert record["cost"] == {"currency": "USD", "amount": round(COST, 6), "estimated": False, "usage": USAGE}
        assert "workflow" not in record and "workflowHash" not in record and "reference" not in record
    sent = [received.body for received in api.posts()]
    assert [body["input"] for body in sent] == [[{"type": "text", "text": results[0].provenance["sentPrompt"]}]] * 2
    assert sent[0]["response_format"] == {"type": "image", "aspect_ratio": "1:1", "image_size": "1K"}
    assert "seed" not in json.dumps(sent)


def test_an_opaque_picture_keeps_its_background_and_has_no_alpha(api, game):
    api.answers.append(interaction(disc_png(), model=""))
    [result] = run(game, preset_named(game, "icon_gemini"))
    data = result.path.read_bytes()
    assert read_alpha(data) is None and "checks" not in result.provenance
    assert read_colour(data)[2][1][0] == 236, "the background as it came"
    assert result.provenance["sentPrompt"] == result.provenance["prompt"] and result.provenance["model"] == MODEL
    assert "#00FF00" not in api.posts()[0].body["input"][0]["text"]


def test_a_preset_chooses_the_size_the_key_colour_and_the_thinking(api, game):
    api.answers.append(interaction(disc_png((240, 18, 228), GREEN_DISC)))
    preset = preset_named(game, "mine", size=[2752, 1536], params={"keyColour": "magenta", "thinking": "high"})
    [result] = run(game, preset)
    body = api.posts()[0].body
    assert body["response_format"] == {"type": "image", "aspect_ratio": "16:9", "image_size": "2K"}
    assert body["generation_config"] == {"thinking_level": "high"} and "(#FF00FF)" in body["input"][0]["text"]
    assert result.provenance["checks"]["passed"] and result.provenance["size"] == [2752, 1536]
    assert result.provenance["params"] == {"keyColour": "magenta", "thinking": "high"}


def test_a_picture_without_a_key_background_fails_the_checks_and_stays(api, game):
    api.answers.append(interaction(disc_png(key=(128, 128, 128))))
    [result] = run(game)
    assert result.provenance["checks"]["passed"] is False and result.path.is_file()


# --- presets


@pytest.mark.parametrize("change, message", [
    ({"negative": "blurry"}, "no negative prompt: describe the scene positively"),
    ({"size": [1000, 1000]}, r"no size 1000x1000 and rescales nothing \(the nearest it makes: 1024x1024, "),
    ({"size": [4096, 4096]}, r"no size 4096x4096 .*: 2048x2048, 1024x1024, "),
    ({"size": [1920, 1080]}, r"no size 1920x1080 .*: 1376x768, 2752x1536, "),
    ({"workflow": "sdxl_basic"}, "has no workflows"),
    ({"kind": "audio"}, "makes no audio"),
    ({"params": {"steps": 3}}, r"has no input 'steps' \(it has: background, keyColour, thinking\)"),
    ({"params": {"width": 1024}}, "has no input 'width'"),
    ({"params": {"background": "grey"}}, "\"background\" must be one of transparent, opaque"),
    ({"params": {"keyColour": ["green"]}}, "\"keyColour\" must be one of green, magenta"),
    ({"params": {"thinking": "low"}}, "\"thinking\" must be one of minimal, medium, high"),
])
def test_what_gemini_cannot_do_is_refused_naming_the_preset(api, game, change, message):
    path = write_preset(game, "bad", {**GEMINI, **change})
    with pytest.raises(artgen_preset.PresetError, match=message) as error:
        artgen_preset.load_preset(path, game)
    assert str(path) in str(error.value) and api.requests == []


def test_the_sizes_are_those_of_the_facts_and_the_description_exposes_the_settings(game):
    sizes = artgen_gemini.SIZES
    assert len(sizes) == 2 * len(artgen_gemini_api.FACTS["aspectRatios"])
    for width, height in [size for size, (_, tier) in sizes.items() if tier == "1K"]:
        assert sizes[(2 * width, 2 * height)] == (sizes[(width, height)][0], "2K")
    capabilities = artgen_gemini.SPEC.capabilities.to_json()
    image_modes = [name for name, mode in artgen_reference.MODES.items() if not mode.of_model]
    assert capabilities["referenceModes"] == image_modes and capabilities["referenceWeight"] is False
    assert capabilities["maxReferences"] == artgen_gemini_api.FACTS["input"]["maxPictures"]
    assert artgen_gemini.SPEC.inputs() == {
        "width": {"default": 1024},
        "height": {"default": 1024},
        "background": {"default": "transparent", "choices": ["transparent", "opaque"]},
        "keyColour": {"default": "green", "choices": ["green", "magenta"]},
        "thinking": {"default": "minimal", "choices": ["minimal", "medium", "high"]},
    }
    for no_size in ({"title": "No size"}, {"size": None}, {"negative": ""}):
        assert preset_named(game, "plain", **no_size).settings == GeminiSettings()


# --- reference pictures


@pytest.fixture
def pictured(game):
    """The game with the reference pictures in it."""
    for name, (_, data) in PICTURES.items():
        (game / name).parent.mkdir(parents=True, exist_ok=True)
        (game / name).write_bytes(data)
    return game


def inline(name):
    mime, data = PICTURES[name]
    return {"type": "image", "mime_type": mime, "data": base64.b64encode(data).decode("ascii")}


def recorded(name):
    return {"image": name, "hash": hashlib.sha256(PICTURES[name][1]).hexdigest()}


def refer(game, reference, **keys):
    return run(game, reference=reference, app_root=game, **keys)


def style_of(*more):
    return {"mode": "style", "image": "art/rook.png", "moreImages": list(more)}


@pytest.mark.parametrize("mode", list(SAYS))
def test_each_mode_sends_its_instruction_the_key_request_after_it_and_the_picture(api, pictured, mode):
    api.answers.append(interaction(disc_png()))
    [result] = refer(pictured, {"mode": mode, "image": "art/rook.png"})
    text, picture = api.posts()[0].body["input"]
    record = result.provenance
    assert text == {"type": "text", "text": record["sentPrompt"]} and picture == inline("art/rook.png")
    said = text["text"]
    assert said.startswith(record["prompt"]) and [other for other, words in SAYS.items() if words in said] == [mode]
    assert said.index(SAYS[mode]) < said.index("(#00FF00)"), "the key request holds over the picture"
    assert said.endswith(artgen_gemini.KEY_OVER_REFERENCES)
    assert record["reference"] == {"mode": mode, **recorded("art/rook.png"), "weight": None}


def test_an_opaque_picture_with_a_reference_asks_for_no_key(api, pictured):
    api.answers.append(interaction(disc_png()))
    preset = preset_named(pictured, "mine", params={"background": "opaque"}, reference={"mode": "init", "image": "art/rook.png"})
    [result] = run(pictured, preset, app_root=pictured)
    assert result.provenance["sentPrompt"] == f"{result.provenance['prompt']}\n\n{artgen_gemini.MODE_INSTRUCTIONS['init']}"


def test_a_style_takes_several_pictures_in_order_and_the_estimate_counts_them(api, pictured):
    api.answers += [interaction(disc_png()), interaction(disc_png())]
    preset = preset_named(pictured, "mine", reference=style_of("art/king.jpg", "art/queen.webp"))
    events = []
    [result] = run(pictured, preset, events=events, app_root=pictured)
    assert api.posts()[0].body["input"][1:] == [inline(name) for name in PICTURES]
    assert events[0]["perImage"] == pytest.approx(estimate_of(preset.settings, len(PICTURES)))
    assert result.provenance["reference"] == {
        "mode": "style", **recorded("art/rook.png"), "weight": None,
        "moreImages": [recorded("art/king.jpg"), recorded("art/queen.webp")],
    }
    with pytest.raises(artgen_spend.OverBudget, match="the run's limit"):
        run(pictured, preset, app_root=pictured, max_cost=estimate_of(preset.settings, 1))
    [alone] = run(pictured, preset, app_root=pictured, reference=style_of())
    assert len(api.posts()[1].body["input"]) == 2, "the request's reference replaces the preset's pictures too"
    assert "moreImages" not in alone.provenance["reference"]


def test_as_many_pictures_as_one_request_takes_and_not_one_more(api, pictured):
    most = artgen_gemini_api.FACTS["input"]["maxPictures"]
    api.answers.append(interaction(disc_png()))
    refer(pictured, style_of(*["art/rook.png"] * (most - 1)))
    assert len(api.posts()[0].body["input"]) == 1 + most
    over = style_of(*["art/rook.png"] * most)
    message = f"names {most} pictures: the provider 'gemini' takes {most - 1} beside"
    with pytest.raises(artgen_preset.PresetError, match=message):
        refer(pictured, over)
    with pytest.raises(artgen_preset.PresetError, match=message):
        preset_named(pictured, "mine", reference=over)
    assert len(api.posts()) == 1


def test_pictures_too_big_for_one_request_are_refused_before_anything_is_asked(api, pictured, monkeypatch):
    reference, total = style_of("art/king.jpg"), len(ROOK) + len(JPEG)
    monkeypatch.setitem(artgen_gemini_api.FACTS["input"], "maxInlineBytes", total - 1)
    with pytest.raises(RequestError, match=f"{total} bytes together"):
        refer(pictured, reference)
    assert api.requests == [] and written(pictured) == [] and spent() == 0
    monkeypatch.setitem(artgen_gemini_api.FACTS["input"], "maxInlineBytes", total)
    api.answers.append(interaction(disc_png()))
    assert len(refer(pictured, reference)) == 1


@pytest.mark.parametrize("image", ["../outside.png", "art/../../outside.png"])
def test_a_further_picture_outside_the_game_root_is_refused_before_any_request(api, pictured, image):
    (pictured.parent / "outside.png").write_bytes(ROOK)
    with pytest.raises(RequestError, match="without '..'"):
        refer(pictured, style_of("art/king.jpg", image))
    assert api.requests == [] and written(pictured) == [] and spent() == 0


@pytest.mark.parametrize("weight", [0.5, None])
def test_a_written_weight_is_refused_in_a_preset_and_in_a_request(api, pictured, weight):
    reference = {"mode": "style", "image": "art/rook.png", "weight": weight}
    path = write_preset(pictured, "heavy", {**GEMINI, "reference": reference})
    with pytest.raises(artgen_preset.PresetError, match="has no reference weight: remove \"reference.weight\"") as error:
        artgen_preset.load_preset(path, pictured)
    assert str(path) in str(error.value)
    with pytest.raises(artgen_preset.PresetError, match="the request: the provider 'gemini' has no reference weight"):
        refer(pictured, reference)
    assert api.requests == [] and written(pictured) == []


@pytest.mark.parametrize("mode, more, message", [
    ("init", ["art/king.jpg"], "is for the mode 'style' only"),
    ("structure", [], "is for the mode 'style' only"),
    ("style", "art/king.jpg", "must be a list of paths"),
    ("style", ["art/king.jpg", ""], "must be a list of paths"),
    ("style", [3], "must be a list of paths"),
])
def test_more_pictures_are_a_list_of_a_style_only(api, pictured, mode, more, message):
    with pytest.raises(artgen_preset.PresetError, match=f"the request: \"reference.moreImages\" {message}"):
        refer(pictured, {"mode": mode, "image": "art/rook.png", "moreImages": more})
    assert api.requests == []


def test_comfyui_keeps_its_default_weight_and_takes_one_picture(pictured):
    wood = {"preset": 1, "workflow": "sdxl_basic", "prompt": "a {subject}"}
    reference = {"mode": "style", "image": "art/rook.png"}
    write_preset(pictured, "wood", {**wood, "reference": reference})
    preset = artgen_preset.find_preset("wood", pictured)
    assert preset.reference == {**reference, "weight": artgen_reference.MODES["style"].default_weight}
    for more in (["art/king.jpg"], []):
        write_preset(pictured, "many", {**wood, "reference": style_of(*more)})
        with pytest.raises(artgen_preset.PresetError, match="the provider 'comfyui' takes one reference picture"):
            artgen_preset.find_preset("many", pictured)
        with pytest.raises(artgen_preset.PresetError, match="the request: .*takes one reference picture"):
            artgen_reference.reference_of(preset, style_of(*more))


# --- cost


def usage_of(sent=1000, made=1220, image=1120, thought=500):
    return {"total_input_tokens": sent, "total_output_tokens": made, "total_thought_tokens": thought,
            "output_tokens_by_modality": [{"modality": "text", "tokens": made - image}, {"modality": "IMAGE", "tokens": image}]}


def test_the_cost_is_the_usage_at_the_prices_of_each_kind_of_token(api, game):
    api.answers.append(interaction(disc_png(), usage=usage_of()))
    [result] = run(game)
    cost = (1000 * 1.50 + 1120 * 30.00 + (100 + 500) * 7.50) / 1e6
    assert result.provenance["cost"]["amount"] == pytest.approx(cost) and result.provenance["cost"]["estimated"] is False
    assert spent() == pytest.approx(cost)


@pytest.mark.parametrize("usage", [
    None,
    {},
    {"total_output_tokens": 1120},
    {**usage_of(), "total_input_tokens": -1},
    {**usage_of(), "total_thought_tokens": "many"},
    {**usage_of(), "output_tokens_by_modality": {}},
    {**usage_of(), "output_tokens_by_modality": []},  # which tokens were the picture's, the dear ones
    {**usage_of(), "output_tokens_by_modality": [{"modality": "image"}]},
    {**usage_of(), "total_output_tokens": 10},
    {**usage_of(), "total_input_tokens": 10 ** 20},
], ids=["none", "empty", "no input", "negative", "not a number", "not a list", "no image tokens", "no count", "more images than output", "absurd"])
def test_usage_that_cannot_be_priced_charges_the_estimate(api, game, usage):
    api.answers.append(interaction(disc_png(), usage=usage))
    [result] = run(game)
    assert result.provenance["cost"] == {"currency": "USD", "amount": round(ESTIMATE, 6), "estimated": True, "usage": usage or {}}
    assert spent() == pytest.approx(ESTIMATE)


def test_the_estimate_follows_the_size_the_thinking_and_the_pictures_sent():
    assert estimate_of(GeminiSettings()) == pytest.approx(ESTIMATE) and GeminiGenerator().price() == estimate_of(GeminiSettings())
    assert estimate_of(GeminiSettings(size=(2048, 2048))) - ESTIMATE == pytest.approx((1680 - 1120) * 30.00 / 1e6)
    levels = [estimate_of(GeminiSettings(thinking=level)) for level in artgen_gemini_api.FACTS["thinkingLevels"]]
    assert levels == sorted(set(levels))
    allowance = artgen_gemini.PICTURE_ALLOWANCE_TOKENS * 1.50 / 1e6
    assert estimate_of(GeminiSettings(), 3) - ESTIMATE == pytest.approx(3 * allowance)


def test_a_limit_stops_a_run_before_the_first_call(api, game):
    comfyui_check.LOCAL_SETTINGS.write_text(json.dumps({"spendLimitPerRun": 0.1}), encoding="utf-8")
    with pytest.raises(artgen_spend.OverBudget, match="the run's limit"):
        run(game, count=3)
    with pytest.raises(artgen_spend.OverBudget, match="the run's limit"):
        run(game, count=1, max_cost=0.01)
    assert api.posts() == [] and written(game) == [] and spent() == 0
    assert len(run(game, count=2)) == 2


def test_extras_stop_at_the_limit(api, game):
    api.answers += [interaction(disc_png(key=(128, 128, 128))) for _ in range(3)]
    events = []
    results = run(game, count=1, extra=3, max_cost=0.08, events=events)
    assert len(results) == 2 and len(api.posts()) == 2 and "budget" in [event["kind"] for event in events]


# --- answers that give no picture, and calls that fail


@pytest.mark.parametrize("answer, message", [
    (lambda: Answer(body={"status": "failed", "error": {"code": "image_safety", "message": "blocked"}, "usage": USAGE}),
     "made no picture: status 'failed', image_safety: blocked"),
    (lambda: interaction(status="incomplete", text="I stopped"), "status 'incomplete'; the model said: I stopped"),
    (lambda: interaction(text="I only talk"), "status 'completed'; the model said: I only talk"),
    (lambda: Answer(body={}), "status 'none'"),
], ids=["blocked", "incomplete", "text only", "empty"])
def test_an_answer_without_a_picture_fails_the_run_with_what_it_said(api, game, answer, message):
    given = answer()
    api.answers.append(given)
    events = []
    with pytest.raises(GenerationError, match=message):
        run(game, count=2, events=events)
    # USAGE counts image tokens, which an answer without a picture is charged for all the same
    charged = COST if "usage" in given.body else ESTIMATE
    assert spent() == pytest.approx(charged, abs=1e-5) and written(game) == [] and len(api.posts()) == 1
    assert events[-1]["kind"] == "spent"


@pytest.mark.parametrize("picture", [b"GIF89a...", JPEG[:200], b""], ids=["another format", "cut JPEG", "not base64"])
def test_a_picture_that_cannot_be_decoded_is_charged_and_fails_by_name(api, game, picture):
    api.answers.append(interaction(picture))
    with pytest.raises(GenerationError, match="interaction 'interaction-1'\\) cannot be decoded"):
        run(game)
    assert spent() == pytest.approx(COST, abs=1e-5) and written(game) == []


def test_a_refusal_releases_the_reservation_and_a_lost_answer_keeps_it(api, game):
    api.answers.append(refusal(429, "quota_exceeded", "no more today"))
    with pytest.raises(GenerationError, match="no more today"):
        run(game)
    assert spent() == 0
    api.answers.append(Answer(drop=True))
    with pytest.raises(GenerationError, match="may have been billed"):
        run(game)
    assert spent() == pytest.approx(ESTIMATE) and len(api.posts()) == 2


def test_a_quota_a_run_met_refuses_the_next_run(api, game):
    generator = GeminiGenerator()
    request = artgen_service.Request(preset_named(game), "rook", 1, 10, game.parent / "o")
    api.answers.append(refusal(429, "quota_exceeded", "no more today"))
    with pytest.raises(GenerationError):
        artgen_service.generate(request, generator)
    assert generator.status().state == GeneratorState.QUOTA
    with pytest.raises(RequestError, match="the generator is quota"):
        artgen_service.generate(request, generator)
    assert len(api.posts()) == 1


def test_without_a_key_the_run_is_refused_and_nothing_is_asked(api, game, monkeypatch):
    monkeypatch.delenv("GEMINI_API_KEY")
    with pytest.raises(RequestError, match="the generator is no_key"):
        run(game)
    assert api.requests == [] and written(game) == [] and spent() == 0


def test_a_cancel_during_the_call_keeps_the_paid_picture(api, game):
    cancel = threading.Event()
    api.during = lambda received: cancel.set()
    with pytest.raises(Cancelled):
        run(game, count=3, cancel=cancel)
    assert written(game) == ["rook_10.artgen.json", "rook_10.png"] and len(api.posts()) == 1
    assert spent() == pytest.approx(COST, abs=1e-5)


# --- the command line and the bridge


def cli(game, *words):
    return artgen.main([words[0], *(["--app-root", str(game)] if words[0] != "status" else []), *words[1:]])


def test_the_command_line_runs_the_starter_on_its_provider(api, game, capsys):
    api.answers.append(interaction(JPEG, mime="image/jpeg"))
    out = game.parent / "o"
    assert cli(game, "generate", "--preset", "sprite_gemini", "--subject", "rook", "--seed", "10", "--count", "1", "--out", str(out), "--json") == 0
    events = [json.loads(line) for line in capsys.readouterr().out.splitlines()]
    assert [event["kind"] for event in events] == ["estimate", "image", "spent", "done"]
    assert events[-1]["passing"] == 1 and written(game) == ["rook_10.artgen.json", "rook_10.png"]


def test_the_command_line_tells_the_status_of_gemini(api, capsys, monkeypatch):
    assert cli(None, "status", "--provider", "gemini") == artgen.EXIT_OK
    assert capsys.readouterr().out == "gemini: ready\n"
    monkeypatch.delenv("GEMINI_API_KEY")
    assert cli(None, "status", "--provider", "gemini") == artgen.EXIT_FAILED
    assert capsys.readouterr().out.startswith("gemini: no_key (no API key")
    assert len(api.requests) == 1


def bridge_over_the_real_providers(editor, monkeypatch, log):
    monkeypatch.setenv("COMFYUI_URL", "http://127.0.0.1:1")  # not this machine's ComfyUI
    return artgen_bridge.Bridge(editor, artgen_providers.make_providers("comfyui"), log=log)


def finished(editor):
    return lambda: editor.run["state"] not in ("Queued", "Running")


def test_the_bridge_lists_gemini_and_runs_its_preset_by_name(api, game, monkeypatch):
    editor = FakeEditor(game)
    lines = []
    bridge = bridge_over_the_real_providers(editor, monkeypatch, lines.append)
    bridge.tick()
    bridge.tick()
    poll = editor.polls[-1]
    assert [row["name"] for row in poll["providers"]] == ["comfyui", "gemini"]
    row = poll["providers"][1]
    assert (row["state"], row["model"], row["price"]["perImage"]) == ("ready", MODEL, pytest.approx(ESTIMATE))
    assert row["spend"] == {"today": 0, "perRun": 0.5, "perDay": 2.0}
    presets = {preset["name"]: preset for preset in poll["presets"]}
    assert presets["sprite_gemini"]["provider"] == "gemini" and "error" not in presets["icon_gemini"]
    editor.request("sprite_gemini", "knight", count=1)
    run_until(bridge, editor, finished(editor))
    assert editor.run["state"] == "Done", editor.run["error"]
    [variant] = editor.run["variants"]
    assert Path(variant["path"]).is_file() and Path(variant["provenance"]).is_file()
    assert any(": spent: $" in line for line in lines)


def test_a_paid_preset_row_is_priced_at_its_own_settings_and_reference_pictures(api, game, monkeypatch):
    framed = {"preset": 1, "provider": "gemini", "prompt": "a {subject}", "size": [2048, 2048], "params": {"thinking": "high"},
              "reference": {"mode": "style", "image": "a.png", "moreImages": ["b.png", "c.png"]}}
    (game / "artgen" / "presets" / "framed.json").write_text(json.dumps(framed), encoding="utf-8")
    editor = FakeEditor(game)
    bridge = bridge_over_the_real_providers(editor, monkeypatch, lambda *a: None)
    bridge.tick()
    bridge.tick()
    presets = {preset["name"]: preset for preset in editor.polls[-1]["presets"]}
    assert presets["sprite_gemini"]["price"] == {"perImage": pytest.approx(ESTIMATE)}
    own = GeminiSettings(size=(2048, 2048), thinking="high")
    assert presets["framed"]["price"] == {"perImage": pytest.approx(estimate_of(own, 3))}
    assert "price" not in presets["wood"]
    assert [request for request in api.requests if request.method == "POST"] == []


def test_the_key_is_in_no_file_event_or_log(api, game, monkeypatch, capsys):
    """A server that echoes the key everywhere it can."""
    echo = interaction(disc_png(), text=KEY, interaction_id=KEY, model=KEY, usage={**USAGE, KEY: KEY})
    api.answers += [echo, echo, refusal(400, "invalid_request", f"bad key {KEY}")]
    out = game / "artgen" / "out"
    arguments = ("generate", "--preset", "sprite_gemini", "--subject", "rook", "--count", "1", "--json")
    assert cli(game, *arguments, "--seed", "1") == artgen.EXIT_OK
    editor = FakeEditor(game)
    lines = []
    bridge = bridge_over_the_real_providers(editor, monkeypatch, lines.append)
    bridge.tick()
    for subject in ("knight", "bishop"):
        editor.request("sprite_gemini", subject, count=1)
        run_until(bridge, editor, finished(editor))
    assert editor.run["state"] == "Failed" and "bad key <key>" in editor.run["error"]
    assert cli(game, *arguments, "--seed", "2") == artgen.EXIT_OK
    machine = artgen_spend.LEDGER_FILE.parent
    files = [path for root in (game.parent, machine) for path in root.rglob("*") if path.is_file()]
    assert len([path for path in files if path.is_relative_to(out)]) == 6 and artgen_spend.LEDGER_FILE in files
    assert [str(path) for path in files if KEY.encode("ascii") in path.read_bytes()] == []
    captured = capsys.readouterr()
    told = captured.out + captured.err + "".join(lines) + json.dumps([params for _, params in editor.calls])
    assert KEY not in told
    assert api.posts()[0].headers["x-goog-api-key"] == KEY, "the key was in use"
