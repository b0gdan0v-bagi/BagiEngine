"""What the parser makes of class declarations: the right ClassData, or a warning, never a silent wrong result."""

import pytest

from core.models import ClassData


def only(classes):
    assert len(classes) == 1
    return classes[0]


def kinds_and_lines(warnings):
    return [(w.kind, w.line) for w in warnings]


# ---------------------------------------------------------------------------
# class forms
# ---------------------------------------------------------------------------

def test_plain_struct(parse):
    classes, warnings = parse("""
        struct Foo {
            BE_CLASS(Foo)
        };
    """)
    cls = only(classes)
    assert (cls.name, cls.qualified_name, cls.full_qualified_name, cls.namespace) == ("Foo", "Foo", "Foo", "")
    assert cls.parent_class is None
    assert not cls.is_event and not cls.is_abstract and not cls.is_factory_base
    assert cls.line == 1
    assert warnings == []


def test_plain_class_with_access_specifier(parse):
    classes, warnings = parse("""
        class Foo {
            BE_CLASS(Foo)
        public:
            BE_REFLECT_FIELD int a = 0;
        };
    """)
    assert [f.name for f in only(classes).fields] == ["a"]
    assert warnings == []


def test_parent_class_is_the_first_base_without_access_namespace_or_template_arguments(parse):
    classes, _ = parse("""
        struct Foo : public ns::Base<int>, private Other {
            BE_CLASS(Foo)
        };
    """)
    assert only(classes).parent_class == "Base"


def test_event_marker(parse):
    classes, warnings = parse("""
        struct Hit : EventBase<Hit> {
            BE_EVENT(Hit)
            BE_REFLECT_FIELD int damage = 0;
        };
    """)
    cls = only(classes)
    assert cls.is_event and cls.parent_class == "EventBase"
    assert warnings == []


def test_pure_virtual_method_makes_the_class_abstract(parse):
    classes, _ = parse("""
        struct IFoo {
            BE_CLASS(IFoo)
            virtual void Run() const = 0;
        };
    """)
    assert only(classes).is_abstract


def test_a_pure_virtual_of_a_nested_type_leaves_the_class_concrete(parse):
    classes, _ = parse("""
        struct Foo : Bar {
            BE_CLASS(Foo)
            struct Listener {
                virtual void On() = 0;
            };
            void Run() { }
        };
    """)
    assert not only(classes).is_abstract


def test_final_is_not_recognised_and_warns(parse):
    classes, warnings = parse("""
        class Foo final : public Bar {
            BE_CLASS(Foo)
        };
    """)
    assert classes == []
    assert kinds_and_lines(warnings) == [("class", 2)]


def test_export_macro_is_not_recognised_and_warns(parse):
    classes, warnings = parse("""
        class MY_API Foo {
            BE_CLASS(Foo)
        };
    """)
    assert classes == []
    assert kinds_and_lines(warnings) == [("class", 2)]


def test_alignas_is_not_recognised_and_warns(parse):
    classes, warnings = parse("""
        class alignas(16) Foo {
            BE_CLASS(Foo)
        };
    """)
    assert classes == []
    assert kinds_and_lines(warnings) == [("class", 2)]


def test_attribute_before_the_name_is_reflected(parse):
    classes, warnings = parse("""
        class [[nodiscard]] Foo {
            BE_CLASS(Foo)
        };
    """)
    assert only(classes).name == "Foo"
    assert warnings == []


def test_deprecated_class_keeps_its_base_and_fields(parse):
    classes, warnings = parse("""
        class [[deprecated("use X")]] Foo : public Bar {
            BE_CLASS(Foo)
            BE_REFLECT_FIELD int value;
        };
    """)
    foo = only(classes)
    assert (foo.name, foo.parent_class) == ("Foo", "Bar")
    assert [f.name for f in foo.fields] == ["value"]
    assert warnings == []


def test_class_template_is_reflected_by_its_name(parse):
    # The template header is no obstacle: the regex only looks at `struct Foo {`.
    classes, warnings = parse("""
        template<typename T>
        struct Foo {
            BE_CLASS(Foo)
            BE_REFLECT_FIELD T value;
        };
    """)
    assert [f.name for f in only(classes).fields] == ["value"]
    assert warnings == []


