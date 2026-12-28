"""The reference picture of a run: its shape and weight, the workflow that runs a mode, the graph it makes and the reference key of
a preset."""

import copy
import hashlib
import json
import re
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_comfyui  # noqa: E402
import artgen_preset  # noqa: E402
import artgen_reference  # noqa: E402
import artgen_service  # noqa: E402
from artgen_comfyui import ReferenceUse  # noqa: E402
from artgen_generators import tiny_png  # noqa: E402
from test_artgen import graph_of  # noqa: E402

PRESET = {"preset": 1, "title": "Test", "workflow": "sdxl_basic", "prompt": "a {subject}", "size": [512, 768], "params": {"steps": 12}}
REFERENCE = {"mode": "init", "image": "assets/artgen/rook.png", "weight": 0.25}


@pytest.fixture
def game(tmp_path):
    root = tmp_path / "game"
    (root / "artgen" / "presets").mkdir(parents=True)
    return root


def write_preset(root, name, data):
    path = root / "artgen" / "presets" / f"{name}.json"
    path.write_text(json.dumps(data), encoding="utf-8")
    return path


def preset_with(game, **change):
    return artgen_preset.parse_preset({**PRESET, **change}, "wood", game, label="wood.json")


def write_workflow(game, name, graph, inputs):
    folder = game / "artgen" / "workflows"
    folder.mkdir(parents=True, exist_ok=True)
    (folder / f"{name}.json").write_text(json.dumps(graph), encoding="utf-8")
    (folder / f"{name}.inputs.json").write_text(json.dumps(inputs), encoding="utf-8")


def engine_workflow(name):
    folder = artgen_comfyui.ENGINE_WORKFLOWS
    return json.loads((folder / f"{name}.json").read_text(encoding="utf-8")), json.loads((folder / f"{name}.inputs.json").read_text(encoding="utf-8"))


def use_of(preset, mode="init", weight=0.25, app_root=None):
    return ReferenceUse(mode, weight, "artgen_ref_x.png", artgen_comfyui.effective_workflow(preset.workflow, mode, app_root))


# --- the shape and the weight


def test_a_reference_gets_the_default_weight():
    assert artgen_reference.parse_reference({"mode": "init", "image": "a.png"}, "x") == {"mode": "init", "image": "a.png", "weight": 0.4}
    assert artgen_reference.parse_reference(REFERENCE, "x") == REFERENCE


@pytest.mark.parametrize("data, message", [
    ("a.png", "must be an object"),
    ({"image": "a.png"}, "reference.mode"),
    ({"mode": "depth", "image": "a.png"}, "reference.mode.*init, style, structure"),
    ({"mode": 3, "image": "a.png"}, "reference.mode"),
    ({"mode": "init"}, "reference.image"),
    ({"mode": "init", "image": ""}, "reference.image"),
    ({"mode": "init", "image": 4}, "reference.image"),
    ({"mode": "init", "image": "a.png", "weight": "0.5"}, "reference.weight"),
    ({"mode": "init", "image": "a.png", "weight": True}, "reference.weight"),
    ({"mode": "init", "image": "a.png", "weight": 0}, "reference.weight"),
    ({"mode": "init", "image": "a.png", "weight": 1}, "reference.weight"),
    ({"mode": "init", "image": "a.png", "weight": -0.2}, "reference.weight"),
    ({"mode": "init", "image": "a.png", "strength": 0.5}, "no key 'strength'"),
    ({"mode": "source", "image": "a.png", "weight": 0.5}, "mode 'source' has no weight"),
    ({"mode": "source", "image": "a.png", "moreImages": ["b.png"]}, "for the mode 'style' only"),
])
def test_a_malformed_reference_is_refused_by_its_key(data, message):
    with pytest.raises(artgen_preset.PresetError, match=message) as error:
        artgen_reference.parse_reference(data, "the request")
    assert str(error.value).startswith("the request:")


def test_style_takes_its_default_weight_and_a_weight_in_its_open_range():
    assert artgen_reference.parse_reference({"mode": "style", "image": "a.png"}, "x") == {"mode": "style", "image": "a.png", "weight": 0.8}
    assert artgen_reference.parse_reference({"mode": "style", "image": "a.png", "weight": 1.5}, "x")["weight"] == 1.5
    for weight in (0, 2, 2.5, -0.5):
        with pytest.raises(artgen_preset.PresetError, match="reference.weight\" of the mode 'style' must be a number above 0.0 and below 2.0"):
            artgen_reference.parse_reference({"mode": "style", "image": "a.png", "weight": weight}, "x")


def test_the_weight_of_style_goes_to_the_adapter_as_it_is():
    assert artgen_reference.weight_value("style", 1.3) == 1.3


def test_structure_takes_its_default_weight_and_a_weight_in_its_open_range():
    assert artgen_reference.parse_reference({"mode": "structure", "image": "a.png"}, "x") == {"mode": "structure", "image": "a.png", "weight": 0.8}
    assert artgen_reference.parse_reference({"mode": "structure", "image": "a.png", "weight": 1.9}, "x")["weight"] == 1.9
    for weight in (0, 2, 2.5, -0.1):
        with pytest.raises(artgen_preset.PresetError, match="reference.weight\" of the mode 'structure' must be a number above 0.0 and below 2.0"):
            artgen_reference.parse_reference({"mode": "structure", "image": "a.png", "weight": weight}, "x")


