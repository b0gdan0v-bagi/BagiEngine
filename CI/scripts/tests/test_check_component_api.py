"""check_component_api.py on small headers made in a temp folder."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import check_component_api as check  # noqa: E402

HEADER = "src/Modules/BECore/Thing.h"

BASE = """\
class IComponent : public RefCounted {
    BE_CLASS(IComponent, FACTORY_BASE)
public:
    BE_CPP_ONLY("engine: the loader") virtual void Initialize() {}
};
"""


def write(root: Path, text: str, header: str = HEADER) -> None:
    base = root / "src/Modules/BECore/IComponent.h"
    base.parent.mkdir(parents=True, exist_ok=True)
    base.write_text(BASE, encoding="utf-8")
    path = root / header
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def run(root: Path, capsys, *extra: str) -> tuple[int, list[str]]:
    code = check.main(["--root", str(root), *extra])
    return code, capsys.readouterr().out.splitlines()


def component(body: str, head: str = "class Thing : public IComponent", name: str = "Thing") -> str:
    """A component whose *body* starts at line 4 and is public."""
    return f"{head} {{\n    BE_CLASS({name})\npublic:\n{body}\n}};\n"


def findings(root: Path, capsys, text: str) -> list[str]:
    """The findings as `line: [rule] Class::method` for the one header *text*."""
    write(root, text)
    code, lines = run(root, capsys)
    assert code == (1 if lines else 0)
    return [" ".join(line.removeprefix(HEADER + ":").split(" ")[:3]) for line in lines[:-1]]


def test_marked_methods_are_exit_zero_with_no_output(tmp_path, capsys):
    write(tmp_path, component('    BE_FUNCTION void Play();\n    BE_CPP_ONLY("engine: the renderer") void Submit();'))
    assert run(tmp_path, capsys) == (0, [])


def test_an_unmarked_method_is_reported_with_file_and_line(tmp_path, capsys):
    write(tmp_path, component("    /// Doc\n    [[nodiscard]] const Vector<int>& GetItems() const;"))
    code, lines = run(tmp_path, capsys)
    assert code == 1
    assert lines == [
        f'{HEADER}:5: [unmarked] Thing::GetItems has neither BE_FUNCTION nor BE_CPP_ONLY("reason")',
        "1 component API finding(s) to fix",
    ]


@pytest.mark.parametrize("declaration", [
    "Thing() = default;",
    "explicit Thing(int a) : _a{a}, _b(a) {}",
    "~Thing() override = default;",
    "bool operator==(const Thing& other) const = default;",
    "void operator()(int a) const {}",
    "explicit operator bool() const { return true; }",
    "static Thing* Make();",
    "void OnAttached() override;",
    "void OnDraw() override {}",
    "void Seal() final;",
    "void Copy(const Thing&) = delete;",
    "void Attach(PassKey<SceneNode>, int value);",
    "friend class Other;",
    "friend bool Same(const Thing& a, const Thing& b) { return true; }",
    "template <typename T, typename> friend struct Traits;",
    "using Callback = void (*)(int);",
    "void (*_callback)(int) = nullptr;",
    "FixedFunction<void(int)> _onDone;",
    "MoveOnlyFunction<void()> _later = [this]() { Run(); };",
    "float _values[kCount * (1 + 1)] = {};",
    "Vector<int> _items{Make(1)};",
    "static constexpr size_t kSize = sizeof(int);",
    "BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1), step(0.05)) float _weight = 1.0f;",
    "BE_EVENT_FIELD ObjectEvent<Done> _done;",
    "enum class Mode { A, B };",
])
def test_what_is_left_out_by_rule_is_no_finding(tmp_path, capsys, declaration):
    assert findings(tmp_path, capsys, component("    " + declaration)) == []


def test_only_public_members_are_checked(tmp_path, capsys):
    text = (
        "class Thing : public IComponent {\n"
        "    void Implicit();\n"
        "    BE_POOLED_SINGLE_THREAD(Thing)\n"
        "    void StillPrivate();\n"
        "protected:\n"
        "    void Guarded();\n"
        "public:\n"
        "    void Open();\n"
        "private:\n"
        "    void Hidden();\n"
        "};\n"
    )
    assert findings(tmp_path, capsys, text) == ["8: [unmarked] Thing::Open"]


def test_a_struct_is_public_from_its_start(tmp_path, capsys):
    text = "struct Thing : IComponent {\n    void Open();\n};\n"
    assert findings(tmp_path, capsys, text) == ["2: [unmarked] Thing::Open"]


def test_a_reflection_macro_leaves_the_class_public(tmp_path, capsys):
    text = "class Thing : public IComponent {\n    BE_CLASS(Thing)\n    void Open();\n};\n"
    assert findings(tmp_path, capsys, text) == ["3: [unmarked] Thing::Open"]


def test_members_of_nested_types_are_not_checked(tmp_path, capsys):
    body = "    struct Part : IComponent {\n        void Inner();\n    };\n    Part GetPart() const;"
    assert findings(tmp_path, capsys, component(body)) == ["7: [unmarked] Thing::GetPart"]


def test_bases_are_followed_through_other_headers_and_second_bases(tmp_path, capsys):
    write(tmp_path, "class Middle : public IComponent {};\n", "src/Modules/Physics/src/Middle.h")
    text = (
        "class Leaf : public IInput, public BECore::Middle {\npublic:\n    void A();\n};\n"
        "class Deeper : public Leaf {\npublic:\n    void B();\n};\n"
        "class Other : public IInput {\npublic:\n    void C();\n};\n"
    )
    assert findings(tmp_path, capsys, text) == ["3: [unmarked] Leaf::A", "7: [unmarked] Deeper::B"]


@pytest.mark.parametrize("head", [
    "class Thing final : public IComponent",
    "class BE_API Thing : public IComponent",
    "class [[nodiscard]] Thing : public IComponent",
    "class alignas(16) Thing : public Mixin<void(int)>, public IComponent",
])
def test_a_class_head_the_generator_does_not_read_is_not_skipped(tmp_path, capsys, head):
    assert findings(tmp_path, capsys, component("    void Open();", head)) == ["4: [unmarked] Thing::Open"]


def test_a_class_scope_macro_without_a_semicolon_does_not_swallow_the_next_method(tmp_path, capsys):
    body = "    BE_POOLED_SINGLE_THREAD(Thing)\n    void A();\n    CORE_ENUM(Mode, uint8_t, X, Y)\n    void B();"
    assert findings(tmp_path, capsys, component(body)) == ["5: [unmarked] Thing::A", "7: [unmarked] Thing::B"]


def test_braces_of_defaults_and_bodies_neither_hide_nor_split_a_declaration(tmp_path, capsys):
    body = (
        "    bool Play(int clip, const Options& options = {}, Name layer = {});\n"
        "    int Get() const {\n        if (true) {\n            return 1;\n        }\n        return 0;\n    };\n"
        "    template <typename T = int>\n    T* Find(T fallback = T{}) noexcept(noexcept(T{}))\n    {\n        return nullptr;\n    }\n"
        "    void Last();"
    )
    assert findings(tmp_path, capsys, component(body)) == [
        "4: [unmarked] Thing::Play",
        "5: [unmarked] Thing::Get",
        "11: [unmarked] Thing::Find",
        "16: [unmarked] Thing::Last",
    ]


def test_preprocessor_lines_are_not_read(tmp_path, capsys):
    body = "#define HELPER(x) void x(); \\\n    void x##More();\n#if BE_WITH_EDITOR\n    void Edit();\n#endif"
    assert findings(tmp_path, capsys, component(body)) == ["7: [unmarked] Thing::Edit"]


def test_markers_in_comments_and_strings_do_not_count(tmp_path, capsys):
    body = (
        '    // BE_CPP_ONLY("engine: x")\n    void A();\n'
        '    /* BE_FUNCTION */ void B();\n'
        '    void C(Name name = "BE_FUNCTION"_intern);'
    )
    assert findings(tmp_path, capsys, component(body)) == [
        "5: [unmarked] Thing::A", "6: [unmarked] Thing::B", "7: [unmarked] Thing::C"]


@pytest.mark.parametrize("marker", ["BE_CPP_ONLY", "BE_CPP_ONLY()", 'BE_CPP_ONLY("")', 'BE_CPP_ONLY("  ")', "BE_CPP_ONLY(kReason)"])
def test_a_marker_without_a_non_empty_literal_is_a_reason_finding(tmp_path, capsys, marker):
    assert findings(tmp_path, capsys, component(f"    {marker} void A();")) == ["4: [reason] Thing::A:"]


def test_a_reason_split_over_two_literals_and_lines_counts(tmp_path, capsys):
    body = '    BE_CPP_ONLY("engine: the "\n                "loader")\n    void A();'
    assert findings(tmp_path, capsys, component(body)) == []


def test_both_markers_on_one_declaration_are_a_finding(tmp_path, capsys):
    body = '    BE_FUNCTION BE_CPP_ONLY("engine: x") void A();'
    assert findings(tmp_path, capsys, component(body)) == ["4: [both] Thing::A"]


@pytest.mark.parametrize("body", [
    'BE_CPP_ONLY("x") void OnDraw() override;',
    'BE_CPP_ONLY("x") static void Make();',
    'BE_CPP_ONLY("x") float _a = 0.0f;',
    'BE_CPP_ONLY("x");',
    'BE_CPP_ONLY("x") public:',
    'private:\n    BE_CPP_ONLY("x") void A();',
    'struct Part {\n        BE_CPP_ONLY("x") void A();\n    };',
])
def test_a_marker_on_what_is_no_checked_method_is_stray(tmp_path, capsys, body):
    result = findings(tmp_path, capsys, component("    " + body))
    assert len(result) == 1 and "[stray]" in result[0]


def test_a_marker_in_a_class_that_is_no_component_is_stray(tmp_path, capsys):
    text = 'class Plain {\npublic:\n    BE_CPP_ONLY("x") void A();\n};\n'
    assert findings(tmp_path, capsys, text) == ["3: [stray] BE_CPP_ONLY"]


def test_dir_limits_the_report_and_not_the_bases(tmp_path, capsys):
    write(tmp_path, "class Middle : public IComponent {\npublic:\n    void A();\n};\n", "src/Modules/BECore/Middle.h")
    write(tmp_path, "class Leaf : public Middle {\npublic:\n    void B();\n};\n", "src/Modules/Physics/Leaf.h")
    code, lines = run(tmp_path, capsys, "--dir", "src/Modules/Physics")
    assert code == 1
    assert lines[0].startswith("src/Modules/Physics/Leaf.h:3: [unmarked] Leaf::B") and len(lines) == 2


def test_vendored_folders_are_not_read(tmp_path, capsys):
    write(tmp_path, component("    void A();"), "src/Modules/imgui/Thing.h")
    assert run(tmp_path, capsys) == (0, [])


@pytest.mark.parametrize("arguments", [["--dir", "src/Missing"], ["--nonsense"]])
def test_a_bad_argument_is_exit_two(tmp_path, capsys, arguments):
    write(tmp_path, component(""))
    assert run(tmp_path, capsys, *arguments)[0] == 2


def test_a_tree_without_the_root_component_is_exit_two_and_not_clean(tmp_path, capsys):
    (tmp_path / "src/Modules").mkdir(parents=True)
    assert run(tmp_path, capsys)[0] == 2


def test_a_declaration_with_no_end_is_exit_two_and_not_clean(tmp_path, capsys):
    write(tmp_path, component("    void A()"))
    assert run(tmp_path, capsys)[0] == 2