def test_template_specialization_is_not_recognised_and_warns_for_class_and_field(parse):
    classes, warnings = parse("""
        template<>
        struct Foo<int> {
            BE_CLASS(Foo)
            BE_REFLECT_FIELD int value = 0;
        };
    """)
    assert classes == []
    assert kinds_and_lines(warnings) == [("class", 3), ("field", 4)]


def test_forward_declaration_and_friend_are_not_classes(parse):
    classes, warnings = parse("""
        class Foo;
        struct Bar {
            friend class Foo;
            BE_CLASS(Bar)
        };
    """)
    assert [c.name for c in classes] == ["Bar"]
    assert warnings == []


def test_enum_class_in_front_of_a_class_is_harmless(parse):
    classes, warnings = parse("""
        enum class Kind : int { A, B };
        struct Foo {
            BE_CLASS(Foo)
        };
    """)
    assert [c.name for c in classes] == ["Foo"]
    assert warnings == []


def test_marker_naming_another_class_warns_with_both_names(parse):
    classes, warnings = parse("""
        struct Foo {
            BE_CLASS(Other)
        };
    """)
    assert classes == []
    assert kinds_and_lines(warnings) == [("class", 2)]
    assert "BE_CLASS(Other)" in warnings[0].message and "'Foo'" in warnings[0].message


def test_two_classes_in_one_file(parse):
    classes, warnings = parse("""
        struct A { BE_CLASS(A) BE_REFLECT_FIELD int a = 0; };
        struct B : A { BE_CLASS(B) BE_REFLECT_FIELD int b = 0; };
    """)
    assert [(c.name, c.parent_class, [f.name for f in c.fields], c.line) for c in classes] == [
        ("A", None, ["a"], 1),
        ("B", "A", ["b"], 2),
    ]
    assert warnings == []


# ---------------------------------------------------------------------------
# namespaces
# ---------------------------------------------------------------------------

def test_nested_namespaces_with_the_compact_form(parse):
    classes, _ = parse("""
        namespace A::B {
            namespace C {
                struct Foo { BE_CLASS(Foo) };
            }
            struct Bar { BE_CLASS(Bar) };
        }
        struct Baz { BE_CLASS(Baz) };
    """)
    by_name = {c.name: c for c in classes}
    assert by_name["Foo"].full_qualified_name == "A::B::C::Foo"
    assert by_name["Bar"].full_qualified_name == "A::B::Bar"
    assert by_name["Baz"].full_qualified_name == "Baz"
    assert by_name["Foo"].namespace == "A::B::C"


def test_becore_prefix_is_stripped_from_the_qualified_name_only(parse):
    classes, _ = parse("""
        namespace BECore {
            struct Top { BE_CLASS(Top) };
            namespace UI {
                struct Button { BE_CLASS(Button) };
            }
        }
    """)
    by_name = {c.name: c for c in classes}
    assert (by_name["Top"].qualified_name, by_name["Top"].full_qualified_name) == ("Top", "BECore::Top")
    assert (by_name["Button"].qualified_name, by_name["Button"].full_qualified_name) == (
        "UI::Button", "BECore::UI::Button")


def test_namespace_is_left_again_after_its_closing_brace(parse):
    classes, _ = parse("""
        namespace A {
            struct Inner { BE_CLASS(Inner) };
        }  // namespace A
        struct Outer { BE_CLASS(Outer) };
    """)
    assert {c.name: c.namespace for c in classes} == {"Inner": "A", "Outer": ""}


def test_anonymous_namespace_adds_no_segment(parse):
    classes, _ = parse("""
        namespace A {
            namespace {
                struct Foo { BE_CLASS(Foo) };
            }
        }
    """)
    assert only(classes).namespace == "A"


