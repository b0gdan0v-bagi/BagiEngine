"""wasm_tree.py: the split of a demangled name into namespaces, classes and a leaf, and the tree that adds up to the file."""

import json

import pytest
import wasm_fixtures as fx

import wasm_tree
from wasm_reader import WasmError, read_module

VECTOR = "eastl::vector<int, eastl::allocator<int>>"

SPLIT_ROWS = [
    # Plain namespaces, classes and overloads
    ("ns::f(int)", ["ns"], "f(int)"),
    ("ns::f(char)", ["ns"], "f(char)"),
    ("ns::Foo::bar(int, char) const", ["ns", "Foo"], "bar(int, char) const"),
    ("a::b::c::d::e()", ["a", "b", "c", "d"], "e()"),
    ("ns::Foo::Foo(ns::Foo const&)", ["ns", "Foo"], "Foo(ns::Foo const&)"),
    ("ns::Foo::~Foo()", ["ns", "Foo"], "~Foo()"),
    ("ns::Foo::sInstance", ["ns", "Foo"], "sInstance"),
    ("ns::Foo::get() &&", ["ns", "Foo"], "get() &&"),
    ("ns::Foo::f(void (*)(int), int ns::Bar::*)", ["ns", "Foo"], "f(void (*)(int), int ns::Bar::*)"),
    # Template arguments stay with the class or the function they belong to
    (f"{VECTOR}::push_back(int const&)", ["eastl", VECTOR.removeprefix("eastl::")], "push_back(int const&)"),
    ("ns::Box<ns::Inner<int>::type>::get()", ["ns", "Box<ns::Inner<int>::type>"], "get()"),
    ("ns::f<ns::A, ns::B>(ns::A)", ["ns"], "f<ns::A, ns::B>(ns::A)"),
    ("ns::A<(1 > 2)>::f()", ["ns", "A<(1 > 2)>"], "f()"),
    ("ns::A<&ns::B::operator>>::f()", ["ns", "A<&ns::B::operator>>"], "f()"),
    ("ns::get[abi:cxx11]()", ["ns"], "get[abi:cxx11]()"),
    ("std::__2::__invoke[abi:nn200100]<ns::A, int>(ns::A&&, int&&)", ["std", "__2"], "__invoke[abi:nn200100]<ns::A, int>(ns::A&&, int&&)"),
    # A return type before the name is no part of the path
    ("void ns::f<int>(int)", ["ns"], "f<int>(int)"),
    ("unsigned long ns::Foo::size<int>() const", ["ns", "Foo"], "size<int>() const"),
    ("std::pair<int, ns::A> ns::make<int>(int)", ["ns"], "make<int>(int)"),
    ("decltype(fp(0)) fmt::v12::loc_value::visit<int>(int&&)", ["fmt", "v12", "loc_value"], "visit<int>(int&&)"),
    ("bool (**std::__2::launder<bool (*)(int)>(bool (**)(int)))(int)", ["std", "__2"], "launder<bool (*)(int)>(bool (**)(int)))(int)"),
    # Operators: the symbol is a name and opens no template
    ("ns::operator<(ns::A const&, ns::A const&)", ["ns"], "operator<(ns::A const&, ns::A const&)"),
    ("ns::operator<<(ns::A&, int)", ["ns"], "operator<<(ns::A&, int)"),
    ("ns::operator<=>(ns::A const&, ns::A const&)", ["ns"], "operator<=>(ns::A const&, ns::A const&)"),
    ("ns::A::operator()(int) const", ["ns", "A"], "operator()(int) const"),
    ("ns::A::operator[](int)", ["ns", "A"], "operator[](int)"),
    ("ns::A::operator->() const", ["ns", "A"], "operator->() const"),
    ("ns::A::operator=(ns::A&&)", ["ns", "A"], "operator=(ns::A&&)"),
    ("ns::A::operator,(int)", ["ns", "A"], "operator,(int)"),
    ("ns::A::operator new(unsigned long)", ["ns", "A"], "operator new(unsigned long)"),
    ("ns::A::operator delete[](void*)", ["ns", "A"], "operator delete[](void*)"),
    ("ns::A::operator int() const", ["ns", "A"], "operator int() const"),
    ("ns::A::operator ns::B<int> const&() const", ["ns", "A"], "operator ns::B<int> const&() const"),
    ("std::__1::operator<<<char, std::__1::char_traits<char>>(int&, char const*)", ["std", "__1"], "operator<<<char, std::__1::char_traits<char>>(int&, char const*)"),
    ("ns::operator< <int>(ns::A<int>, int)", ["ns"], "operator< <int>(ns::A<int>, int)"),
    # Anonymous namespaces, lambdas and names local to a function stay with the function's own path
    ("(anonymous namespace)::foo()", ["(anonymous namespace)"], "foo()"),
    ("ns::(anonymous namespace)::Foo::bar()", ["ns", "(anonymous namespace)", "Foo"], "bar()"),
    ("ns::f()::$_0::operator()() const", ["ns"], "f()::$_0::operator()() const"),
    ("ns::Foo::run(int)::'lambda'(int)::operator()(int) const", ["ns", "Foo"], "run(int)::'lambda'(int)::operator()(int) const"),
    ("ns::Foo::run()::{lambda(int)#1}::operator()(int) const", ["ns", "Foo"], "run()::{lambda(int)#1}::operator()(int) const"),
    ("ns::$_3::operator()() const", ["ns", "$_3"], "operator()() const"),
    ("ns::{lambda()#1}::operator()() const", ["ns", "{lambda()#1}"], "operator()() const"),
    ("ns::f() (.cold)", ["ns"], "f() (.cold)"),
    ("ns::f()::g()::x", ["ns"], "f()::g()::x"),
    # The prefixes of the demangler put the thing under the class it belongs to
    ("vtable for ns::Foo", ["ns", "Foo"], "vtable for Foo"),
    ("typeinfo for ns::Foo", ["ns", "Foo"], "typeinfo for Foo"),
    ("typeinfo name for eastl::vector<int, A>", ["eastl", "vector<int, A>"], "typeinfo name for vector<int, A>"),
    ("VTT for ns::Foo", ["ns", "Foo"], "VTT for Foo"),
    ("construction vtable for ns::A-in-ns::B", ["ns", "A"], "construction vtable for A-in-ns::B"),
    ("non-virtual thunk to ns::A::f(int)", ["ns", "A"], "non-virtual thunk to f(int)"),
    ("virtual thunk to ns::A::f() const", ["ns", "A"], "virtual thunk to f() const"),
    ("covariant return thunk to ns::A::clone()", ["ns", "A"], "covariant return thunk to clone()"),
    ("guard variable for ns::f()::x", ["ns"], "guard variable for f()::x"),
    ("guard variable for ns::Foo::sInstance", ["ns", "Foo"], "guard variable for sInstance"),
    ("reference temporary #0 for ns::f()::x", ["ns"], "reference temporary #0 for f()::x"),
    ("reference temporary for ns::f()::x", ["ns"], "reference temporary for f()::x"),
    # No namespace: no path (the tree files it by what it is)
    ("memcpy", [], "memcpy"),
    ("foo(int)", [], "foo(int)"),
    ("void foo<int>(int)", [], "foo<int>(int)"),
    ("typeinfo for int", [], "typeinfo for int"),
    ("_ZN2ns1fEv", [], "_ZN2ns1fEv"),
    ("func[12]", [], "func[12]"),
]


