"""
Writing an app's order (tools/artgen/ci/order/CLAUDE.md, "Writing one"): what `artgen.py order` does. What to carry is read by the
rules of the run itself (ci_generate, artgen_order), and the written text is held to them before anybody files it. Standard library
only.
"""

import base64
import json
import re
import tempfile
from pathlib import Path

import artgen_alpha
import artgen_ci
import artgen_comfyui
import artgen_cutout
import artgen_jpeg
import artgen_order
import artgen_preset
import artgen_reference
import artgen_store
import ci_generate
from artgen_order import OrderError

# Of the text: the CI hands on at most 64 KiB of an entry, its title among them
MAX_ORDER_BYTES = 60 * 1024
# A picture is halved only while its longer side is above this, so that a sketch keeps its shape
MIN_SHRUNK_SIDE = 256
SKETCH_MODE = "structure"
# DEL and the C1 set: JSON leaves them as they are, and a subject file may hold no control character
RAW_CONTROLS = re.compile("[\x7f-\x9f]")


def write_order(app_root, preset, subject=None, subjects_file=None, app=None, say=print):
    """The text of an order for `preset` of the app at `app_root`, of one `subject` or the objects of `subjects_file`; an
    OrderError says why there is none. `app` defaults to the app folder's name; `say` gets a line per picture made smaller."""
    try:
        return _write(Path(app_root), preset, subject, subjects_file, app, say)
    except (ci_generate.Refusal, artgen_preset.PresetError, artgen_reference.ReferenceImageError) as error:
        raise OrderError(str(error)) from error
    except (OSError, UnicodeError) as error:
        raise OrderError(f"the order cannot be written: {error}") from error


def _write(app_root, preset, subject, subjects_file, app, say):
    if not app_root.is_dir():
        raise OrderError(f"there is no app folder at {app_root}")
    if app is None:
        app = artgen_store.fitted_app_name(artgen_store.app_name(app_root))
    if subjects_file is None:
        items = [artgen_ci.Item("", "", subject)]
    else:
        items = ci_generate.batch_of(ci_generate.read_subject_file(subjects_file))
        if items is None:
            raise OrderError(f"{subjects_file} lists no objects: it needs a line `{ci_generate.BATCH_MARK}`")
    used = {name: ci_generate.preset_of(app_root, name) for name in (preset, *(item.preset for item in items if item.preset))}
    data = {"app": app, "preset": preset}
    if subjects_file is None:
        data["subject"] = subject
    else:
        data["subjects"] = [{"name": item.name, "text": item.text, **({"preset": item.preset} if item.preset else {})}
                            for item in items]
    presets = {name: found.data for name, found in used.items() if found.source == artgen_preset.SOURCE_APP}
    workflows = _workflows(app_root, used.values())
    files = _pictures(app_root, items, used, preset)
    data.update({key: value for key, value in (("presets", presets), ("workflows", workflows)) if value})
    text = _fitted(data, files, say)
    _check(text, preset, used)
    return text


def _workflows(app_root, presets):
    """The app's own graphs the presets run, those their reference maps name included: the engine's are on the machine already."""
    found, seen = {}, set()
    queue = [preset.workflow.name for preset in presets if preset.workflow]
    while queue:
        name = queue.pop()
        if name in seen:
            continue
        seen.add(name)
        folder = app_root / "artgen" / "workflows"
        if (folder / f"{name}.json").is_file():
            found[name] = {"graph": artgen_preset.read_json(folder / f"{name}.json"),
                           "inputs": artgen_preset.read_json(folder / f"{name}.inputs.json")}
        queue.extend(artgen_comfyui.load_workflow(name, app_root, mapped=True).reference.values())
    return dict(sorted(found.items()))


def _sketches(items, used, preset):
    """(path, preset) of the sketch each listed picture may have, under the run's own condition (ci_generate.requests_of)."""
    for item in items:
        chosen = used[item.preset or preset]
        if item.name and chosen.kind == artgen_preset.KIND_IMAGE:
            yield f"{ci_generate.SKETCHES}/{item.name}.png", chosen


def _pictures(app_root, items, used, preset):
    """path -> bytes of the presets' reference pictures and the objects' sketches."""
    paths = []
    for found in used.values():
        if found.reference is not None:
            for image in artgen_reference.images_of(found.reference):
                if Path(image).is_absolute():
                    raise OrderError(f"the preset '{found.name}' names the reference picture by the absolute path {image!r}: copy it "
                                     "into the app and name it from the app's folder")
                paths.append(image)
    paths.extend(path for path, _ in _sketches(items, used, preset) if (app_root / path).is_file())
    files = {path: artgen_reference.resolve_image(app_root, path).data for path in dict.fromkeys(paths)}
    if len(files) > artgen_order.MAX_FILES:
        raise OrderError(f"the run needs {len(files)} pictures, an order holds at most {artgen_order.MAX_FILES}: order fewer objects")
    for path, content in files.items():
        if artgen_order.picture_size(content) is None:
            raise OrderError(f"the picture '{path}' is no PNG or JPEG picture")
    return files


