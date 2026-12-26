"""Checks of the Emscripten side that need no Emscripten: the pure functions of cmake/BagiWeb.cmake (run through cmake -P) and the
web presets of CMakePresets.json.

    python -m unittest discover tools/web/tests

The tests that run cmake are skipped when cmake is not on PATH.
"""

import importlib.util
import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[3]
PRESETS_FILE = ENGINE_DIR / "CMakePresets.json"
CHECK_SCRIPT = Path(__file__).resolve().parent / "check_bagi_web.cmake"
THREADED_PRESETS = ("web-debug", "web-release", "web-release-stats", "web-editor")
SINGLE_THREAD_PRESETS = ("web-debug-single-thread", "web-release-single-thread", "web-release-single-thread-stats")
STATS_PRESETS = ("web-release-stats", "web-release-single-thread-stats")
EDITOR_PRESETS = ("web-editor",)
WEB_PRESETS = THREADED_PRESETS + SINGLE_THREAD_PRESETS
CMAKE = shutil.which("cmake")


def load_presets() -> dict:
    return json.loads(PRESETS_FILE.read_text(encoding="utf-8"))


def find_preset(presets: dict, kind: str, name: str) -> dict:
    for preset in presets[kind]:
        if preset["name"] == name:
            return preset
    raise KeyError(f"no {kind} preset {name}")


def parents_of(preset: dict) -> list:
    parents = preset.get("inherits", [])
    return [parents] if isinstance(parents, str) else list(parents)


def resolve_configure_preset(presets: dict, name: str) -> dict:
    """The preset with the fields of its parents merged, as CMake does it (the child wins over all, then the FIRST parent that has the field)."""
    preset = find_preset(presets, "configurePresets", name)
    merged: dict = {"cacheVariables": {}}
    for parent in reversed(parents_of(preset)):
        resolved = resolve_configure_preset(presets, parent)
        merged.update({key: value for key, value in resolved.items() if key != "cacheVariables"})
        merged["cacheVariables"].update(resolved["cacheVariables"])
    merged.update({key: value for key, value in preset.items() if key != "cacheVariables"})
    merged["cacheVariables"].update(preset.get("cacheVariables", {}))
    return merged


def inherits_from(presets: dict, name: str, ancestor: str) -> bool:
    parents = parents_of(find_preset(presets, "configurePresets", name))
    return ancestor in parents or any(inherits_from(presets, parent, ancestor) for parent in parents)