def test_inline_namespace_is_a_segment_of_the_name(parse):
    # Valid C++ (`A::v1::Foo` names the class), only longer than the name a reader would use.
    classes, _ = parse("""
        namespace A {
            inline namespace v1 {
                struct Foo { BE_CLASS(Foo) };
            }
        }
    """)
    assert only(classes).full_qualified_name == "A::v1::Foo"


def test_extern_c_block_adds_no_namespace_and_does_not_unbalance_the_rest(parse):
    classes, warnings = parse("""
        namespace A {
            extern "C" {
                struct Foo { BE_CLASS(Foo) };
            }
            struct Bar { BE_CLASS(Bar) };
        }
        struct Baz { BE_CLASS(Baz) };
    """)
    assert {c.name: c.namespace for c in classes} == {"Foo": "A", "Bar": "A", "Baz": ""}
    assert warnings == []


def test_class_in_a_function_body_is_picked_up_with_the_enclosing_namespace(parse):
    # Not meaningful (generated code could not name it) but not silent either: the generated
    # file fails to compile. Pinned as the behavior of the regex parser.
    classes, warnings = parse("""
        namespace A {
            inline void Run() {
                struct Local { BE_CLASS(Local) };
            }
        }
    """)
    assert only(classes).full_qualified_name == "A::Local"
    assert warnings == []


# ---------------------------------------------------------------------------
# options
# ---------------------------------------------------------------------------

def test_factory_base_option(parse):
    classes, _ = parse("""
        struct IFoo {
            BE_CLASS(IFoo, FACTORY_BASE)
        };
    """)
    cls = only(classes)
    assert cls.is_factory_base and not cls.register_self and cls.element_name is None


def test_register_self_and_element_options(parse):
    classes, _ = parse("""
        struct UIElement {
            BE_CLASS(UIElement, FACTORY_BASE, REGISTER_SELF, ELEMENT=item)
        };
    """)
    cls = only(classes)
    assert (cls.is_factory_base, cls.register_self, cls.element_name) == (True, True, "item")


def test_options_are_case_insensitive_and_tolerate_spaces(parse):
    classes, _ = parse("""
        struct UIElement {
            BE_CLASS( UIElement ,  factory_base ,  element = item )
        };
    """)
    cls = only(classes)
    assert (cls.is_factory_base, cls.element_name) == (True, "item")


def test_an_unknown_option_is_ignored_without_a_warning(parse):
    # Pinned: the options are matched, not validated. A typo such as FACTORY_BAS is dropped silently.
    classes, warnings = parse("""
        struct IFoo {
            BE_CLASS(IFoo, FACTORY_BAS)
        };
    """)
    assert not only(classes).is_factory_base
    assert warnings == []


# ---------------------------------------------------------------------------
# text that looks like a class or a marker but is not
# ---------------------------------------------------------------------------

def test_marker_in_a_line_comment_is_not_a_class(parse):
    classes, warnings = parse("""
        struct Foo {
            // BE_CLASS(Foo)
            int a = 0;
        };
    """)
    assert classes == []
    assert warnings == []


def test_marker_in_a_block_comment_is_not_a_class(parse):
    classes, warnings = parse("""
        /* struct Foo {
            BE_CLASS(Foo)
        }; */
        struct Bar { BE_CLASS(Bar) };
    """)
    assert [c.name for c in classes] == ["Bar"]
    assert warnings == []


def test_marker_in_a_string_literal_is_not_a_class(parse):
    classes, warnings = parse("""
        const char* kText = "struct Foo { BE_CLASS(Foo) };";
        struct Bar { BE_CLASS(Bar) };
    """)
    assert [c.name for c in classes] == ["Bar"]
    assert warnings == []


def test_marker_in_a_raw_string_is_not_a_class(parse):
    classes, warnings = parse("""
        const char* kText = R"x(
            struct Foo { BE_CLASS(Foo) };
        )x";
        struct Bar { BE_CLASS(Bar) };
    """)
    assert [c.name for c in classes] == ["Bar"]
    assert warnings == []
    assert only(classes).line == 4


def test_a_brace_in_a_string_does_not_end_the_class(parse):
    classes, _ = parse("""
        struct Foo {
            BE_CLASS(Foo)
            BE_REFLECT_FIELD const char* a = "}";
            BE_REFLECT_FIELD int b = 0;
        };
    """)
    assert [f.name for f in only(classes).fields] == ["a", "b"]