def _text(data, files):
    if files:
        data = {**data, "files": {path: base64.b64encode(content).decode("ascii") for path, content in files.items()}}
    body = json.dumps(data, ensure_ascii=False, separators=(",", ":"))
    body = RAW_CONTROLS.sub(lambda found: f"\\u{ord(found.group()):04x}", body)
    return f"artgen-order: {artgen_order.VERSION}\n{body}\n"


def _sizes(files):
    for path, content in files.items():
        width, height = artgen_order.picture_size(content)
        yield f"{path} {width}x{height} {len(content)} bytes"


def _fitted(data, files, say):
    """The text of `data` with its `files`, the largest of them halved one at a time until it is within MAX_ORDER_BYTES."""
    files = dict(files)
    decoded = {}
    while True:
        text = _text(data, files)
        size = len(text.encode("utf-8"))
        if size <= MAX_ORDER_BYTES:
            return text
        halvable = [path for path, content in files.items() if max(artgen_order.picture_size(content)) > MIN_SHRUNK_SIDE]
        if not halvable:
            pictures = "; ".join(_sizes(files)) or "it has none"
            raise OrderError(f"the order is {size} bytes, at most {MAX_ORDER_BYTES}, and no picture above {MIN_SHRUNK_SIDE} px is "
                             f"left to make smaller (pictures: {pictures}). Order fewer objects or shorten the texts")
        path = max(halvable, key=lambda one: len(files[one]))
        before = next(_sizes({path: files[path]}))
        width, height, planes = decoded.get(path) or _planes(path, files[path])
        planes = [_halved(width, height, plane) for plane in planes]
        width, height = (width + 1) // 2, (height + 1) // 2
        decoded[path] = width, height, planes
        files[path] = _encoded(width, height, planes)
        say(f"shrunk {before} -> {width}x{height} {len(files[path])} bytes")


def _planes(path, content):
    """(width, height, planes) of a picture: red, green, blue and, when some of it is transparent, alpha."""
    try:
        if content.startswith(artgen_alpha.PNG_SIGNATURE):
            width, height, planes = artgen_alpha.read_colour(content)
            alpha = artgen_alpha.read_alpha(content)
            if alpha is not None and alpha.pixels.count(artgen_alpha.OPAQUE) != len(alpha.pixels):
                planes = [*planes, alpha.pixels]
            return width, height, planes
        picture = artgen_jpeg.decode(content)
        return picture.width, picture.height, [picture.pixels[channel::3] for channel in range(3)]
    except (artgen_alpha.AlphaError, artgen_jpeg.JpegError) as error:
        raise OrderError(f"the order is too big and the picture '{path}' cannot be read to make it smaller: {error}") from error


def _halved(width, height, plane):
    """A box filter over 2x2 blocks; an odd last column or row is counted twice."""
    halved = bytearray()
    for y in range(0, height, 2):
        upper = plane[y * width:(y + 1) * width]
        lower = plane[(y + 1) * width:(y + 2) * width] if y + 1 < height else upper
        if width % 2:
            upper, lower = upper + upper[-1:], lower + lower[-1:]
        halved += bytes((a + b + c + d + 2) >> 2 for a, b, c, d in zip(upper[0::2], upper[1::2], lower[0::2], lower[1::2]))
    return bytes(halved)


def _encoded(width, height, planes):
    if len(planes) == 3 and planes[0] == planes[1] == planes[2]:
        return artgen_cutout.encode_grey_png(width, height, planes[0])
    rgb = bytearray(3 * width * height)
    for channel in range(3):
        rgb[channel::3] = planes[channel]
    return artgen_cutout.encode_png(width, height, bytes(rgb), planes[3] if len(planes) > 3 else None)


def _check(text, preset, used):
    """What the run would refuse, found here: the order is parsed, written out and its presets loaded as the run does it."""
    order = artgen_order.parse_order(text)
    with tempfile.TemporaryDirectory(prefix="artgen-order-") as folder:
        root = Path(folder)
        artgen_order.materialise(order, root)
        loaded = {name: ci_generate.preset_of(root, name) for name in used}
        ci_generate.models_run(list(order.items), {"": loaded[preset], **loaded})
        for path, chosen in _sketches(order.items, loaded, preset):
            if path in order.files:
                artgen_comfyui.effective_workflow(chosen.workflow, SKETCH_MODE, root)