@pytest.mark.parametrize("name, path, leaf", SPLIT_ROWS, ids=[row[0][:60] for row in SPLIT_ROWS])
def test_a_demangled_name_splits_into_namespaces_and_a_leaf(name, path, leaf):
    assert wasm_tree.split_name(name) == (path, leaf)


def test_the_table_covers_enough_names():
    assert len(SPLIT_ROWS) >= 40


def test_a_function_that_returns_a_function_pointer_is_found_inside_its_declarator():
    path, leaf = wasm_tree.split_name("void (*ns::f(int))(char)")
    assert (path, leaf) == (["ns"], "f(int))(char)")


def test_an_unclosed_group_does_not_loop_or_raise():
    for name in ("ns::A<int::f()", "ns::f(int", "ns::f{", "ns::'lambda", "ns::operator", "::", "ns::", ""):
        path, leaf = wasm_tree.split_name(name)
        assert isinstance(path, list) and isinstance(leaf, str)


def functions_module(bodies=6, **kwargs):
    return read_module(fx.module(bodies=tuple(b"\x00" * (i + 1) + b"\x0b" for i in range(bodies)), **kwargs))


SIX_NAMES = {
    0: "ns::Foo::run(int)",
    1: "ns::Foo::stop()",
    2: "memcpy",
    3: "__cxx_global_var_init.4",
    4: "func[4]",
    5: "_ZN2ns3barEv",
}