def test_the_weight_of_structure_goes_to_the_controlnet_as_it_is():
    assert artgen_reference.weight_value("structure", 1.1) == 1.1


def test_the_source_of_a_model_has_no_weight_to_default():
    reference = {"mode": "source", "image": "a.png"}
    assert artgen_reference.parse_reference(reference, "x") == {**reference, "weight": None}


def test_only_a_mode_beyond_the_image_models_names_a_kind():
    assert artgen_reference.MODES["init"].kind is None
    assert artgen_reference.MODES["style"].kind == "style"
    assert artgen_reference.MODES["structure"].kind == "structure"


def test_the_weight_of_init_is_the_part_that_stays():
    assert artgen_reference.weight_value("init", 0.4) == 0.6
    assert artgen_reference.weight_value("init", 0.25) == 0.75


# --- the editor's table of modes

PANEL_MODES_HEADER = ARTGEN_DIR.parents[1] / "src" / "Widgets" / "ArtGen" / "Reference" / "ArtGenReference.h"
PANEL_ROW = re.compile(r'\{"(?P<mode>\w+)",\s*(?P<default>[\d.]+),\s*(?P<min>[\d.]+)f,\s*(?P<max>[\d.]+)f,')


def panel_modes():
    """The rows of kArtGenReferenceModes in the editor's header, as {mode: (default, min, max)}: the one place the two sides meet."""
    text = PANEL_MODES_HEADER.read_text(encoding="utf-8")
    block = text[text.index("kArtGenReferenceModes"):]
    block = block[:block.index("}};")]
    return {row["mode"]: (float(row["default"]), float(row["min"]), float(row["max"])) for row in PANEL_ROW.finditer(block)}


def test_the_panels_modes_are_the_weighted_modes_of_the_service_in_the_same_order():
    assert list(panel_modes()) == [name for name, mode in artgen_reference.MODES.items() if mode.weight_input is not None]


def test_the_panels_default_weights_are_the_services():
    for mode, (default, _, _) in panel_modes().items():
        assert default == artgen_reference.MODES[mode].default_weight, mode


def test_the_panels_slider_lies_inside_the_open_range_of_the_service_and_holds_its_default():
    for mode, (default, low, high) in panel_modes().items():
        service_low, service_high = artgen_reference.MODES[mode].weight_range
        assert service_low < low < default < high < service_high, mode


def test_the_editors_source_constant_is_the_one_mode_without_a_weight():
    constant = re.search(r'kArtGenReferenceSourceMode = "(\w+)";', PANEL_MODES_HEADER.read_text(encoding="utf-8"))
    assert [name for name, mode in artgen_reference.MODES.items() if mode.weight_input is None] == [constant[1]]


# --- the preset's and the request's reference


def test_a_preset_with_a_reference_key_loads_and_keeps_it(game):
    path = write_preset(game, "wood", {**PRESET, "reference": {"mode": "init", "image": "assets/x.png"}})
    preset = artgen_preset.load_preset(path, game)
    assert preset.reference == {"mode": "init", "image": "assets/x.png", "weight": 0.4}
    assert preset.data["reference"] == {"mode": "init", "image": "assets/x.png"}, "the file's content stays as written"
    assert artgen_preset.parse_preset(PRESET, "wood", game).reference is None


@pytest.mark.parametrize("reference, message", [
    ("x.png", "must be an object"),
    ({"mode": "init", "image": "a.png", "weight": 2}, "reference.weight"),
    ({"mode": "depth", "image": "a.png"}, "reference.mode"),
])
def test_a_malformed_reference_of_a_preset_is_refused_with_the_file_named(game, reference, message):
    path = write_preset(game, "bad", {**PRESET, "reference": reference})
    with pytest.raises(artgen_preset.PresetError, match=message) as error:
        artgen_preset.load_preset(path, game)
    assert "bad.json" in str(error.value)


def test_a_sound_preset_takes_no_reference(game):
    sfx = json.loads((artgen_preset.ENGINE_PRESETS / "sfx.json").read_text(encoding="utf-8"))
    with pytest.raises(artgen_preset.PresetError, match="a sound has no \"reference\""):
        artgen_preset.parse_preset({**sfx, "reference": REFERENCE}, "sfx", game, label="sfx.json")
    preset = artgen_preset.parse_preset(sfx, "sfx", game)
    with pytest.raises(artgen_preset.PresetError, match="makes a sound"):
        artgen_reference.reference_of(preset, REFERENCE)


def test_the_requests_reference_replaces_the_presets_whole(game):
    preset = preset_with(game, reference={"mode": "init", "image": "a.png", "weight": 0.7})
    assert artgen_reference.reference_of(preset, None)["weight"] == 0.7
    asked = artgen_reference.reference_of(preset, {"mode": "init", "image": "b.png"})
    assert asked == {"mode": "init", "image": "b.png", "weight": 0.4}, "the weight of the preset is not merged in"
    assert artgen_reference.reference_of(preset_with(game), None) is None
    with pytest.raises(artgen_preset.PresetError, match="the request: .*reference.image"):
        artgen_reference.reference_of(preset, {"mode": "init"})


