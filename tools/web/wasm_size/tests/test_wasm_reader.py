"""wasm_reader.py: section ranges, function indices, data segments and the name section of modules built byte by byte."""

import pytest
import wasm_fixtures as fx

import wasm_reader
from wasm_reader import WasmError, read_module


def section_named(wasm_module, name):
    return next(s for s in wasm_module.sections if s.name == name)


def test_a_file_of_only_the_header_is_an_empty_module():
    parsed = read_module(fx.HEADER)
    assert (parsed.size, parsed.version, parsed.sections) == (8, 1, [])
    assert (parsed.function_imports, parsed.bodies, parsed.data_segments, parsed.data_bytes, parsed.function_names) == (0, [], 0, 0, {})


def test_sections_come_in_file_order_with_their_ranges():
    parsed = read_module(fx.module(bodies=(fx.EMPTY_BODY,), data=(fx.active_segment(b"abc"),)))
    assert [s.name for s in parsed.sections] == ["type", "function", "code", "data"]
    offset = 8
    for found in parsed.sections:
        assert found.offset == offset
        assert found.header_size == 2
        offset += found.size
    assert offset == parsed.size
    assert section_named(parsed, "type").payload_size == 4


def test_a_payload_of_128_bytes_has_a_three_byte_header():
    parsed = read_module(fx.module(customs_after=(fx.custom("blob", bytes(123)),)))
    blob = section_named(parsed, "blob")
    assert (blob.id, blob.payload_size, blob.header_size) == (0, 128, 3)
    assert blob.payload_offset == blob.offset + 3


def test_imported_functions_shift_the_index_of_every_body():
    bodies = (b"\x00\x0b", b"\x00\x01\x0b", b"\x00\x0b\x0b")
    parsed = read_module(fx.module(imports=("memory", "func", "table", "func", "global", "tag", "func"), bodies=bodies))
    assert parsed.function_imports == 3
    assert [b.index for b in parsed.bodies] == [3, 4, 5]


def test_a_module_without_imports_starts_its_bodies_at_zero():
    assert [b.index for b in read_module(fx.module(bodies=(fx.EMPTY_BODY,) * 2)).bodies] == [0, 1]


def test_bodies_are_back_to_back_and_their_sizes_include_their_own_size_leb():
    bodies = (b"\x00\x0b", bytes(200), bytes(3))
    raw = fx.module(bodies=bodies)
    parsed = read_module(raw)
    code = section_named(parsed, "code")
    assert [b.size for b in parsed.bodies] == [3, 202, 4]
    assert parsed.bodies[0].offset == code.payload_offset + 1
    for before, after in zip(parsed.bodies, parsed.bodies[1:]):
        assert before.offset + before.size == after.offset
    assert sum(b.size for b in parsed.bodies) == code.payload_size - 1
    assert raw[parsed.bodies[1].offset : parsed.bodies[1].offset + 2] == fx.uleb(200)


def test_a_count_of_300_bodies_takes_a_two_byte_count_leb():
    parsed = read_module(fx.module(bodies=(fx.EMPTY_BODY,) * 300))
    code = section_named(parsed, "code")
    assert len(parsed.bodies) == 300
    assert sum(b.size for b in parsed.bodies) == code.payload_size - 2


def test_a_module_without_a_code_section_has_no_bodies():
    assert read_module(fx.module(imports=("func",))).bodies == []


def test_data_segments_are_counted_with_their_contents_only():
    segments = (fx.active_segment(b"hello"), fx.passive_segment(b"xy"), fx.active_segment(b"", 1000))
    parsed = read_module(fx.module(data=segments))
    assert (parsed.data_segments, parsed.data_bytes) == (3, 7)


def test_an_init_expression_is_parsed_not_scanned_for_its_end_byte():
    # i32.const 11 is `41 0b`, and the end byte `0b` follows: the first 0x0b is no end
    parsed = read_module(fx.module(data=(fx.active_segment(b"abcd", 11),)))
    assert (parsed.data_segments, parsed.data_bytes) == (1, 4)


def test_a_data_segment_of_a_memory_that_is_named_and_a_global_offset():
    named = fx.uleb(2) + fx.uleb(1) + b"\x23" + fx.uleb(5) + b"\x0b" + fx.uleb(2) + b"ab"
    assert read_module(fx.module(data=(named,))).data_bytes == 2


def test_a_module_without_a_data_section_has_none():
    parsed = read_module(fx.module(bodies=(fx.EMPTY_BODY,)))
    assert (parsed.data_segments, parsed.data_bytes) == (0, 0)


def test_function_names_come_from_subsection_one_only():
    names = {0: "main", 7: "_ZN4eastl6vectorIiE9push_backEv", 9: "naïve"}
    others = ((0, fx.name_bytes("module")), (2, fx.uleb(1) + fx.uleb(0) + fx.uleb(1) + fx.uleb(0) + fx.name_bytes("x")))
    parsed = read_module(fx.module(bodies=(fx.EMPTY_BODY,), customs_after=(fx.name_section(names, others),)))
    assert parsed.function_names == names


def test_there_are_no_names_without_a_name_section():
    assert read_module(fx.module(customs_after=(fx.custom("producers", b"\x00"),))).function_names == {}


