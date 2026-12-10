"""wasm_names.py: the symbol map, where it is found, which name a function gets, and the demangler (a fake one and the SDK's)."""

import wasm_fixtures as fx
import pytest

import wasm_names
from wasm_reader import WasmError, read_module


def write_map(folder, text, name="Game.html.symbols"):
    path = folder / name
    path.write_text(text, encoding="utf-8")
    return path


def test_the_symbol_map_reads_index_and_name(tmp_path):
    path = write_map(tmp_path, "0:_ZN3foo3barEv\n7:main\n12:a:b\n\n")
    assert wasm_names.read_symbol_map(path) == {0: "_ZN3foo3barEv", 7: "main", 12: "a:b"}


@pytest.mark.parametrize(
    "text, line",
    [("0:a\nnot a line\n", 2), ("0:a\n:b\n", 2), ("x:a\n", 1), ("1:\n", 1), ("0:a\n1:b\n0:c\n", 3), ("-1:a\n", 1), ("0:a\n 5:b\n", 2)],
    ids=["no colon", "no index", "index not a number", "no name", "index twice", "negative index", "space before index"],
)
def test_a_bad_line_of_the_symbol_map_is_named_by_its_number(tmp_path, text, line):
    with pytest.raises(WasmError, match=f"line {line}"):
        wasm_names.read_symbol_map(write_map(tmp_path, text))


def test_a_missing_symbol_map_is_a_wasm_error(tmp_path):
    with pytest.raises(WasmError):
        wasm_names.read_symbol_map(tmp_path / "nothing.symbols")


def test_the_symbol_map_is_found_beside_the_wasm_in_the_order_of_its_suffixes(tmp_path):
    wasm = tmp_path / "Game.wasm"
    assert wasm_names.find_symbol_map(wasm) is None
    write_map(tmp_path, "", "Game.js.symbols")
    assert wasm_names.find_symbol_map(wasm).name == "Game.js.symbols"
    write_map(tmp_path, "", "Game.symbols")
    assert wasm_names.find_symbol_map(wasm).name == "Game.symbols"
    write_map(tmp_path, "", "Game.html.symbols")
    assert wasm_names.find_symbol_map(wasm).name == "Game.html.symbols"


def test_a_map_of_another_game_is_not_taken(tmp_path):
    write_map(tmp_path, "", "Other.html.symbols")
    assert wasm_names.find_symbol_map(tmp_path / "Game.wasm") is None


def named_module():
    return read_module(
        fx.module(
            imports=("func", "func"),
            bodies=(fx.EMPTY_BODY,) * 4,
            customs_after=(fx.name_section({2: "from_names_2", 3: "from_names_3", 4: "from_names_4"}),),
        )
    )


def test_a_name_comes_from_the_map_then_the_name_section_then_func_index():
    names = wasm_names.function_names(named_module(), {2: "from_map_2", 3: "from_map_3", 40: "unused"})
    assert names == {2: "from_map_2", 3: "from_map_3", 4: "from_names_4", 5: "func[5]"}


def test_only_functions_with_a_body_are_named():
    assert sorted(wasm_names.function_names(named_module(), {0: "an_import", 1: "another"})) == [2, 3, 4, 5]


def test_an_empty_name_is_no_name():
    module = read_module(fx.module(bodies=(fx.EMPTY_BODY,), customs_after=(fx.name_section({0: ""}),)))
    assert wasm_names.function_names(module, {}) == {0: "func[0]"}


def calls(folder):
    log = folder / "calls.txt"
    return log.read_text(encoding="utf-8") if log.exists() else ""


def test_only_mangled_names_go_through_one_process(tmp_path, fake_demangler):
    names = ["main", "_Z3foov", "__cxx_global_var_init.3", "_ZN2ns1fEi", "func[9]"]
    assert wasm_names.demangle(names, fake_demangler) == ["main", "demangled(_Z3foov)", "__cxx_global_var_init.3", "demangled(_ZN2ns1fEi)", "func[9]"]
    assert calls(tmp_path) == "RUN\n_Z3foov\n_ZN2ns1fEi\n"


def test_names_that_are_not_mangled_start_no_process(tmp_path, fake_demangler):
    assert wasm_names.demangle(["main", "memcpy"], fake_demangler) == ["main", "memcpy"]
    assert calls(tmp_path) == ""


def test_a_name_with_a_line_break_stays_and_shifts_nothing(tmp_path, fake_demangler):
    names = ["_Z1av", "_Z1b\nv", "_Z1cv"]
    assert wasm_names.demangle(names, fake_demangler) == ["demangled(_Z1av)", "_Z1b\nv", "demangled(_Z1cv)"]


def test_an_answer_of_another_length_leaves_the_names_and_warns_once(short_demangler):
    warnings = []
    names = ["_Z1av", "_Z1bv", "x"]
    assert wasm_names.demangle(names, short_demangler, warnings.append) == names
    assert len(warnings) == 1


def test_a_demangler_that_cannot_run_leaves_the_names_and_warns_once(tmp_path):
    warnings = []
    assert wasm_names.demangle(["_Z1av"], tmp_path / "missing", warnings.append) == ["_Z1av"]
    assert len(warnings) == 1


def test_without_a_demangler_the_names_stay_and_nothing_is_said_here():
    warnings = []
    assert wasm_names.demangle(["_Z1av", "x"], None, warnings.append) == ["_Z1av", "x"]
    assert warnings == []


def make_sdk(folder, with_tool=True):
    tool = folder / wasm_names.SDK_DEMANGLER
    tool.parent.mkdir(parents=True)
    if with_tool:
        tool.write_text("")
    return folder


def test_the_demangler_of_the_sdk_comes_before_the_one_on_path(tmp_path):
    sdk = make_sdk(tmp_path / "sdk")
    assert wasm_names.find_demangler(sdk, which=lambda name: "/usr/bin/" + name) == sdk / wasm_names.SDK_DEMANGLER


def test_llvm_cxxfilt_on_path_comes_before_cxxfilt_of_the_system(tmp_path):
    sdk = make_sdk(tmp_path / "sdk", with_tool=False)
    assert wasm_names.find_demangler(sdk, which=lambda name: "/usr/bin/" + name).name == "llvm-cxxfilt"
    assert wasm_names.find_demangler(sdk, which=lambda name: "/usr/bin/c++filt" if name == "c++filt" else None).name == "c++filt"


def test_no_demangler_is_none(tmp_path):
    assert wasm_names.find_demangler(tmp_path / "no-sdk", which=lambda name: None) is None


REAL_DEMANGLER = wasm_names.find_demangler()


@pytest.mark.skipif(REAL_DEMANGLER is None, reason="no llvm-cxxfilt or c++filt: install the SDK (CI/scripts/setup_emsdk.py)")
def test_the_real_demangler_reads_the_names_of_the_engine():
    names = [
        "_ZN5eastl6vectorIiNS_9allocatorEE9push_backERKi",
        "_ZN2ns5Class3fooEv",
        "_Znwm",
        "_ZTV3Foo",
        "memcpy",
    ]
    result = wasm_names.demangle(names, REAL_DEMANGLER)
    assert result[0] == "eastl::vector<int, eastl::allocator>::push_back(int const&)"
    assert result[1] == "ns::Class::foo()"
    assert result[2] == "operator new(unsigned long)"
    assert result[3] == "vtable for Foo"
    assert result[4] == "memcpy"