MODEL_PRESET = {"preset": 1, "workflow": "trellis2_model", "prompt": "{subject}"}


def test_a_model_is_made_from_a_source_and_takes_no_images_mode(game):
    preset = artgen_preset.parse_preset(MODEL_PRESET, "toy", game)
    source = {"mode": "source", "image": "a.png"}
    assert artgen_reference.reference_of(preset, source)["mode"] == "source"
    for mode in ("init", "style", "structure"):
        with pytest.raises(artgen_preset.PresetError, match=f"'toy' makes a model, which has no reference mode '{mode}'"):
            artgen_reference.reference_of(preset, {"mode": mode, "image": "a.png"})


def test_an_image_and_a_sound_take_no_source(game):
    source = {"mode": "source", "image": "a.png"}
    with pytest.raises(artgen_preset.PresetError, match="makes an image, which has no reference mode 'source'"):
        artgen_reference.reference_of(preset_with(game), source)
    sfx = json.loads((artgen_preset.ENGINE_PRESETS / "sfx.json").read_text(encoding="utf-8"))
    with pytest.raises(artgen_preset.PresetError, match="makes a sound, which has no reference mode 'source'"):
        artgen_reference.reference_of(artgen_preset.parse_preset(sfx, "sfx", game), source)
    with pytest.raises(artgen_preset.PresetError, match=r"wood.json: .*cannot run the reference mode 'source'"):
        preset_with(game, reference=source)


# --- the workflow that runs a mode


def test_the_map_names_the_workflow_that_runs_a_mode(game):
    base = artgen_comfyui.load_workflow("sdxl_cutout", game)
    assert base.reference == {"init": "sdxl_img2img_cutout", "style": "sdxl_ipadapter_cutout", "structure": "sdxl_controlnet_cutout"}
    assert artgen_comfyui.effective_workflow(base, "init", game).name == "sdxl_img2img_cutout"
    assert artgen_comfyui.effective_workflow(base, "style", game).name == "sdxl_ipadapter_cutout"
    assert artgen_comfyui.effective_workflow(base, "structure", game).name == "sdxl_controlnet_cutout"
    plain = artgen_comfyui.load_workflow("sdxl_basic")
    assert artgen_comfyui.effective_workflow(plain, "init").name == "sdxl_img2img"
    assert artgen_comfyui.effective_workflow(plain, "style").name == "sdxl_ipadapter"
    assert artgen_comfyui.effective_workflow(plain, "structure").name == "sdxl_controlnet"


def test_a_workflow_that_takes_the_picture_serves_its_own_mode(game):
    workflow = artgen_comfyui.load_workflow("sdxl_img2img", game)
    assert workflow.reference == {} and artgen_comfyui.effective_workflow(workflow, "init", game) is workflow


def test_a_mode_the_workflow_cannot_run_is_refused_naming_the_modes_it_has(game):
    with pytest.raises(artgen_preset.PresetError, match=r"'sao_sfx' cannot run the reference mode 'init' \(its modes: none\)"):
        artgen_comfyui.effective_workflow(artgen_comfyui.load_workflow("sao_sfx"), "init")
    with pytest.raises(artgen_preset.PresetError, match=r"'sdxl_img2img' cannot run the reference mode 'structure' \(its modes: init\)"):
        artgen_comfyui.effective_workflow(artgen_comfyui.load_workflow("sdxl_img2img"), "structure")


def test_a_preset_whose_workflow_cannot_run_its_reference_is_refused_at_load(game):
    graph, inputs = engine_workflow("sdxl_basic")
    del inputs["reference"]
    write_workflow(game, "plain", graph, inputs)
    with pytest.raises(artgen_preset.PresetError, match="wood.json: the workflow 'plain' cannot run"):
        preset_with(game, workflow="plain", reference=REFERENCE)


# What only the text part of a model's workflow takes: a source picture replaces that part
TEXT_PART_INPUTS = {"prompt", "negative", "width", "height", "steps", "cfg", "sampler", "scheduler", "checkpoint", "vae"}


def test_the_engines_maps_keep_every_input_of_their_bases_but_the_text_part_a_source_replaces():
    found = artgen_comfyui.find_workflows(None)
    mapped_any = False
    for name, base in found.items():
        assert isinstance(base, artgen_comfyui.Workflow), f"{name}: {base}"
        for mode, target in base.reference.items():
            mapped_any = True
            variant = found[target]
            assert artgen_comfyui.REFERENCE_IMAGE_INPUT in variant.inputs
            assert variant.kind == base.kind
            lacking = {k for k in base.inputs if k not in artgen_comfyui.RESERVED_KEYS and k not in variant.inputs}
            if artgen_reference.MODES[mode].of_model:
                assert lacking == TEXT_PART_INPUTS, f"{target} lacks {lacking} of {name}"
                assert {"seed", "faces", "texture", "bg_model"} <= set(variant.inputs)
            else:
                assert artgen_reference.MODES[mode].weight_input in variant.inputs
                assert lacking == set(), f"{target} lacks {lacking} of {name}"
    assert mapped_any


