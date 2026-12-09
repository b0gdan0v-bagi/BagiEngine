"""One cell against its column: every kind accepted and refused, with the message the designer reads."""

import re

import pytest
from cells import CellError, MapCell, parse_cell, parse_key
from schema_model import Column


def column(kind: str, **fields) -> Column:
    return Column(path=("x",), kind=kind, **fields)


def refusal(col: Column, text: str) -> str:
    with pytest.raises(CellError) as error:
        parse_cell(col, text)
    return str(error.value)


@pytest.mark.parametrize(
    ("kind", "text", "written"),
    [
        ("int8", "-128", "-128"),
        ("int8", "127", "127"),
        ("uint8", "255", "255"),
        ("int16", "-32768", "-32768"),
        ("uint16", "65535", "65535"),
        ("int32", " +5 ", "5"),
        ("int32", "007", "7"),
        ("uint32", "4294967295", "4294967295"),
        ("int64", "-9223372036854775808", "-9223372036854775808"),
        ("uint64", "18446744073709551615", "18446744073709551615"),
    ],
)
def test_an_integer_that_fits_its_width_is_written_as_digits(kind: str, text: str, written: str) -> None:
    assert parse_cell(column(kind), text) == written


@pytest.mark.parametrize(
    ("kind", "text", "message"),
    [
        ("uint8", "256", "256 does not fit uint8, which holds 0 to 255"),
        ("uint8", "-1", "-1 does not fit uint8, which holds 0 to 255"),
        ("int8", "128", "128 does not fit int8, which holds -128 to 127"),
        ("uint64", "18446744073709551616", "18446744073709551616 does not fit uint64, which holds 0 to 18446744073709551615"),
        ("int32", "1.5", "'1.5' is not an integer, expected int32 digits with an optional sign (no decimals, no exponent)"),
        ("int32", "3.0", "'3.0' is not an integer, expected int32 digits with an optional sign (no decimals, no exponent)"),
        ("int32", "1e3", "'1e3' is not an integer, expected int32 digits with an optional sign (no decimals, no exponent)"),
        ("int32", "1_0", "'1_0' is not an integer, expected int32 digits with an optional sign (no decimals, no exponent)"),
        ("int32", "0x10", "'0x10' is not an integer, expected int32 digits with an optional sign (no decimals, no exponent)"),
        ("int32", "1,000", "'1,000' has a thousands separator, write the digits only"),
        ("int32", "1 000", "'1 000' has a thousands separator, write the digits only"),
    ],
)
def test_an_integer_is_digits_that_fit(kind: str, text: str, message: str) -> None:
    assert refusal(column(kind), text) == message


@pytest.mark.parametrize(
    ("text", "written"),
    [("1.5", "1.5"), ("-2", "-2"), ("1e3", "1000"), ("2e-3", "0.002"), (".5", "0.5"), ("3.", "3"), ("0.25", "0.25")],
)
def test_a_float_is_a_finite_number(text: str, written: str) -> None:
    assert parse_cell(column("float"), text) == written


@pytest.mark.parametrize(
    ("text", "message"),
    [
        ("nan", "'nan' is not a number, expected a finite decimal such as 1.5 or 2e-3 (no nan, no inf)"),
        ("inf", "'inf' is not a number, expected a finite decimal such as 1.5 or 2e-3 (no nan, no inf)"),
        ("1.5f", "'1.5f' is not a number, expected a finite decimal such as 1.5 or 2e-3 (no nan, no inf)"),
        ("0,5", "'0,5' has a decimal comma, write it with a point (a sheet in a locale with a decimal point exports so)"),
        ("1e999", "'1e999' is too large for float"),
        ("1e39", "'1e39' is too large for float"),
    ],
)
def test_a_float_refuses_what_the_engine_refuses(text: str, message: str) -> None:
    assert refusal(column("float"), text) == message


def test_a_double_takes_what_overflows_a_float() -> None:
    assert parse_cell(column("double"), "1e39") == "1e+39"


@pytest.mark.parametrize(("text", "written"), [("true", "true"), ("TRUE", "true"), ("False", "false"), ("1", "true"), ("0", "false")])
def test_a_bool_takes_the_spellings_of_a_spreadsheet_and_writes_the_engines(text: str, written: str) -> None:
    assert parse_cell(column("bool"), text) == written