class WebPresetsTest(unittest.TestCase):
    def setUp(self):
        self.presets = load_presets()

    def build_preset_ancestors(self, name: str) -> list:
        """The build preset and all its ancestors, nearest first."""
        preset = find_preset(self.presets, "buildPresets", name)
        chain = [preset]
        for parent in parents_of(preset):
            chain += self.build_preset_ancestors(parent)
        return chain

    def test_every_configure_preset_is_a_ninja_build_of_the_right_type(self):
        for name in WEB_PRESETS:
            with self.subTest(name):
                preset = resolve_configure_preset(self.presets, name)
                self.assertEqual(preset["generator"], "Ninja")
                if "debug" in name or name in EDITOR_PRESETS:
                    self.assertEqual(preset["cacheVariables"]["CMAKE_BUILD_TYPE"], "Debug")
                    self.assertNotIn("ENGINE_ENABLE_ASSERTS", preset["cacheVariables"])
                else:
                    self.assertEqual(preset["cacheVariables"]["CMAKE_BUILD_TYPE"], "Release")
                    # The release presets of the other platforms switch the asserts off explicitly (cmake-rules.md, "Presets")
                    self.assertEqual(preset["cacheVariables"]["ENGINE_ENABLE_ASSERTS"], "OFF")
                    self.assertEqual(preset["cacheVariables"]["ENGINE_ENABLE_EXPECTS"], "OFF")

    def test_the_default_presets_are_threaded_and_the_single_thread_ones_say_so(self):
        # The threaded presets set the variable too (OFF), so an old build folder that had it ON is switched back at the next configure
        for name in THREADED_PRESETS:
            with self.subTest(name):
                self.assertEqual(resolve_configure_preset(self.presets, name)["cacheVariables"]["ENGINE_SINGLE_THREAD"], "OFF")
        for name in SINGLE_THREAD_PRESETS:
            with self.subTest(name):
                self.assertEqual(resolve_configure_preset(self.presets, name)["cacheVariables"]["ENGINE_SINGLE_THREAD"], "ON")

    def test_the_stats_presets_switch_the_profiler_on_and_the_others_do_not(self):
        for name in WEB_PRESETS:
            with self.subTest(name):
                variables = resolve_configure_preset(self.presets, name)["cacheVariables"]
                if name in STATS_PRESETS:
                    self.assertEqual(variables["ENGINE_PROFILER_STATS"], "ON")
                    # Allocation counting and Tracy stay off the web; the options file forces them, the presets do not ask
                    self.assertNotIn("ENGINE_PROFILER_ALLOC", variables)
                    self.assertNotIn("ENGINE_PROFILER_TRACY", variables)
                else:
                    self.assertNotIn("ENGINE_PROFILER_STATS", variables)

    def test_the_desktop_stats_presets_count_allocations_and_the_web_ones_do_not_ask(self):
        for name in ("macos-release-stats", "windows-clang-release-stats"):
            with self.subTest(name):
                variables = resolve_configure_preset(self.presets, name)["cacheVariables"]
                self.assertEqual(variables["ENGINE_PROFILER_STATS"], "ON")
                self.assertEqual(variables["ENGINE_PROFILER_ALLOC"], "ON")
                self.assertNotIn("ENGINE_PROFILER_TRACY", variables)

    def test_each_preset_builds_in_a_folder_of_its_own(self):
        folders = {resolve_configure_preset(self.presets, name)["binaryDir"].replace("${presetName}", name) for name in WEB_PRESETS}
        self.assertEqual(len(folders), len(WEB_PRESETS))

    def test_no_tests_in_any_preset_and_the_editor_in_the_editor_preset_only(self):
        # A page with the editor can change everything, so no other preset may get it
        for name in WEB_PRESETS:
            with self.subTest(name):
                variables = resolve_configure_preset(self.presets, name)["cacheVariables"]
                self.assertEqual(variables["ENGINE_BUILD_TESTS"], "OFF")
                self.assertEqual(variables["BE_WITH_EDITOR"], "ON" if name in EDITOR_PRESETS else "OFF")

    def test_the_toolchain_file_is_the_engines_one_that_finds_the_sdk_of_the_machine(self):
        # ${fileDir} is the folder of the CMakePresets.json that holds the preset: the engine root, also when a game includes the file
        for name in WEB_PRESETS:
            with self.subTest(name):
                toolchain = resolve_configure_preset(self.presets, name)["toolchainFile"]
                self.assertEqual(toolchain, "${fileDir}/cmake/toolchains/emscripten.cmake")

    def test_the_presets_do_not_depend_on_the_environment_variable_emsdk(self):
        for name in WEB_PRESETS:
            with self.subTest(name):
                self.assertNotIn("condition", resolve_configure_preset(self.presets, name))
                for build_preset in self.build_preset_ancestors(name):
                    self.assertNotIn("condition", build_preset, build_preset["name"])
        self.assertNotIn("EMSDK", PRESETS_FILE.read_text(encoding="utf-8"))

    def test_every_web_configure_preset_has_a_build_preset(self):
        web = [p["name"] for p in self.presets["configurePresets"] if not p.get("hidden") and inherits_from(self.presets, p["name"], "web")]
        self.assertEqual(sorted(web), sorted(WEB_PRESETS))
        visible_web_named = [p["name"] for p in self.presets["configurePresets"] if not p.get("hidden") and p["name"].startswith("web-")]
        self.assertEqual(sorted(web), sorted(visible_web_named))
        build_targets = {p["name"]: p["configurePreset"] for p in self.presets["buildPresets"] if "configurePreset" in p}
        for name in web:
            with self.subTest(name):
                self.assertEqual(build_targets.get(name), name)

    def test_there_is_no_test_preset_for_the_web(self):
        names = {p["name"] for p in self.presets["testPresets"]}
        for name in WEB_PRESETS:
            self.assertNotIn(name, names)

    def test_the_web_presets_do_not_set_per_machine_values(self):
        for name in WEB_PRESETS:
            variables = resolve_configure_preset(self.presets, name)["cacheVariables"]
            for key in ("VULKAN_SDK", "CMAKE_CXX_COMPILER", "CMAKE_C_COMPILER"):
                self.assertNotIn(key, variables)


