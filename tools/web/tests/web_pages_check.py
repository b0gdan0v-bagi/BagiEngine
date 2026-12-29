"""Builds a renderer's gtest page and runs it: the ctest entries BagiWebGlPageTests and BagiWebGpuPageTests of the full run.

    python tools/web/tests/web_pages_check.py --api webgl|webgpu --build <desktop build folder>

The desktop build cooks the shaders (a page has no shader tool); the page is built in a folder of its own below it, and web_gl_tests.py
runs it with the Python of the web venv. Exit code: that of web_gl_tests.py; 77 without the pinned Emscripten SDK or the web venv;
1 when the cook, the configure or the build failed, which is never a skip."""

import argparse
import subprocess
import sys
from collections.abc import Callable
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_DIR / "CI" / "scripts"))

import setup_emsdk  # noqa: E402
import setup_web_venv  # noqa: E402
from web_smoke import EXIT_FAILED, EXIT_SKIPPED  # noqa: E402

WEB_PRESET = "web-release-single-thread"
COOKED_APP = "BagiDemo"
# The folder below the desktop build, the option that adds the page, and its target
PAGES = {
    "webgl": ("web-gl-tests", "ENGINE_WEB_GL_TESTS", "BagiWebGlTests"),
    "webgpu": ("web-gpu-tests", "ENGINE_WEB_GPU_TESTS", "BagiWebGpuTests"),
}


def missing_tool() -> str | None:
    """What this machine lacks to build and run a page, None when nothing."""
    if not setup_emsdk.is_installed(setup_emsdk.sdk_dir(), setup_emsdk.EMSDK_VERSION):
        return f"the Emscripten SDK {setup_emsdk.EMSDK_VERSION} is not installed (CI/scripts/setup_emsdk.py)"
    if not setup_web_venv.is_installed(setup_web_venv.venv_dir()):
        return "the web venv is not installed (CI/scripts/setup_web_venv.py)"
    return None


def build_commands(cmake: str, api: str, build: Path) -> list[list[str]]:
    folder, option, target = PAGES[api]
    page_build = build / folder
    return [
        [cmake, "--build", str(build), "--target", f"{COOKED_APP}Cook"],
        [cmake, "--preset", WEB_PRESET, "-B", str(page_build), f"-D{option}=ON",
         f"-DENGINE_WEB_SHADER_DIR={(build / 'cooked' / COOKED_APP).as_posix()}"],
        [cmake, "--build", str(page_build), "--target", target],
    ]


def run_command(api: str, build: Path) -> list[str]:
    python = setup_web_venv.venv_python(setup_web_venv.venv_dir())
    runner = ENGINE_DIR / "tools" / "web" / "tests" / "web_gl_tests.py"
    return [str(python), str(runner), "--build", str(build / PAGES[api][0] / "bin"), "--api", api]


def main(argv: list[str] | None = None, runner: Callable = subprocess.run) -> int:
    parser = argparse.ArgumentParser(description="Build a renderer's gtest page and run it.")
    parser.add_argument("--api", choices=sorted(PAGES), required=True)
    parser.add_argument("--build", type=Path, required=True, help="the desktop build folder")
    parser.add_argument("--cmake", default="cmake")
    options = parser.parse_args(argv)
    reason = missing_tool()
    if reason:
        print(f"SKIP: {reason}")
        return EXIT_SKIPPED
    build = options.build.resolve()
    for command in build_commands(options.cmake, options.api, build):
        print(f"+ {subprocess.list2cmdline(command)}", flush=True)
        # the engine root, where the web preset is declared
        if runner(command, cwd=ENGINE_DIR, check=False).returncode != 0:
            print(f"FAIL: {subprocess.list2cmdline(command)}")
            return EXIT_FAILED
    return runner(run_command(options.api, build), cwd=ENGINE_DIR, check=False).returncode


if __name__ == "__main__":
    sys.exit(main())