def test_a_bool_refuses_the_rest_and_says_what_it_takes() -> None:
    assert refusal(column("bool"), "yes") == "'yes' is not a bool, expected true, false, 1 or 0"


def test_an_enum_is_one_of_its_names_exactly() -> None:
    role = column("enum", values=("Warrior", "Archer"))
    assert parse_cell(role, "Archer") == "Archer"
    assert refusal(role, "archer") == "'archer' is not a value of the enum, expected one of: Warrior, Archer"


def test_a_string_is_trimmed_and_otherwise_kept() -> None:
    assert parse_cell(column("string"), '  a "b" <c> & d;e  ') == 'a "b" <c> & d;e'


def test_a_string_with_a_control_character_xml_cannot_hold_is_refused() -> None:
    assert refusal(column("string"), "a\x01b") == "the text holds the control character U+0001, which XML cannot hold"


def test_range_edges_are_inclusive_and_the_message_gives_the_range() -> None:
    hp = column("int32", range=(1.0, 200.0))
    assert parse_cell(hp, "1") == "1" and parse_cell(hp, "200") == "200"
    assert refusal(hp, "300") == "300 is above the range [1, 200]"
    assert refusal(hp, "0") == "0 is below the range [1, 200]"
    crit = column("float", range=(0.0, 1.0))
    assert parse_cell(crit, "1") == "1"
    assert refusal(crit, "1.5") == "1.5 is above the range [0, 1]"
    assert refusal(crit, "-0.25") == "-0.25 is below the range [0, 1]"


def test_an_empty_cell_of_a_required_column_is_an_error() -> None:
    assert refusal(column("string", required=True), "  ") == "a value is required"


def test_an_empty_cell_of_any_other_column_is_no_value() -> None:
    assert parse_cell(column("string"), "") is None
    assert parse_cell(column("string", optional=True), " ") is None
    assert parse_cell(column("int32", list_of=True), "") is None


def test_a_list_cell_is_split_on_semicolons_and_each_item_is_trimmed() -> None:
    assert parse_cell(column("string", list_of=True), "a; b ;c") == ["a", "b", "c"]
    assert parse_cell(column("int32", list_of=True), "7") == ["7"]


def test_a_list_item_is_checked_and_named_by_its_position() -> None:
    drops = column("int32", list_of=True, range=(0.0, 99.0))
    assert parse_cell(drops, "0;99") == ["0", "99"]
    assert refusal(drops, "1;100;2") == "item 2: 100 is above the range [0, 99]"
    assert refusal(drops, "1;x") == "item 2: 'x' is not an integer, expected int32 digits with an optional sign (no decimals, no exponent)"


@pytest.mark.parametrize("text", ["a;;b", "a;", ";a"])
def test_an_empty_list_item_is_an_error(text: str) -> None:
    assert "is empty" in refusal(column("string", list_of=True), text)


def test_an_unsupported_column_gives_its_reason() -> None:
    assert refusal(Column(("m",), "map", unsupported="kind map is not supported by the import"), "1") == "kind map is not supported by the import"


def map_column(key_kind: str = "string", kind: str = "int32", **fields) -> Column:
    return Column(path=("caps",), kind=kind, map_of=True, key_kind=key_kind, **fields)


def test_a_map_cell_keeps_its_entries_in_the_order_of_the_cell_and_trims_both_sides() -> None:
    assert parse_cell(map_column(), "width = 640; height=480") == MapCell((("width", "640"), ("height", "480")))


@pytest.mark.parametrize(
    ("column", "text", "entries"),
    [
        (map_column("string"), "a=1", (("a", "1"),)),
        (map_column("int32"), "-3=1;07=2", (("-3", "1"), ("7", "2"))),
        (map_column("uint8"), "255=1", (("255", "1"),)),
        (map_column("enum", key_values=("Warrior", "Mage")), "Mage=1;Warrior=2", (("Mage", "1"), ("Warrior", "2"))),
        (map_column("bool"), "TRUE=1;0=2", (("true", "1"), ("false", "2"))),
    ],
)
def test_a_map_key_is_checked_as_its_kind_and_written_as_the_engine_reads_it(column: Column, text: str, entries: tuple) -> None:
    assert parse_cell(column, text) == MapCell(entries)