def test_the_source_graph_lays_the_picture_over_grey_of_its_own_size_and_goes_on_like_its_base():
    base, variant = artgen_comfyui.load_workflow("trellis2_model"), artgen_comfyui.load_workflow("trellis2_model_source")
    assert artgen_comfyui.modes_of(base) == artgen_comfyui.modes_of(variant) == ["source"]
    graph = variant.graph
    classes = {node["class_type"] for node in graph.values()}
    assert not classes & {"CheckpointLoaderSimple", "CLIPTextEncode", "EmptyLatentImage"}, "no SDXL"
    size = graph["26"]["inputs"]
    assert graph[size["width"][0]]["class_type"] == "GetImageSize" and size["width"][0] == size["height"][0]
    assert "ImageScale" not in classes, "a trimmed sprite is not square: nothing crops it to a fixed size"
    assert graph["103"]["inputs"]["image"] == graph["104"]["inputs"]["images"] == ["27", 0]
    for node in set(graph) - {"20", "21", "22", "26", "27", "103", "104"}:
        assert graph[node] == base.graph[node], node


@pytest.mark.parametrize("name, drop", [
    ("trellis2_model_source", "reference_image"),
    ("sdxl_img2img", "prompt"),
])
def test_only_a_model_made_from_a_picture_does_without_a_prompt(game, name, drop):
    graph, inputs = engine_workflow(name)
    del inputs[drop]
    write_workflow(game, "mine", graph, inputs)
    with pytest.raises(artgen_preset.PresetError, match="the input 'prompt' is not named"):
        artgen_comfyui.load_workflow("mine", game)


@pytest.mark.parametrize("base, change, message", [
    ("sdxl_basic", lambda inputs: None, "mapped from a model workflow only"),
    ("trellis2_model", lambda inputs: inputs.pop("reference_image") and inputs.update(prompt=["20", "image"]),
     "does not name the input 'reference_image'"),
])
def test_a_source_map_that_cannot_run_is_refused(game, base, change, message):
    graph, inputs = engine_workflow("trellis2_model_source")
    change(inputs)
    write_workflow(game, "variant", graph, inputs)
    base_graph, base_inputs = engine_workflow(base)
    base_inputs["reference"] = {"source": "variant"}
    write_workflow(game, "base", base_graph, base_inputs)
    with pytest.raises(artgen_preset.PresetError, match=message) as error:
        artgen_comfyui.load_workflow("base", game)
    assert "base.inputs.json" in str(error.value)


def test_the_img2img_graphs_lay_the_picture_under_the_alpha_and_end_like_their_bases():
    for base_name, variant_name in (("sdxl_basic", "sdxl_img2img"), ("sdxl_cutout", "sdxl_img2img_cutout")):
        base, variant = artgen_comfyui.load_workflow(base_name), artgen_comfyui.load_workflow(variant_name)
        assert variant.graph["3"]["inputs"]["latent_image"] == ["28", 0], "the sampler starts from the encoded picture"
        classes = [n["class_type"] for n in variant.graph.values()]
        for needed in ("LoadImage", "ImageScale", "InvertMask", "ImageCompositeMasked", "EmptyImage", "VAEEncode"):
            assert needed in classes
        assert "EmptyLatentImage" not in classes
        assert variant.graph[variant.inputs["output"]]["class_type"] == base.graph[base.inputs["output"]]["class_type"]
        ending = {k: v for k, v in base.graph.items() if k in ("8", "9", "11", "12", "13", "14")}
        for node, value in ending.items():
            assert {k: v for k, v in variant.graph[node].items() if k != "inputs"} == {k: v for k, v in value.items() if k != "inputs"}
    assert artgen_comfyui.load_workflow("sdxl_img2img").graph["3"]["inputs"]["denoise"] == 0.6


def test_the_style_graphs_start_from_noise_and_hand_the_adapter_the_picture_over_grey():
    for base_name, variant_name in (("sdxl_basic", "sdxl_ipadapter"), ("sdxl_cutout", "sdxl_ipadapter_cutout")):
        base, variant = artgen_comfyui.load_workflow(base_name), artgen_comfyui.load_workflow(variant_name)
        graph = variant.graph
        adapter = next(node for node, n in graph.items() if n["class_type"] == "IPAdapterAdvanced")
        assert graph["3"]["inputs"]["model"] == [adapter, 0], "the sampler runs the model the adapter patched"
        assert graph[adapter]["inputs"]["model"] == ["4", 0]
        assert graph[graph[adapter]["inputs"]["ipadapter"][0]]["class_type"] == "IPAdapterModelLoader"
        assert graph[graph[adapter]["inputs"]["clip_vision"][0]]["class_type"] == "CLIPVisionLoader"
        assert graph[graph[adapter]["inputs"]["image"][0]]["class_type"] == "ImageCompositeMasked", "the picture goes in over flat grey"
        assert graph["3"]["inputs"]["latent_image"] == ["5", 0] and graph["3"]["inputs"]["denoise"] == 1.0
        assert graph["5"]["class_type"] == "EmptyLatentImage"
        assert "denoise" not in variant.inputs, "the weight of the mode is the adapter's, not a denoise"
        assert graph[adapter]["inputs"]["weight_type"] == "style transfer"
        assert variant.inputs["weight_type"] == [adapter, "weight_type"] and variant.inputs["adapter_weight"] == [adapter, "weight"]
        assert variant.graph[variant.inputs["output"]]["class_type"] == base.graph[base.inputs["output"]]["class_type"]
        for node, value in base.graph.items():
            if node in ("8", "9", "11", "12", "13", "14"):
                assert {k: v for k, v in graph[node].items() if k != "inputs"} == {k: v for k, v in value.items() if k != "inputs"}