def test_the_leaves_add_up_to_the_file_and_the_functions_are_filed_by_what_they_are():
    data = fx.module(
        imports=("func", "memory"),
        bodies=tuple(b"\x00" * (i + 1) + b"\x0b" for i in range(6)),
        data=(fx.active_segment(b"hello"),),
        customs_after=(fx.custom("producers", b"abc"),),
    )
    module = read_module(data)
    names = {index + 1: name for index, name in SIX_NAMES.items()}
    tree = wasm_tree.build_tree(module, names, "Game.wasm")

    assert tree.name == "Game.wasm"
    assert tree.total == len(data)
    assert sum(child.total for child in tree.children.values()) == len(data)
    assert set(tree.children) == {"type", "import", "function", "code", "data", "producers", "(headers)"}
    code = tree.children["code"]
    assert code.total == sum(body.size for body in module.bodies)
    assert code.count == 6
    assert set(code.children) == {"ns", "(C and runtime)", "(static init)", "(unnamed)", "(not demangled)"}
    assert set(code.children["ns"].children) == {"Foo"}
    run = code.children["ns"].children["Foo"].children["run(int)"]
    assert run.total == module.bodies[0].size and run.count == 1


def test_a_function_without_a_name_is_unnamed_and_the_headers_count_the_code_section_count():
    data = fx.module(bodies=(b"\x00\x0b",))
    module = read_module(data)
    tree = wasm_tree.build_tree(module, {})
    assert list(tree.children["code"].children) == ["(unnamed)"]
    header_bytes = 8 + sum(section.header_size for section in module.sections) + 1
    assert tree.children["(headers)"].total == header_bytes


def test_a_code_count_padded_beyond_its_shortest_form_is_counted_in_the_headers():
    body = b"\x00\x0b"
    data = fx.module(extra_sections=(fx.section(10, b"\x81\x80\x00" + fx.uleb(len(body)) + body),))
    module = read_module(data)
    tree = wasm_tree.build_tree(module, {})
    assert tree.total == len(data)
    assert tree.children["(headers)"].total == 8 + sum(section.header_size for section in module.sections) + 3


def test_two_functions_with_one_name_share_a_leaf():
    module = functions_module(bodies=2)
    tree = wasm_tree.build_tree(module, {0: "ns::f()", 1: "ns::f()"})
    leaf = tree.children["code"].children["ns"].children["f()"]
    assert leaf.count == 2
    assert leaf.total == sum(body.size for body in module.bodies)


def test_a_tree_that_does_not_add_up_to_the_file_is_an_error():
    module = functions_module(bodies=2)
    module.size += 1
    with pytest.raises(WasmError, match="holds"):
        wasm_tree.build_tree(module, {})


def test_bodies_that_do_not_fill_the_code_section_are_an_error():
    module = functions_module(bodies=2)
    module.bodies.pop()
    with pytest.raises(WasmError, match="code section"):
        wasm_tree.build_tree(module, {})


def test_the_json_round_trips_with_children_by_size_then_name():
    module = functions_module(bodies=3)
    tree = wasm_tree.build_tree(module, {0: "ns::b()", 1: "ns::a()", 2: "ns::c()"}, "G.wasm")
    document = json.loads(json.dumps(tree.to_json()))

    assert document["format"] == 1 and document["file"] == "G.wasm" and document["size"] == module.size
    ns = next(c for c in next(c for c in document["root"]["children"] if c["name"] == "code")["children"] if c["name"] == "ns")
    assert [c["name"] for c in ns["children"]] == ["c()", "a()", "b()"]
    assert ns["count"] == 3 and ns["children"][0]["children"] == []

    back = wasm_tree.Node.from_json(document)
    assert back.to_json() == document
    assert back.total == tree.total and back.children["code"].count == 3
    assert back.children["code"].children["ns"].children["a()"].self_bytes == module.bodies[1].size


def test_children_of_one_size_are_sorted_by_name():
    module = read_module(fx.module(bodies=(b"\x00\x0b", b"\x00\x0b", b"\x00\x0b")))
    tree = wasm_tree.build_tree(module, {0: "ns::b()", 1: "ns::c()", 2: "ns::a()"})
    assert [child.name for child in tree.children["code"].children["ns"].sorted_children()] == ["a()", "b()", "c()"]


def test_a_document_of_another_format_is_refused():
    with pytest.raises(WasmError):
        wasm_tree.Node.from_json({"format": 2, "root": {}})
    with pytest.raises(WasmError):
        wasm_tree.Node.from_json({"format": 1})
