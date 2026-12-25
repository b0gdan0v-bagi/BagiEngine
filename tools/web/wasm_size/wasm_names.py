"""The names of the functions of a `.wasm`: the Emscripten symbol map, the `name` section, and the demangler that turns `_Z...` into
the text a person reads. Standard library only, Python 3.10+.

Where a name comes from, first hit wins (`function_names`):

1. The symbol map. A Release web link writes it beside the page, `<App>.html.symbols`, through emcc's `--emit-symbol-map`
   (`cmake/BagiWeb.cmake`), one `index:name` per line; the index is the function index of the `.wasm` (imports included), the name
   is the mangled one. The link strips the `name` section of a Release file, so the map is the only place its names are left; it is
   never packaged, so the download does not change.
2. The `name` section of the file, which a Debug build keeps (it links with `-g`). It is the fallback, and the only source for a
   file that has no map beside it.
3. `func[<index>]`.

The demangler is the SDK's `llvm-cxxfilt`, not our own: an Itanium demangler is large, and the machine that builds a web page has the
SDK. Without any, the names stay mangled and the caller says so once.
"""

from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path
from typing import Callable, Mapping

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "CI" / "scripts"))

import setup_emsdk  # noqa: E402
from wasm_reader import MANGLED_PREFIX, UNNAMED_PREFIX, WasmError, WasmModule  # noqa: E402

# Beside the .wasm, in the order tried: the name emcc's link gives it (the page's name plus .symbols), then the two older forms
SYMBOL_MAP_SUFFIXES = (".html.symbols", ".symbols", ".js.symbols")
DEMANGLER_NAMES = ("llvm-cxxfilt", "c++filt")
SDK_DEMANGLER = Path("upstream") / "bin" / "llvm-cxxfilt"
DEMANGLER_TIMEOUT_SECONDS = 600


def read_symbol_map(path: Path) -> dict[int, str]:
    """{function index: name} of a map of `index:name` lines. A line that is not that, or an index twice, is a `WasmError` that
    names the line. Blank lines are skipped. The name is everything after the first colon."""
    try:
        text = Path(path).read_text(encoding="utf-8", errors="replace")
    except OSError as error:
        raise WasmError(f"{path}: {error.strerror or error}") from error
    symbols: dict[int, str] = {}
    for number, line in enumerate(text.splitlines(), start=1):
        if not line.strip():
            continue
        index_text, colon, name = line.partition(":")
        if not colon or not index_text.isdecimal() or not name:
            raise WasmError(f"{path}: line {number} is not `index:name`")
        index = int(index_text)
        if index in symbols:
            raise WasmError(f"{path}: line {number} repeats index {index}")
        symbols[index] = name
    return symbols


def find_symbol_map(wasm_path: Path) -> Path | None:
    for suffix in SYMBOL_MAP_SUFFIXES:
        candidate = wasm_path.parent / f"{wasm_path.stem}{suffix}"
        if candidate.is_file():
            return candidate
    return None


def function_names(module: WasmModule, symbol_map: Mapping[int, str]) -> dict[int, str]:
    """{index: name} of every function that has a body (an import has no bytes to count)."""
    names = {}
    for body in module.bodies:
        names[body.index] = symbol_map.get(body.index) or module.function_names.get(body.index) or f"{UNNAMED_PREFIX}{body.index}]"
    return names


def find_demangler(sdk_folder: Path | None = None, which: Callable[[str], str | None] = shutil.which) -> Path | None:
    """The SDK's `llvm-cxxfilt` of the pinned SDK (`sdk_folder`), else `llvm-cxxfilt` or `c++filt` on `PATH`; None when there is none."""
    folder = setup_emsdk.sdk_dir() if sdk_folder is None else sdk_folder
    for candidate in (folder / SDK_DEMANGLER, folder / SDK_DEMANGLER.with_name(SDK_DEMANGLER.name + ".exe")):
        if candidate.is_file():
            return candidate
    for name in DEMANGLER_NAMES:
        found = which(name)
        if found:
            return Path(found)
    return None


def warn_on_stderr(message: str) -> None:
    print(f"wasm_size: warning: {message}", file=sys.stderr)


def demangle(names: list[str], demangler: Path | None, warn: Callable[[str], None] = warn_on_stderr) -> list[str]:
    """`names` with every `_Z...` demangled, in one run of `demangler` (one name per line in, one line out). A reply of another length
    (or a failing tool) gives the names unchanged and one warning; with no demangler the names stay and nothing is said here."""
    if demangler is None:
        return list(names)
    # A name with a line break would shift every later line of the answer
    positions = [i for i, name in enumerate(names) if name.startswith(MANGLED_PREFIX) and "\n" not in name and "\r" not in name]
    if not positions:
        return list(names)
    try:
        run = subprocess.run(
            [str(demangler)],
            input="\n".join(names[i] for i in positions) + "\n",
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=DEMANGLER_TIMEOUT_SECONDS,
            check=False,
        )
    except (OSError, subprocess.SubprocessError) as error:
        warn(f"{demangler} could not run ({error}): names stay mangled")
        return list(names)
    lines = run.stdout.split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    if run.returncode != 0 or len(lines) != len(positions):
        warn(f"{demangler} answered {len(lines)} lines for {len(positions)} names (exit {run.returncode}): names stay mangled")
        return list(names)
    result = list(names)
    for position, line in zip(positions, lines):
        result[position] = line
    return result