CONTROL_INPUTS = ("reference_image", "control_strength", "control_net", "canny_low", "canny_high", "control_end")


def test_the_structure_graphs_start_from_noise_and_hold_the_edges_of_the_picture_over_grey():
    for base_name, variant_name in (("sdxl_basic", "sdxl_controlnet"), ("sdxl_cutout", "sdxl_controlnet_cutout")):
        base, variant = artgen_comfyui.load_workflow(base_name), artgen_comfyui.load_workflow(variant_name)
        graph = variant.graph
        for key in CONTROL_INPUTS:
            assert key in variant.inputs, key
        apply = graph["3"]["inputs"]["positive"][0]
        assert graph[apply]["class_type"] == "ControlNetApplyAdvanced"
        assert graph["3"]["inputs"]["positive"] == [apply, 0] and graph["3"]["inputs"]["negative"] == [apply, 1]
        assert graph[apply]["inputs"]["positive"] == ["6", 0] and graph[apply]["inputs"]["negative"] == ["7", 0], "between the two prompts and the sampler"
        assert graph[apply]["inputs"]["vae"] == ["10", 0]
        assert graph[graph[apply]["inputs"]["control_net"][0]]["class_type"] == "ControlNetLoader"
        canny = graph[apply]["inputs"]["image"][0]
        assert graph[canny]["class_type"] == "Canny"
        assert graph[graph[canny]["inputs"]["image"][0]]["class_type"] == "ImageCompositeMasked", "the picture goes in over flat grey"
        assert graph["3"]["inputs"]["model"] == ["4", 0], "the ControlNet patches the conditioning, not the model"
        assert graph["3"]["inputs"]["latent_image"] == ["5", 0] and graph["3"]["inputs"]["denoise"] == 1.0
        assert graph["5"]["class_type"] == "EmptyLatentImage"
        assert "denoise" not in variant.inputs, "the weight of the mode is the ControlNet's strength, not a denoise"
        assert variant.inputs["control_strength"] == [apply, "strength"] and variant.inputs["control_end"] == [apply, "end_percent"]
        assert variant.inputs["canny_low"] == [canny, "low_threshold"] and variant.inputs["canny_high"] == [canny, "high_threshold"]
        assert variant.graph[variant.inputs["output"]]["class_type"] == base.graph[base.inputs["output"]]["class_type"]
        for node, value in base.graph.items():
            if node in ("8", "9", "11", "12", "13", "14"):
                assert {k: v for k, v in graph[node].items() if k != "inputs"} == {k: v for k, v in value.items() if k != "inputs"}


def test_the_structure_graphs_size_the_latent_the_picture_and_the_grey_by_the_same_width_and_height():
    for name in ("sdxl_controlnet", "sdxl_controlnet_cutout"):
        variant = artgen_comfyui.load_workflow(name)
        assert variant.inputs["width"] == [["5", "width"], ["21", "width"], ["24", "width"], ["26", "width"]]
        assert variant.inputs["height"] == [["5", "height"], ["21", "height"], ["24", "height"], ["26", "height"]]


@pytest.mark.parametrize("name", sorted(p.name[:-len(".json")] for p in artgen_comfyui.ENGINE_WORKFLOWS.glob("*.json") if not p.name.endswith(".inputs.json")))
def test_every_link_of_an_engine_graph_points_to_a_node_of_it(name):
    graph, _ = engine_workflow(name)
    for node_id, node in graph.items():
        for field, value in node["inputs"].items():
            if isinstance(value, list):
                assert value[0] in graph, f"{name}: node {node_id} input {field} links to the missing node {value[0]}"


@pytest.mark.parametrize("change, message", [
    (lambda inputs, graph: inputs.pop("steps"), "does not name the input 'steps' of 'base'"),
    (lambda inputs, graph: inputs.pop("denoise"), "does not name the input 'denoise'"),
    (lambda inputs, graph: inputs.pop("reference_image"), "does not name the input 'reference_image'"),
    (lambda inputs, graph: inputs.update(reference={"init": "sdxl_basic"}), "has a reference map of its own"),
    (lambda inputs, graph: inputs.update(kind="audio"), "makes audio, not image"),
])
def test_a_mapped_workflow_that_lacks_what_its_base_has_is_refused(game, change, message):
    graph, inputs = engine_workflow("sdxl_img2img")
    change(inputs, graph)
    write_workflow(game, "variant", graph, inputs)
    base_graph, base_inputs = engine_workflow("sdxl_basic")
    base_inputs["reference"] = {"init": "variant"}
    write_workflow(game, "base", base_graph, base_inputs)
    with pytest.raises(artgen_preset.PresetError, match=message) as error:
        artgen_comfyui.load_workflow("base", game)
    assert "base.inputs.json" in str(error.value)