def test_custom_sections_before_and_after_the_code_section_do_not_move_indices():
    names = fx.name_section({1: "g"})
    parsed = read_module(
        fx.module(imports=("func",), bodies=(fx.EMPTY_BODY,), customs_before=(names, fx.custom("a")), customs_after=(fx.custom("b"),))
    )
    assert [s.name for s in parsed.sections] == ["name", "a", "type", "import", "function", "code", "b"]
    assert [b.index for b in parsed.bodies] == [1]
    assert parsed.function_names == {1: "g"}


def test_an_unknown_section_id_is_kept_with_a_name_of_its_own():
    parsed = read_module(fx.module(extra_sections=(fx.section(99, b"\x01\x02"),)))
    unknown = parsed.sections[1]
    assert (unknown.id, unknown.custom_name, unknown.name, unknown.payload_size) == (99, None, "section 99", 2)


def test_a_custom_section_is_named_by_its_own_name():
    assert section_named(read_module(fx.module(customs_after=(fx.custom("llvm.func_attr", b"zz"),))), "llvm.func_attr").id == 0


def test_a_function_name_may_not_be_valid_utf8():
    raw = fx.module(customs_after=(fx.custom("name", b"\x01" + fx.uleb(5) + fx.uleb(1) + fx.uleb(0) + fx.uleb(2) + b"\xff\xfe"),))
    assert read_module(raw).function_names == {0: "��"}


BAD_FILES = {
    "empty": b"",
    "short": fx.HEADER[:7],
    "bad magic": b"\x00ASM\x01\x00\x00\x00",
    "version 2": b"\x00asm\x02\x00\x00\x00",
    "no size after the id": fx.HEADER + b"\x01",
    "section past the end": fx.HEADER + b"\x01\x05\x00",
    "size leb past the end": fx.HEADER + b"\x01\x80",
    "size leb of six bytes": fx.HEADER + b"\x01" + b"\x80" * 5 + b"\x01",
    "size leb of an endless run": fx.HEADER + b"\x01" + b"\xff" * 64,
    "size over 32 bits": fx.HEADER + b"\x01\xff\xff\xff\xff\x1f",
    "custom name past its section": fx.HEADER + b"\x00\x02\x09a",
    "a byte after the last section": fx.module(bodies=(fx.EMPTY_BODY,)) + b"\x00",
    "body past the code section": fx.HEADER + fx.section(10, fx.uleb(1) + fx.uleb(9) + b"\x00"),
    "count past the code section": fx.HEADER + fx.section(10, fx.uleb(3) + fx.uleb(1) + b"\x0b"),
    "bytes after the last body": fx.HEADER + fx.section(10, fx.uleb(1) + fx.uleb(1) + b"\x0b" + b"\x00"),
    "two code sections": fx.module(bodies=(fx.EMPTY_BODY,)) + fx.section(10, fx.uleb(0)),
    "two name sections": fx.name_section({}) + fx.name_section({}),
    "unknown import kind": fx.HEADER + fx.section(2, fx.uleb(1) + fx.name_bytes("a") + fx.name_bytes("b") + b"\x09"),
    "import past its section": fx.HEADER + fx.section(2, fx.uleb(1) + fx.name_bytes("a")),
    "data segment past its section": fx.HEADER + fx.section(11, fx.uleb(1) + fx.uleb(1) + fx.uleb(50)),
    "unknown data flag": fx.HEADER + fx.section(11, fx.uleb(1) + fx.uleb(7)),
    "unknown opcode in an expression": fx.HEADER + fx.section(11, fx.uleb(1) + fx.uleb(0) + b"\xfe"),
    "name subsection past the section": fx.HEADER + fx.custom("name", b"\x01\x40"),
    "name past its subsection": fx.HEADER + fx.custom("name", b"\x01" + fx.uleb(3) + fx.uleb(1) + fx.uleb(0) + fx.uleb(9)),
}


@pytest.mark.parametrize("raw", BAD_FILES.values(), ids=BAD_FILES.keys())
def test_a_malformed_file_raises_a_wasm_error_naming_an_offset(raw):
    with pytest.raises(WasmError, match="offset"):
        read_module(raw)


def valid_file():
    return fx.module(
        imports=("func", "memory"),
        bodies=(fx.EMPTY_BODY, bytes(150)),
        data=(fx.active_segment(b"abc", 11), fx.passive_segment(b"z")),
        customs_after=(fx.name_section({0: "a", 1: "b", 2: "c"}),),
    )


def test_a_truncated_file_is_a_module_or_a_wasm_error_never_another_exception():
    raw = valid_file()
    for length in range(len(raw)):
        try:
            read_module(raw[:length])
        except WasmError:
            pass


def test_a_damaged_byte_is_a_module_or_a_wasm_error_never_another_exception():
    raw = valid_file()
    for position in range(len(raw)):
        for value in (0x00, 0x7F, 0x80, 0xFF):
            damaged = raw[:position] + bytes([value]) + raw[position + 1 :]
            try:
                read_module(damaged)
            except WasmError:
                pass


def test_the_sections_of_a_valid_file_add_up_to_its_length():
    parsed = read_module(valid_file())
    assert 8 + sum(s.size for s in parsed.sections) == parsed.size


def test_the_module_reads_a_memoryview_like_bytes():
    raw = valid_file()
    assert read_module(memoryview(raw)).bodies == read_module(raw).bodies


def test_the_reader_names_its_error_type_once():
    assert wasm_reader.WasmError is WasmError
