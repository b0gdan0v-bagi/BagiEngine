"""check_component_rules.py on small headers made in a temp folder."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import check_component_rules as check  # noqa: E402

BASE = """\
class IComponent : public RefCounted {
    BE_CLASS(IComponent, FACTORY_BASE)
public:
    virtual void OnPropertyWritten(StringView field) {}
    virtual bool WantsInspectorWrites() const {
        return false;
    }
    virtual void SaveRunState(ISerializer& serializer, RunStateNotes& notes) {}
};
"""


def component(name: str, body: str, base: str = "IComponent") -> str:
    return f"class {name} : public {base} {{\n    BE_CLASS({name})\npublic:\n{body}\n}};\n"


SAVES = "    void SaveRunState(ISerializer& serializer, RunStateNotes& notes) override;\n"
HEARS = "    void OnPropertyWritten(StringView field) override;\n"
WANTS = "    bool WantsInspectorWrites() const override {\n        return true;\n    }\n"


def findings(root: Path, text: str, hears: dict | None = None, unsaved: dict | None = None, methods: dict | None = None, actions: str = "") -> list[str]:
    """`[rule] Class` of each finding on the header *text* with these tables and *actions* as the test of the script actions."""
    folder = root / "src/Modules/BECore"
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "IComponent.h").write_text(BASE, encoding="utf-8")
    (folder / "Thing.h").write_text(text, encoding="utf-8")
    test = root / check.ACTIONS_TEST
    test.parent.mkdir(parents=True, exist_ok=True)
    test.write_text(actions, encoding="utf-8")
    found = check.check(root, hears or {}, unsaved or {}, methods or {})
    return [line[line.index("["):].split(" ")[0] + " " + line[line.index("]") + 2:].split(" ")[0] for line in found]


def test_a_handler_the_inspector_never_calls_is_reported_until_it_is_asked_for_or_listed(tmp_path):
    silent = component("Thing", HEARS + SAVES)
    assert findings(tmp_path, silent) == ["[inspector] Thing"]
    assert findings(tmp_path, component("Thing", HEARS + WANTS + SAVES)) == []
    assert findings(tmp_path, silent, hears={"Thing": "reads the field when it uses it"}) == []


def test_the_answer_of_a_base_counts_and_that_of_icomponent_does_not(tmp_path):
    text = component("Base", WANTS + SAVES) + component("Thing", HEARS, base="Base")
    assert findings(tmp_path, text) == []


def test_a_component_with_no_run_state_is_reported_until_it_is_listed(tmp_path):
    assert findings(tmp_path, component("Thing", "")) == ["[run-state] Thing"]
    assert findings(tmp_path, component("Thing", ""), unsaved={"Thing": "no state outside its fields"}) == []


def test_an_abstract_component_needs_no_row_and_its_concrete_child_does(tmp_path):
    text = component("Base", "    virtual void Draw() = 0;") + component("Thing", "    void Draw() override;", base="Base")
    assert findings(tmp_path, text) == ["[run-state] Thing"]


def test_a_row_for_no_class_or_for_one_that_does_not_need_it_is_reported(tmp_path):
    result = findings(tmp_path, component("Thing", SAVES), hears={"Gone": "x"}, unsaved={"Thing": "x"})
    assert result == ["[row] HEARS_NO_INSPECTOR:", "[row] NO_RUN_STATE:"]


MAKES = SAVES + "    BE_FUNCTION void Make(int32_t count);\n"


def test_a_method_a_script_calls_is_reported_until_it_has_a_row(tmp_path):
    assert findings(tmp_path, component("Thing", MAKES)) == ["[method] Thing::Make"]
    assert findings(tmp_path, component("Thing", MAKES), methods={"Thing::Make": check.NO_EDIT}) == []


def test_a_method_that_edits_the_tree_is_reported_until_a_script_action_calls_it(tmp_path):
    rows = {"Thing::Make": check.EDITS}
    # A call of C++ is no call of a script
    assert findings(tmp_path, component("Thing", MAKES), methods=rows, actions="Thing::Make(1); thing:MakeAll()") == ["[action] Thing::Make"]
    assert findings(tmp_path, component("Thing", MAKES), methods=rows, actions=".code = \"v:find('A', 'Thing'):Make(1)\"") == []


def test_a_row_for_no_method_or_one_that_says_neither_is_reported(tmp_path):
    assert findings(tmp_path, component("Thing", SAVES), methods={"Thing::Gone": check.NO_EDIT}) == ["[row] METHODS:"]
    assert findings(tmp_path, component("Thing", MAKES), methods={"Thing::Make": "perhaps"}) == ["[row] METHODS:"]