@pytest.mark.parametrize("reference", [["init"], {"depth": "sdxl_img2img"}, {"init": ""}, {"init": 3}, {"init": "nope"}])
def test_a_malformed_map_is_refused(game, reference):
    graph, inputs = engine_workflow("sdxl_basic")
    inputs["reference"] = reference
    write_workflow(game, "base", graph, inputs)
    with pytest.raises(artgen_preset.PresetError, match="base.inputs.json"):
        artgen_comfyui.load_workflow("base", game)


def test_a_workflow_that_maps_itself_is_refused_not_looped(game):
    graph, inputs = engine_workflow("sdxl_img2img")
    inputs["reference"] = {"init": "sdxl_img2img"}
    write_workflow(game, "sdxl_img2img", graph, inputs)
    with pytest.raises(artgen_preset.PresetError, match="has a reference map of its own"):
        artgen_comfyui.load_workflow("sdxl_img2img", game)


def test_the_reference_key_is_not_an_input_of_the_form_nor_of_params(game):
    described = artgen_comfyui.load_workflow("sdxl_basic").describe()
    assert "reference" not in described["inputs"]
    with pytest.raises(artgen_preset.PresetError, match="set by the service"):
        preset_with(game, params={"reference": 1})
    with pytest.raises(artgen_preset.PresetError, match="set by the service"):
        preset_with(game, params={"reference_image": "x.png"})


# --- the graph


def test_a_graph_with_a_reference_sets_the_picture_and_the_denoise_and_leaves_the_template_alone(game):
    preset = preset_with(game)
    reference = use_of(preset, weight=0.25)
    templates = json.dumps([preset.workflow.graph, reference.workflow.graph], sort_keys=True)
    graph = graph_of(preset, "knight", 7, file_prefix="artgen_x", reference=reference)
    assert graph["20"]["inputs"]["image"] == "artgen_ref_x.png"
    assert graph["3"]["inputs"]["denoise"] == 0.75
    assert graph["3"]["inputs"]["seed"] == 7 and graph["3"]["inputs"]["steps"] == 12
    assert graph["6"]["inputs"]["text"] == "a knight"
    for node in ("21", "24", "26"):
        assert (graph[node]["inputs"]["width"], graph[node]["inputs"]["height"]) == (512, 768)
    assert graph["9"]["inputs"]["filename_prefix"] == "artgen_x"
    assert json.dumps([preset.workflow.graph, reference.workflow.graph], sort_keys=True) == templates
    assert "20" not in graph_of(preset, "knight", 7)


def test_a_style_graph_sets_the_picture_and_the_adapter_weight_and_has_no_denoise_to_touch(game):
    preset = preset_with(game, workflow="sdxl_cutout")
    reference = use_of(preset, mode="style", weight=1.3)
    graph = graph_of(preset, "knight", 7, reference=reference)
    assert graph["20"]["inputs"]["image"] == "artgen_ref_x.png"
    assert graph["32"]["inputs"]["weight"] == 1.3 and graph["32"]["inputs"]["weight_type"] == "style transfer"
    assert graph["3"]["inputs"]["denoise"] == 1.0, "the mode has no denoise: the sampler starts from noise"
    assert (graph["5"]["inputs"]["width"], graph["5"]["inputs"]["height"]) == (512, 768)
    assert graph["12"]["class_type"] == "RemoveBackground"
    assert artgen_comfyui.models_of(graph)["ipadapter_file"] == ["ip-adapter-plus_sdxl_vit-h.safetensors"]


def test_a_structure_graph_sets_the_picture_the_strength_and_the_sizes_and_has_no_denoise_to_touch(game):
    preset = preset_with(game, workflow="sdxl_cutout")
    reference = use_of(preset, mode="structure", weight=1.1)
    graph = graph_of(preset, "knight", 7, reference=reference)
    assert graph["20"]["inputs"]["image"] == "artgen_ref_x.png"
    assert graph["42"]["inputs"]["strength"] == 1.1
    assert graph["3"]["inputs"]["denoise"] == 1.0, "the mode has no denoise: the sampler starts from noise"
    for node in ("5", "21", "24", "26"):
        assert (graph[node]["inputs"]["width"], graph[node]["inputs"]["height"]) == (512, 768)
    assert graph["12"]["class_type"] == "RemoveBackground"
    assert artgen_comfyui.models_of(graph)["control_net_name"] == ["xinsir-controlnet-canny-sdxl-1.0.safetensors"]


def test_a_graph_without_a_reference_is_what_it_was(game):
    preset = preset_with(game)
    graph = graph_of(preset, "knight", 7)
    assert graph["5"]["inputs"]["width"] == 512 and "denoise" in graph["3"]["inputs"] and graph["3"]["inputs"]["denoise"] == 1.0