@unittest.skipUnless(CMAKE, "cmake is not on PATH")
class CmakeListPresetsTest(unittest.TestCase):
    """cmake --list-presets reads and validates the JSON, and shows that the web presets are listed with no EMSDK."""

    def list_presets(self, kind: str, emsdk) -> str:
        env = dict(os.environ)
        env.pop("EMSDK", None)
        if emsdk is not None:
            env["EMSDK"] = emsdk
        result = subprocess.run([CMAKE, f"--list-presets={kind}"], cwd=ENGINE_DIR, env=env, capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("Error", result.stderr)
        return result.stdout

    def test_the_web_presets_are_listed_with_emsdk_unset_and_set_alike(self):
        for kind in ("configure", "build"):
            for emsdk in (None, "", "C:/nonexistent"):
                with self.subTest(kind=kind, emsdk=emsdk):
                    output = self.list_presets(kind, emsdk)
                    for name in WEB_PRESETS:
                        self.assertIn(f'"{name}"', output)


@unittest.skipUnless(CMAKE, "cmake is not on PATH")
class BagiWebCmakeTest(unittest.TestCase):
    def test_the_pure_functions_of_bagi_web_cmake(self):
        with tempfile.TemporaryDirectory(prefix="bagi_web_cmake_") as scratch:
            result = subprocess.run(
                [CMAKE, f"-DBAGI_ENGINE_DIR={ENGINE_DIR.as_posix()}", f"-DCHECK_DIR={Path(scratch).as_posix()}", "-P", str(CHECK_SCRIPT)],
                capture_output=True,
                text=True,
                check=False,
            )
        output = result.stdout + result.stderr
        self.assertEqual(result.returncode, 0, output)
        self.assertIn("OK", output)


@unittest.skipUnless(CMAKE, "cmake is not on PATH")
class ToolchainWrapperTest(unittest.TestCase):
    """cmake/toolchains/emscripten.cmake under `cmake -P` with a home of its own: the folder it looks in is setup_emsdk.py's."""

    def run_wrapper(self, home: Path, *definitions: str) -> str:
        env = {**os.environ, "HOME": str(home), "LOCALAPPDATA": str(home)}
        result = subprocess.run([CMAKE, *definitions, "-P", str(ENGINE_DIR / "cmake" / "toolchains" / "emscripten.cmake")], env=env,
                                cwd=home, capture_output=True, text=True, check=False)
        return f"{result.returncode}\n{result.stdout}{result.stderr}"

    def sdk_folder(self, home: Path) -> Path:
        spec = importlib.util.spec_from_file_location("setup_emsdk", ENGINE_DIR / "CI" / "scripts" / "setup_emsdk.py")
        setup_emsdk = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(setup_emsdk)
        return setup_emsdk.sdk_dir(environ={"HOME": str(home), "LOCALAPPDATA": str(home)})

    def test_the_sdk_toolchain_in_the_folder_of_setup_emsdk_is_included(self):
        with tempfile.TemporaryDirectory() as scratch:
            home = Path(scratch)
            sdk_toolchain = self.sdk_folder(home) / "upstream" / "emscripten" / "cmake" / "Modules" / "Platform" / "Emscripten.cmake"
            sdk_toolchain.parent.mkdir(parents=True)
            sdk_toolchain.write_text('message(STATUS "the fake SDK toolchain was included")\n', encoding="utf-8")
            output = self.run_wrapper(home)
        self.assertTrue(output.startswith("0\n"), output)
        self.assertIn("the fake SDK toolchain was included", output)

    def test_a_build_folder_configured_with_another_sdk_is_sent_to_fresh(self):
        with tempfile.TemporaryDirectory() as scratch:
            home = Path(scratch)
            sdk_toolchain = self.sdk_folder(home) / "upstream" / "emscripten" / "cmake" / "Modules" / "Platform" / "Emscripten.cmake"
            sdk_toolchain.parent.mkdir(parents=True)
            sdk_toolchain.write_text("", encoding="utf-8")
            same = self.run_wrapper(home, f"-DBE_EMSDK_TOOLCHAIN={sdk_toolchain.as_posix()}")
            other = self.run_wrapper(home, f"-DBE_EMSDK_TOOLCHAIN={(home / 'old' / 'Emscripten.cmake').as_posix()}")
        self.assertTrue(same.startswith("0\n"), same)
        self.assertFalse(other.startswith("0\n"), other)
        self.assertIn("--fresh", other)

    def test_a_change_of_setup_emsdk_configures_the_build_folder_again(self):
        # Without it a new EMSDK_VERSION would build on with the old SDK until somebody configured by hand
        ninja = shutil.which("ninja")
        if ninja is None:
            self.skipTest("ninja is not on PATH")
        with tempfile.TemporaryDirectory() as scratch:
            home = Path(scratch)
            sdk_toolchain = self.sdk_folder(home) / "upstream" / "emscripten" / "cmake" / "Modules" / "Platform" / "Emscripten.cmake"
            sdk_toolchain.parent.mkdir(parents=True)
            sdk_toolchain.write_text("", encoding="utf-8")
            source = home / "project"
            source.mkdir()
            (source / "CMakeLists.txt").write_text("cmake_minimum_required(VERSION 3.31)\nproject(Probe LANGUAGES NONE)\n",
                                                   encoding="utf-8")
            env = {**os.environ, "HOME": str(home), "LOCALAPPDATA": str(home)}
            result = subprocess.run([CMAKE, "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={ninja}",
                                     f"-DCMAKE_TOOLCHAIN_FILE={ENGINE_DIR / 'cmake' / 'toolchains' / 'emscripten.cmake'}",
                                     "-S", str(source), "-B", str(home / "build")], env=env, capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            rules = (home / "build" / "build.ninja").read_text(encoding="utf-8")
        self.assertIn((ENGINE_DIR / "CI" / "scripts" / "setup_emsdk.py").resolve().as_posix(), rules.replace("$:", ":").replace("\\", "/"))

    def test_without_the_sdk_it_stops_and_names_the_script(self):
        with tempfile.TemporaryDirectory() as scratch:
            output = self.run_wrapper(Path(scratch))
        self.assertFalse(output.startswith("0\n"), output)
        self.assertIn("setup_emsdk.py", output)
        self.assertIn("is not installed", output)


class WebThreadsTextTest(unittest.TestCase):
    """What only a configure with Emscripten shows, read from the text of the files: the threads."""

    def cmake_text(self, name: str) -> str:
        return (ENGINE_DIR / "cmake" / name).read_text(encoding="utf-8")

    def test_a_page_configure_without_a_cook_stops_and_names_the_cook(self):
        text = self.cmake_text("BagiWeb.cmake")
        guard = text.index("if(NOT ENGINE_WEB_COOKED_DIR AND NOT ENGINE_WEB_SHADER_DIR)")
        message = text[guard:text.index("endif()", guard)]
        self.assertIn("--target ${TARGET_NAME}Cook", message)
        self.assertIn("-DENGINE_WEB_SHADER_DIR=<desktop build>/cooked/${TARGET_NAME}", message)
        self.assertRegex(text, r'set\(ENGINE_WEB_SHADER_DIR "" CACHE PATH')

    def test_the_slang_sources_are_left_out_of_every_page_package(self):
        text = self.cmake_text("BagiWeb.cmake")
        self.assertRegex(text, r'be_web_exclude_args\(OUT _excludes STREAMED \$\{_streamed\}\)\s+foreach\(_entry IN LISTS _excludes\)')
        self.assertIn('"SHELL:--exclude-file \\"${_pattern}\\""', text)

    def test_an_edit_of_a_pre_js_script_relinks(self):
        text = self.cmake_text("BagiWeb.cmake")
        for name in ("BE_WEB_KEPT_FOLDER_JS", "BE_WEB_SAVES_JS", "BE_WEB_PROJECT_PACK_JS"):
            self.assertRegex(text, r'LINK_DEPENDS[^\n]*"\$\{' + name + r'\}"')

    def test_an_edit_of_the_edits_scripts_relinks_an_editor_page_only(self):
        text = self.cmake_text("BagiWeb.cmake")
        self.assertRegex(text, r'if\(BE_EDITOR_ENABLED\)\s+set_property\(TARGET \$\{TARGET_NAME\} APPEND PROPERTY LINK_DEPENDS '
                               r'"\$\{BE_WEB_EDITS_PACKAGE_JS\}" "\$\{BE_WEB_EDITS_JS\}"\)')
        self.assertRegex(text, r'if\(BE_EDITOR_ENABLED\)\s+set\(_editor EDITOR\)')

    def test_threads_are_not_forced_on_the_web(self):
        text = self.cmake_text("BagiPlatformOptions.cmake")
        self.assertNotRegex(text, r"set\(ENGINE_SINGLE_THREAD [^)]*FORCE\)")
        self.assertIn('option(ENGINE_SINGLE_THREAD "Run the task system without worker threads" OFF)', text)

    def test_the_profiler_follows_the_stats_option_on_the_web_and_alloc_and_tracy_stay_forced_off(self):
        text = self.cmake_text("BagiPlatformOptions.cmake")
        self.assertRegex(text, r"set\(ENGINE_PROFILER \$\{ENGINE_PROFILER_STATS\} CACHE BOOL .*FORCE\)")
        self.assertNotRegex(text, r"set\(ENGINE_PROFILER OFF CACHE BOOL .*FORCE\)")
        for option in ("ENGINE_PROFILER_ALLOC", "ENGINE_PROFILER_TRACY"):
            self.assertRegex(text, rf"set\({option} OFF CACHE BOOL .*FORCE\)")
        self.assertIn("add_compile_definitions(BE_PROFILER_STATS=1)", text)
        self.assertIn("add_compile_definitions(BE_PROFILER_STATS=0)", text)

    def test_pthread_reaches_every_compile_and_the_link_before_the_first_subdirectory(self):
        text = self.cmake_text("BagiPlatformOptions.cmake")
        for variable in ("CMAKE_C_FLAGS", "CMAKE_CXX_FLAGS", "CMAKE_EXE_LINKER_FLAGS"):
            self.assertIn(f'string(APPEND {variable} " -pthread")', text)
        # BagiEngine.cmake includes BagiWeb.cmake (the pool size), then this file, then adds the first subdirectory
        engine = self.cmake_text("BagiEngine.cmake")
        web = engine.index("include(${CMAKE_CURRENT_LIST_DIR}/BagiWeb.cmake)")
        options = engine.index("include(${CMAKE_CURRENT_LIST_DIR}/BagiPlatformOptions.cmake)")
        self.assertLess(web, options)
        self.assertLess(options, engine.index("add_subdirectory(${BAGI_ENGINE_DIR}"))

    def test_sdl_gets_real_threads_in_the_threaded_page_only(self):
        text = self.cmake_text("BagiEngine.cmake")
        self.assertIn("set(SDL_PTHREADS ON CACHE BOOL", text)
        self.assertIn("set(SDL_PTHREADS OFF CACHE BOOL", text)

    def test_the_output_folder_comes_from_the_binary_dir_so_each_page_has_its_own(self):
        text = self.cmake_text("BagiEngine.cmake")
        self.assertIn('set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")', text)
        self.assertIn('set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")', text)
        self.assertIn('set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")', text)
        self.assertNotIn("OUTPUT_BASE_DIR", text)
        # the binary dir is one folder per preset, so the threaded and the single-thread objects never meet
        folders = {resolve_configure_preset(load_presets(), name)["binaryDir"].replace("${presetName}", name) for name in WEB_PRESETS}
        self.assertEqual(len(folders), len(WEB_PRESETS))


class WebFlagsTextTest(unittest.TestCase):
    """What only a configure with Emscripten shows, read from the text of the files (the first real build confirmed them)."""

    def test_the_release_level_is_o2_by_default_and_is_one_cache_variable(self):
        text = (ENGINE_DIR / "cmake" / "BagiWeb.cmake").read_text(encoding="utf-8")
        self.assertIn('set(BE_WEB_OPTIMIZATION "-O2" CACHE STRING', text)
        self.assertIn('set(CMAKE_CXX_FLAGS_RELEASE "${BE_WEB_OPTIMIZATION} -DNDEBUG")', text)
        self.assertIn('set(CMAKE_C_FLAGS_RELEASE "${BE_WEB_OPTIMIZATION} -DNDEBUG")', text)

    def test_the_symbol_map_is_a_link_option_of_every_configuration_but_debug(self):
        # A Release .wasm has no names; the map is what tools/web/wasm_size reads. Debug has the name section from -g.
        text = (ENGINE_DIR / "cmake" / "BagiWeb.cmake").read_text(encoding="utf-8")
        options = [line.strip() for line in text.splitlines() if line.strip().startswith("$<") and "--emit-symbol-map" in line]
        self.assertEqual(options, ["$<$<NOT:$<CONFIG:Debug>>:--emit-symbol-map>"])

    def test_the_web_build_has_no_editor_and_no_warning_about_it_in_debug(self):
        # web-debug sets BE_WITH_EDITOR=OFF; the "ignored in a Debug build" warning must not fire there
        text = (ENGINE_DIR / "cmake" / "BagiEngine.cmake").read_text(encoding="utf-8")
        self.assertRegex(text, r"if\(NOT BE_IS_MULTI_CONFIG AND NOT ENGINE_TARGET_WEB AND NOT ENGINE_TARGET_MOBILE AND CMAKE_BUILD_TYPE STREQUAL \"Debug\"\)\s+message\(WARNING \"BE_WITH_EDITOR=OFF")

    def test_only_an_explicit_on_gives_a_web_build_the_editor(self):
        # AUTO is ON in Debug, so the force has to look at the value and not only at the result
        text = (ENGINE_DIR / "cmake" / "BagiEngine.cmake").read_text(encoding="utf-8")
        self.assertRegex(text, r"if\(\(ENGINE_TARGET_WEB OR ENGINE_TARGET_MOBILE\) AND BE_EDITOR_ENABLED AND NOT BE_WITH_EDITOR_VALUE STREQUAL \"ON\"\)"
                               r"\s+message\([^\n]*\)\s+set\(BE_EDITOR_ENABLED FALSE\)")

    def test_sdl_image_is_built_without_tiff_and_webp_on_the_web_only(self):
        # 444 KB of .wasm (libtiff, libwebp); the forcing sits inside the web condition, in front of the SDL_image subdirectory
        text = (ENGINE_DIR / "cmake" / "BagiEngine.cmake").read_text(encoding="utf-8")
        forced = [line.strip() for line in text.splitlines() if line.strip().startswith(("set(SDLIMAGE_TIF OFF", "set(SDLIMAGE_WEBP OFF"))]
        self.assertEqual(len(forced), 2)
        start = text.index("set(SDLIMAGE_TIF OFF")
        self.assertLess(text.rindex("if(ENGINE_TARGET_WEB)", 0, start), start)
        self.assertLess(start, text.index("endif()", start))
        self.assertLess(text.index("endif()", start), text.index("add_subdirectory(${BAGI_ENGINE_DIR}/external/SDL_image)"))

    def test_the_sdl_renderer_asks_for_vsync_in_a_browser_so_the_loop_stays_on_request_animation_frame(self):
        text = (ENGINE_DIR / "src" / "Modules" / "SDL" / "src" / "CoreSDL" / "SDLRendererBackend.cpp").read_text(encoding="utf-8")
        call = text.index("SDL_SetRenderVSync(_renderer, 1)")
        self.assertEqual(text.rindex("#ifdef __EMSCRIPTEN__", 0, call), text.rindex("#if", 0, call))
        self.assertLess(call, text.index("#endif", call))


if __name__ == "__main__":
    unittest.main()