def test_a_map_value_is_a_scalar_of_the_column_and_may_hold_an_equals_sign() -> None:
    assert parse_cell(map_column(kind="string"), "a=b=c;d= x ") == MapCell((("a", "b=c"), ("d", "x")))
    assert parse_cell(map_column(kind="float"), "a=2e-3") == MapCell((("a", "0.002"),))


@pytest.mark.parametrize(
    ("column", "text", "message"),
    [
        (map_column(), "a=1;b", "item 2: 'b' needs key=value"),
        (map_column(), "=1", "item 1: the key is empty, write key=value"),
        (map_column(), "a=", "item 1: the value of 'a' is empty, write key=value"),
        (map_column(), "a=1;;b=2", "item 2 is empty (items are separated by ';', no empty item and no trailing ';')"),
        (map_column(), "a=1;", "item 2 is empty (items are separated by ';', no empty item and no trailing ';')"),
        (map_column("int32"), "a=1", "item 1: key: 'a' is not an integer, expected int32 digits with an optional sign (no decimals, no exponent)"),
        (map_column("uint8"), "256=1", "item 1: key: 256 does not fit uint8, which holds 0 to 255"),
        (map_column("bool"), "yes=1", "item 1: key: 'yes' is not a bool, expected true, false, 1 or 0"),
        (map_column("enum", key_values=("Warrior", "Mage")), "Mage=1;Rogue=2", "item 2: key: 'Rogue' is not a value of the enum, expected one of: Warrior, Mage"),
        (map_column(), "a=x", "item 1: value: 'x' is not an integer, expected int32 digits with an optional sign (no decimals, no exponent)"),
        (map_column(range=(0.0, 100.0)), "a=1;b=101", "item 2: value: 101 is above the range [0, 100]"),
        (map_column(range=(0.0, 100.0)), "a=-1", "item 1: value: -1 is below the range [0, 100]"),
        (map_column(), "a=1;b=2;a=3", "item 3: duplicate key 'a', first at item 1"),
        (map_column("int32"), "1=1;01=2", "item 2: duplicate key '1', first at item 1"),
        (map_column("bool"), "true=1;1=2", "item 2: duplicate key 'true', first at item 1"),
    ],
)
def test_a_map_cell_error_names_the_item_and_what_was_expected(column: Column, text: str, message: str) -> None:
    assert refusal(column, text) == message


def test_an_empty_map_cell_is_no_value_unless_required() -> None:
    assert parse_cell(map_column(), " ") is None
    assert refusal(map_column(required=True), "") == "a value is required"


KEY_CASES = [
    ("string", (), "knight", True),
    ("string", (), "  padded  ", True),
    ("bool", (), "TRUE", True),
    ("bool", (), "yes", False),
    ("int32", (), "012", True),
    ("int32", (), "-5", True),
    ("int32", (), "x", False),
    ("int32", (), "3.0", False),
    ("int32", (), "1,000", False),
    ("uint8", (), "256", False),
    ("uint8", (), "-1", False),
    ("enum", ("Low", "High"), "High", True),
    ("enum", ("Low", "High"), "high", False),
    ("enum", ("Low", "High"), "Mid", False),
]


@pytest.mark.parametrize(("kind", "values", "text", "accepted"), KEY_CASES)
def test_a_map_cell_and_a_key_column_accept_and_refuse_the_same_keys(kind: str, values: tuple[str, ...], text: str, accepted: bool) -> None:
    map_cell = column("int32", map_of=True, key_kind=kind, key_values=values)
    key_column = Column(path=("tier",), kind=kind, values=values, required=True)
    if not accepted:
        in_key_column = refusal(key_column, text)
        assert in_key_column in refusal(map_cell, f"{text}=1")
        with pytest.raises(CellError, match=re.escape(in_key_column)):
            parse_key(kind, values, text.strip())
        return
    written = parse_cell(key_column, text)
    assert written == parse_key(kind, values, text.strip())
    assert parse_cell(map_cell, f"{text}=1") == MapCell(((written, "1"),))