def test_block_comment_between_the_name_and_the_brace(parse):
    classes, _ = parse("""
        struct Foo /* comment { */ {
            BE_CLASS(Foo)
        };
    """)
    assert [c.name for c in classes] == ["Foo"]


def test_if_0_block_is_still_parsed(parse):
    # Documented limitation: the parser does not run a preprocessor. A reflected class in an
    # `#if 0` block (or behind a macro that is not defined) is generated like any other.
    classes, warnings = parse("""
        #if 0
        struct Dead { BE_CLASS(Dead) };
        #endif
    """)
    assert [c.name for c in classes] == ["Dead"]
    assert warnings == []


@pytest.mark.parametrize("trailer", ["", "\n"])
def test_file_without_a_final_newline(parse, trailer):
    classes, _ = parse("struct Foo { BE_CLASS(Foo) };" + trailer)
    assert [c.name for c in classes] == ["Foo"]


# ---------------------------------------------------------------------------
# ICON= option
# ---------------------------------------------------------------------------

def test_icon_option_alone(parse):
    classes, warnings = parse("""
        struct Foo {
            BE_CLASS(Foo, ICON=image)
        };
    """)
    assert only(classes).icon == "image"
    assert warnings == []


def test_icon_option_with_other_options_and_element(parse):
    classes, warnings = parse("""
        struct UIElement {
            BE_CLASS(UIElement, FACTORY_BASE, ELEMENT=item, ICON=grid-3x3)
        };
    """)
    cls = only(classes)
    assert (cls.is_factory_base, cls.element_name, cls.icon) == (True, "item", "grid-3x3")
    assert warnings == []


def test_icon_key_is_case_insensitive_and_the_value_is_stripped(parse):
    classes, warnings = parse("""
        struct Foo {
            BE_CLASS( Foo ,  icon = mouse-pointer-click )
        };
    """)
    assert only(classes).icon == "mouse-pointer-click"
    assert warnings == []


def test_icon_as_clang_format_writes_it(parse):
    classes, warnings = parse("""
        struct Foo {
            BE_CLASS(Foo, ICON = mouse - pointer - click)
        };
    """)
    assert only(classes).icon == "mouse-pointer-click"
    assert warnings == []


def test_a_class_without_icon_has_an_empty_one(parse):
    classes, _ = parse("""
        struct Foo {
            BE_CLASS(Foo)
        };
    """)
    assert only(classes).icon == ""


@pytest.mark.parametrize("value", ["", "Image", "file code", "layout_dashboard", "lc.image"])
def test_an_invalid_icon_warns_and_is_ignored(parse, value):
    classes, warnings = parse(f"""
        struct Foo {{
            BE_CLASS(Foo, ICON={value})
        }};
    """)
    assert only(classes).icon == ""
    assert kinds_and_lines(warnings) == [("class", 2)]
    assert "ICON=" in warnings[0].message and "'Foo'" in warnings[0].message


def test_icon_survives_the_cache_round_trip(parse):
    classes, _ = parse("""
        struct Foo {
            BE_CLASS(Foo, ICON=bug)
        };
    """)
    restored = ClassData.from_dict(only(classes).to_dict())
    assert restored.icon == "bug"
    old_entry = only(classes).to_dict()
    del old_entry["icon"]
    assert ClassData.from_dict(old_entry).icon == ""


# ---------------------------------------------------------------------------
# CATEGORY= option
# ---------------------------------------------------------------------------

@pytest.mark.parametrize(("written", "value"), [
    ("CATEGORY=render", "render"),
    ("CATEGORY=game-logic-2", "game-logic-2"),
    ("category = game - logic", "game-logic"),
])
def test_category_option(parse, written, value):
    classes, warnings = parse(f"""
        struct Foo {{
            BE_CLASS(Foo, {written})
        }};
    """)
    assert only(classes).category == value
    assert warnings == []