def test_a_denoise_in_params_collides_with_the_weight(game):
    write_preset(game, "direct", {**PRESET, "workflow": "sdxl_img2img", "params": {"denoise": 0.3}})
    preset = artgen_preset.load_preset(game / "artgen" / "presets" / "direct.json", game)
    with pytest.raises(artgen_preset.PresetError, match="\"denoise\" is set by the reference weight"):
        graph_of(preset, "x", 1, reference=use_of(preset))


def test_a_reference_workflow_run_without_a_reference_is_refused(game):
    write_preset(game, "direct", {**PRESET, "workflow": "sdxl_img2img", "reference": REFERENCE})
    preset = artgen_preset.load_preset(game / "artgen" / "presets" / "direct.json", game)
    assert preset.workflow.name == "sdxl_img2img"
    assert graph_of(preset, "x", 1, reference=use_of(preset))["3"]["inputs"]["denoise"] == 0.75
    with pytest.raises(artgen_preset.PresetError, match="needs a reference picture"):
        graph_of(preset, "x", 1)


def test_a_game_workflow_with_its_own_map_runs_through_the_mapped_one(game):
    graph, inputs = engine_workflow("sdxl_img2img")
    graph = copy.deepcopy(graph)
    graph["3"]["inputs"]["steps"] = 99
    write_workflow(game, "variant", graph, inputs)
    base_graph, base_inputs = engine_workflow("sdxl_basic")
    base_inputs["reference"] = {"init": "variant"}
    write_workflow(game, "mine", base_graph, base_inputs)
    preset = preset_with(game, workflow="mine", params={})
    reference = use_of(preset, app_root=game)
    assert reference.workflow.name == "variant" and reference.workflow.source == "app"
    assert graph_of(preset, "x", 1, reference=reference)["3"]["inputs"]["steps"] == 99


# --- the picture

PNG = tiny_png(4, 4, (200, 10, 10))
JPEG = b"\xff\xd8\xff\xe0" + b"\0" * 16
WEBP = b"RIFF\x24\0\0\0WEBPVP8 " + b"\0" * 16


def put(game, relative, data):
    path = game / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def test_a_picture_inside_the_game_root_is_read_with_its_hash_and_a_name_by_content(game):
    put(game, "assets/artgen/rook.png", PNG)
    image = artgen_reference.resolve_image(game, "assets/artgen/rook.png")
    assert image.data == PNG and image.sha256 == hashlib.sha256(PNG).hexdigest() and image.extension == ".png"
    assert artgen_comfyui.upload_name(image) == f"artgen_ref_{image.sha256[:16]}.png"
    put(game, "other/copy.png", PNG)
    assert artgen_comfyui.upload_name(artgen_reference.resolve_image(game, "other/copy.png")) == artgen_comfyui.upload_name(image)


@pytest.mark.parametrize("data, extension", [(PNG, ".png"), (JPEG, ".jpg"), (WEBP, ".webp")])
def test_the_extension_comes_from_the_first_bytes_not_from_the_name(game, data, extension):
    put(game, "assets/x.dat", data)
    assert artgen_reference.resolve_image(game, "assets/x.dat").extension == extension


def test_an_absolute_path_of_any_picture_is_taken(game, tmp_path):
    path = put(tmp_path / "elsewhere", "pic.png", PNG)
    assert artgen_reference.resolve_image(game, str(path)).data == PNG
    assert artgen_reference.resolve_image(None, str(path)).data == PNG, "an absolute path needs no app root"


@pytest.mark.parametrize("image", ["//server/share/x.png", r"\\server\share\x.png", r"\\?\C:\x.png", r"\\.\C:\x.png", "//?/C:/x.png"])
def test_a_network_or_device_path_is_refused_before_it_is_opened(game, image):
    with pytest.raises(artgen_reference.ReferenceImageError, match="network or device path"):
        artgen_reference.resolve_image(game, image)


def test_a_relative_path_needs_the_game_root(game):
    with pytest.raises(artgen_reference.ReferenceImageError, match="no app root"):
        artgen_reference.resolve_image(None, "assets/x.png")


@pytest.mark.parametrize("image", ["../x.png", "a/../x.png", "assets/..", "a\\x.png", "C:x.png", "a/x\0.png"])
def test_a_relative_path_cannot_leave_the_game_root(game, tmp_path, image):
    put(tmp_path, "x.png", PNG)
    put(game, "a/x.png", PNG)
    with pytest.raises(artgen_reference.ReferenceImageError, match="must be a '/'-separated path|outside|not a file"):
        artgen_reference.resolve_image(game, image)


def test_a_link_out_of_the_game_root_is_refused(game, tmp_path):
    outside = put(tmp_path / "outside", "secret.png", PNG)
    try:
        (game / "assets").mkdir()
        (game / "assets" / "link.png").symlink_to(outside)
    except (OSError, NotImplementedError):
        pytest.skip("no symlinks here")
    with pytest.raises(artgen_reference.ReferenceImageError, match="outside the app root"):
        artgen_reference.resolve_image(game, "assets/link.png")


