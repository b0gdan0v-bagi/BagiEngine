"""What the parser makes of BE_EVENT_FIELD members: the right EventFieldData, or a warning and no member."""


def events_of(parse, body, head="struct Foo {\n    BE_CLASS(Foo)\n"):
    classes, warnings = parse(head + body + "\n};\n")
    assert len(classes) == 1
    return classes[0], warnings


def test_one_member(parse):
    cls, warnings = events_of(parse, "    BE_EVENT_FIELD ObjectEvent<Ping> _clicked;")
    assert warnings == []
    assert [(e.name, e.type_name, e.line) for e in cls.event_fields] == [("_clicked", "ObjectEvent<Ping>", 3)]


def test_the_member_is_no_serialized_field(parse):
    cls, _ = events_of(parse, "    BE_EVENT_FIELD ObjectEvent<Ping> _clicked;\n    BE_REFLECT_FIELD int _x = 0;")
    assert [f.name for f in cls.fields] == ["_x"]
    assert [e.name for e in cls.event_fields] == ["_clicked"]


def test_several_members_keep_their_declaration_order(parse):
    cls, warnings = events_of(parse, """
    BE_EVENT_FIELD ObjectEvent<B> _second;
    BE_REFLECT_FIELD int _x = 0;
    BE_EVENT_FIELD ObjectEvent<A> _first;
    BE_FUNCTION void Go();""")
    assert warnings == []
    assert [e.name for e in cls.event_fields] == ["_second", "_first"]
    assert [m.name for m in cls.methods] == ["Go"]


def test_a_private_member_is_read_as_a_public_one(parse):
    cls, warnings = events_of(parse, "private:\n    BE_EVENT_FIELD ObjectEvent<Ping> _done;")
    assert warnings == []
    assert [e.name for e in cls.event_fields] == ["_done"]


def test_a_name_without_an_underscore_is_kept_as_written(parse):
    cls, _ = events_of(parse, "    BE_EVENT_FIELD ObjectEvent<Ping> clicked;")
    assert [e.name for e in cls.event_fields] == ["clicked"]


def test_a_qualified_type_with_a_qualified_argument(parse):
    cls, warnings = events_of(parse, "    BE_EVENT_FIELD BECore::ObjectEvent<A::B> _opened;")
    assert warnings == []
    assert [(e.name, e.type_name) for e in cls.event_fields] == [("_opened", "BECore::ObjectEvent<A::B>")]


def test_the_type_is_not_checked(parse):
    cls, warnings = events_of(parse, "    BE_EVENT_FIELD Clicked _clicked;")
    assert warnings == []
    assert [(e.name, e.type_name) for e in cls.event_fields] == [("_clicked", "Clicked")]


def test_a_member_with_an_initializer(parse):
    cls, warnings = events_of(parse, "    BE_EVENT_FIELD ObjectEvent<Ping> _clicked{};")
    assert warnings == []
    assert [e.name for e in cls.event_fields] == ["_clicked"]


def test_a_class_without_members_has_none(parse):
    cls, _ = events_of(parse, "    BE_REFLECT_FIELD int _x = 0;")
    assert cls.event_fields == []


def test_an_event_member_may_sit_in_a_derived_class(parse):
    classes, warnings = parse("""
        struct Base {
            BE_CLASS(Base)
            BE_EVENT_FIELD ObjectEvent<A> _a;
        };
        struct Derived : Base {
            BE_CLASS(Derived)
            BE_EVENT_FIELD ObjectEvent<B> _b;
        };
    """)
    assert warnings == []
    assert [[e.name for e in c.event_fields] for c in classes] == [["_a"], ["_b"]]