def test_category_with_other_options(parse):
    classes, warnings = parse("""
        struct Foo {
            BE_CLASS(Foo, FACTORY_BASE, ICON=bug, PURPOSE=sim, CATEGORY=logic)
        };
    """)
    cls = only(classes)
    assert (cls.is_factory_base, cls.icon, cls.purpose, cls.category) == (True, "bug", "sim", "logic")
    assert warnings == []


def test_a_class_has_no_category_of_its_own_unless_it_names_one(parse):
    classes, _ = parse("""
        struct Base {
            BE_CLASS(Base, CATEGORY=ui)
        };
        struct Child : Base {
            BE_CLASS(Child)
        };
    """)
    assert [cls.category for cls in classes] == ["ui", ""]


@pytest.mark.parametrize("value", ["", "Render", "game logic", "game_logic", "lc.ui"])
def test_an_invalid_category_warns_and_is_ignored(parse, value):
    classes, warnings = parse(f"""
        struct Foo {{
            BE_CLASS(Foo, CATEGORY={value})
        }};
    """)
    assert only(classes).category == ""
    assert kinds_and_lines(warnings) == [("class", 2)]
    assert "CATEGORY=" in warnings[0].message and "'Foo'" in warnings[0].message


def test_category_survives_the_cache_round_trip(parse):
    classes, _ = parse("""
        struct Foo {
            BE_CLASS(Foo, CATEGORY=audio)
        };
    """)
    restored = ClassData.from_dict(only(classes).to_dict())
    assert restored.category == "audio"
    old_entry = only(classes).to_dict()
    del old_entry["category"]
    assert ClassData.from_dict(old_entry).category == ""


# ---------------------------------------------------------------------------
# PURPOSE= option
# ---------------------------------------------------------------------------

@pytest.mark.parametrize("value", ["sim", "visual", "editor"])
def test_purpose_option(parse, value):
    classes, warnings = parse(f"""
        struct Foo {{
            BE_CLASS(Foo, PURPOSE={value})
        }};
    """)
    assert only(classes).purpose == value
    assert warnings == []


def test_purpose_key_and_value_are_case_insensitive_and_stripped(parse):
    classes, warnings = parse("""
        struct Foo {
            BE_CLASS( Foo ,  purpose = Visual )
        };
    """)
    assert only(classes).purpose == "visual"
    assert warnings == []


def test_purpose_as_clang_format_writes_it(parse):
    classes, warnings = parse("""
        struct Foo {
            BE_CLASS(Foo, PURPOSE = visual)
        };
    """)
    assert only(classes).purpose == "visual"
    assert warnings == []


def test_purpose_with_other_options(parse):
    classes, warnings = parse("""
        struct Foo {
            BE_CLASS(Foo, FACTORY_BASE, ELEMENT=item, ICON=bug, PURPOSE=sim)
        };
    """)
    cls = only(classes)
    assert (cls.is_factory_base, cls.element_name, cls.icon, cls.purpose) == (True, "item", "bug", "sim")
    assert warnings == []


def test_a_class_without_purpose_is_common(parse):
    classes, _ = parse("""
        struct Foo {
            BE_CLASS(Foo)
        };
    """)
    assert only(classes).purpose == "common"


@pytest.mark.parametrize("value", ["", "common", "render", "sim visual"])
def test_an_unknown_purpose_warns_and_is_common(parse, value):
    classes, warnings = parse(f"""
        struct Foo {{
            BE_CLASS(Foo, PURPOSE={value})
        }};
    """)
    assert only(classes).purpose == "common"
    assert kinds_and_lines(warnings) == [("class", 2)]
    assert "PURPOSE=" in warnings[0].message and "'Foo'" in warnings[0].message


def test_purpose_survives_the_cache_round_trip(parse):
    classes, _ = parse("""
        struct Foo {
            BE_CLASS(Foo, PURPOSE=editor)
        };
    """)
    restored = ClassData.from_dict(only(classes).to_dict())
    assert restored.purpose == "editor"
    old_entry = only(classes).to_dict()
    del old_entry["purpose"]
    assert ClassData.from_dict(old_entry).purpose == "common"