@pytest.mark.parametrize("make, message", [
    (lambda game: (game / "assets").mkdir() or "assets", "not a file"),
    (lambda game: "missing.png", "not a file"),
    (lambda game: put(game, "text.png", b"this is not a picture") and "text.png", "not a PNG, JPEG or WebP"),
    (lambda game: put(game, "empty.png", b"") and "empty.png", "not a PNG, JPEG or WebP"),
    (lambda game: put(game, "riff.png", b"RIFF\0\0\0\0WAVEfmt ") and "riff.png", "not a PNG, JPEG or WebP"),
    (lambda game: put(game, "big.png", PNG + b"\0" * artgen_reference.MAX_REFERENCE_BYTES) and "big.png", "the limit is"),
])
def test_what_is_no_small_picture_is_refused_naming_the_path(game, make, message):
    image = make(game)
    with pytest.raises(artgen_reference.ReferenceImageError, match=message) as refused:
        artgen_reference.resolve_image(game, image)
    assert f"'{image}'" in str(refused.value)


# --- who named the path: a preset's pictures stay in the app, a request's may be anywhere


def request_of(app_root, preset, reference=None):
    return artgen_service.Request(preset=preset, subject="knight", app_root=app_root, reference=reference)


def style_preset(game, *images):
    """A preset whose pictures the provider only takes as files, several at once: preparing its reference asks no server."""
    reference = {"mode": "style", "image": images[0], **({"moreImages": list(images[1:])} if images[1:] else {})}
    data = {"preset": 1, "provider": "gemini", "prompt": "a {subject}", "reference": reference}
    return artgen_preset.parse_preset(data, "wood", game)


@pytest.fixture
def pictures(game, tmp_path):
    """(inside, outside): a picture of the app and one beside the app's folder."""
    return put(game, "assets/rook.png", PNG), put(tmp_path / "elsewhere", "private.png", PNG)


def assert_refused(request, preset_name, path):
    with pytest.raises(artgen_service.RequestError, match="not inside the app.*Reference slot") as refused:
        artgen_service.prepare_reference(request)
    assert f"the preset '{preset_name}'" in str(refused.value) and f"'{path}'" in str(refused.value)


@pytest.mark.parametrize("outside_path", [
    lambda game, outside: str(outside),
    lambda game, outside: str(game / ".." / "elsewhere" / "private.png"),
    lambda game, outside: str(outside) + "\0",
], ids=["outside", "up and out of the root", "nul"])
def test_a_presets_absolute_path_outside_the_app_is_refused(game, pictures, outside_path):
    path = outside_path(game, pictures[1])
    assert_refused(request_of(game, style_preset(game, path)), "wood", path)


def test_every_picture_of_a_preset_is_held_to_the_app(game, pictures):
    outside = str(pictures[1])
    assert_refused(request_of(game, style_preset(game, "assets/rook.png", outside)), "wood", outside)


def test_a_draft_is_held_like_a_file(game, pictures):
    outside = str(pictures[1])
    data = {**PRESET, "reference": {"mode": "init", "image": outside}}
    draft = artgen_preset.parse_preset(data, artgen_preset.DRAFT, game, source=artgen_preset.DRAFT)
    assert_refused(request_of(game, draft), "draft", outside)


def test_a_presets_pictures_inside_the_app_are_read_by_a_relative_and_an_absolute_path(game, pictures):
    preset = style_preset(game, "assets/rook.png", str(pictures[0]))
    _, read = artgen_service.prepare_reference(request_of(game, preset))
    assert [picture.data for picture in read] == [PNG, PNG]


def test_a_requests_picture_may_lie_anywhere_whatever_the_preset_names(game, pictures):
    outside = str(pictures[1])
    preset = style_preset(game, outside)
    reference, read = artgen_service.prepare_reference(request_of(game, preset, {"mode": "style", "image": outside}))
    assert reference["image"] == outside and [picture.data for picture in read] == [PNG]


def test_a_presets_link_inside_the_app_that_leads_out_is_refused(game, pictures):
    link = game / "assets" / "link.png"
    try:
        link.symlink_to(pictures[1])
    except (OSError, NotImplementedError):
        pytest.skip("no symlinks here")
    assert_refused(request_of(game, style_preset(game, str(link))), "wood", str(link))


def test_only_an_engine_preset_also_reads_the_engines_assets(game, tmp_path, monkeypatch):
    assets = tmp_path / "engine" / "assets"
    path = str(put(assets, "stock.png", PNG))
    monkeypatch.setattr(artgen_reference, "ENGINE_ASSETS", assets)
    data = {**PRESET, "reference": {"mode": "init", "image": path}}
    engines = artgen_preset.parse_preset(data, "stock", game, source=artgen_preset.SOURCE_ENGINE)
    assert artgen_service.prepare_reference(request_of(game, engines))[1][0].data == PNG
    assert artgen_service.prepare_reference(request_of(None, engines))[1][0].data == PNG
    apps = artgen_preset.parse_preset(data, "stock", game)
    assert_refused(request_of(game, apps), "stock", path)
    assert_refused(request_of(None, apps), "stock", path)
