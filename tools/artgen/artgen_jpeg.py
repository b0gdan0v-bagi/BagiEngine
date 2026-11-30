"""
A JPEG decoder without PIL (tools/artgen/gemini/CLAUDE.md, "JPEG"): `decode` turns the bytes of an 8-bit Huffman JPEG
(sequential or progressive, grey or YCbCr) into RGB pixels. The inverse transform, the chroma upsampling and the colour
conversion are libjpeg's integer ones, so the pixels are those of `djpeg`. The input is untrusted: anything else, and any
damage that can be seen, raises JpegError. Standard library only.
"""

import array
import re
import struct
from operator import mul
from typing import NamedTuple

from artgen_alpha import MAX_PIXELS

BLOCK_SIDE = 8
BLOCK = BLOCK_SIDE * BLOCK_SIDE
# Valid encoders write about ten scans; the bound keeps a hostile file from walking every block without end.
MAX_SCANS = 64
MAX_SAMPLING = 2
TABLE_SLOTS = 4
LOOKAHEAD = 16  # the longest Huffman code
REFILL_BYTES = 6
REFILL_BITS = REFILL_BYTES * 8
LOW_BITS = 32  # a code and the value behind it never take more, so one check covers both reads
# Zeros behind a restart interval, more than any block can consume, so the overrun check can wait for the end of a block.
PADDING = bytes(512)
# The widest values of 8-bit samples: a DC difference and an AC coefficient in bits, and the DC coefficient itself.
MAX_DC_BITS = 11
MAX_AC_BITS = 10
DC_LIMIT = 2048
# Successive approximation: the low bit a scan may start at, and what keeps a shifted value inside 16 bits.
MAX_LOW_BIT = 13
MAX_SHIFTED_BITS = 14

ZIGZAG = (
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
)

SOI = 0xD8
EOI = 0xD9
SOS = 0xDA
DQT = 0xDB
DRI = 0xDD
DHT = 0xC4
APP0 = 0xE0
APP14 = 0xEE
RESTARTS = range(0xD0, 0xD8)
SEQUENTIAL_FRAMES = (0xC0, 0xC1)
PROGRESSIVE_FRAME = 0xC2
# APPn, the reserved JPG markers and comments: skipped, but for what APP0 and APP14 say about the colour space.
SKIPPED = frozenset(range(0xE0, 0xFF)) | {0xC8}
REFUSED = {
    0xC3: "lossless",
    0xC5: "hierarchical",
    0xC6: "hierarchical",
    0xC7: "hierarchical",
    0xC9: "arithmetic coding",
    0xCA: "arithmetic coding",
    0xCB: "arithmetic coding",
    0xCC: "arithmetic coding",
    0xCD: "arithmetic coding",
    0xCE: "arithmetic coding",
    0xCF: "arithmetic coding",
    0xDC: "DNL (height after the scan)",
    0xDE: "hierarchical",
    0xDF: "hierarchical",
}
# A marker in entropy data: 0xFF (fill bytes allowed before it) and a code that is not the stuffed zero. A match starts
# only at the head of a run of 0xFF: tried from every byte of it, a long run would cost its length squared.
MARKER = re.compile(rb"(?<!\xff)\xff+[^\x00\xff]")
FILL = re.compile(rb"\xff+")

# libjpeg's YCbCr to RGB in 16-bit fixed point, by the chroma byte.
SCALE = 16
HALF = 1 << (SCALE - 1)
CENTRE = 128
RED_BY_CR = tuple((91881 * (c - CENTRE) + HALF) >> SCALE for c in range(256))
BLUE_BY_CB = tuple((116130 * (c - CENTRE) + HALF) >> SCALE for c in range(256))
GREEN_BY_CR = tuple(-46802 * (c - CENTRE) for c in range(256))
GREEN_BY_CB = tuple(-22554 * (c - CENTRE) + HALF for c in range(256))
CLAMP_BELOW = 256  # more than any chroma term moves a luma byte under 0 or over 255
CLAMP = bytes(min(255, max(0, value)) for value in range(-CLAMP_BELOW, 256 + CLAMP_BELOW))


class JpegError(Exception):
    """A JPEG that cannot be decoded; the message says why."""


class Picture(NamedTuple):
    width: int
    height: int
    pixels: bytes  # width * height RGB triples, row by row


class _Component:
    def __init__(self, identifier, across, down, quant_slot):
        self.identifier = identifier
        self.across, self.down, self.quant_slot = across, down, quant_slot
        self.width = self.height = 0  # in its own samples
        self.blocks_wide = self.blocks_high = 0  # of the whole MCUs, so at least what the samples need
        self.coefficients = None  # array of BLOCK values per block, natural order, made at the first scan
        self.quant = None  # the table as it was at the component's first scan
        self.bits = [None] * BLOCK  # progressive: per coefficient the low bit it is known down to, None before its first scan


class _Frame(NamedTuple):
    width: int
    height: int
    progressive: bool
    components: list
    mcus_wide: int
    mcus_high: int


def _ceil_div(value, by):
    return -(-value // by)


def _frame_of(body, progressive):
    if len(body) < 6:
        raise JpegError("the JPEG frame header is too short")
    precision, height, width, count = struct.unpack_from("!BHHB", body)
    if precision != BLOCK_SIDE:
        raise JpegError(f"a JPEG of {precision}-bit samples is not supported")
    if count == 4:
        raise JpegError("a CMYK JPEG (four components) is not supported")
    if count not in (1, 3):
        raise JpegError(f"a JPEG of {count} components is not supported")
    if len(body) != 6 + 3 * count:
        raise JpegError("the JPEG frame header has the wrong size")
    if height == 0:
        raise JpegError("a DNL (height after the scan) JPEG is not supported")
    if width == 0 or width * height > MAX_PIXELS:
        raise JpegError(f"the JPEG size {width}x{height} is not supported")
    components = []
    for index in range(count):
        identifier, sampling, quant_slot = body[6 + 3 * index:9 + 3 * index]
        across, down = sampling >> 4, sampling & 15
        if not (1 <= across <= MAX_SAMPLING and 1 <= down <= MAX_SAMPLING):
            raise JpegError(f"the JPEG sampling factors {across}x{down} are not supported (up to 2x2)")
        if quant_slot >= TABLE_SLOTS:
            raise JpegError("the JPEG names a quantization table that cannot exist")
        if any(component.identifier == identifier for component in components):
            raise JpegError("two JPEG components have one identifier")
        components.append(_Component(identifier, across, down, quant_slot))
    widest = max(component.across for component in components)
    tallest = max(component.down for component in components)
    mcus_wide = _ceil_div(width, BLOCK_SIDE * widest)
    mcus_high = _ceil_div(height, BLOCK_SIDE * tallest)
    for component in components:
        component.width = _ceil_div(width * component.across, widest)
        component.height = _ceil_div(height * component.down, tallest)
        component.blocks_wide = mcus_wide * component.across
        component.blocks_high = mcus_high * component.down
    return _Frame(width, height, progressive, components, mcus_wide, mcus_high)


def _huffman_table(counts, symbols):
    """The code of the next LOOKAHEAD bits at once: `(length << 8) | symbol`, 0 where no code starts like that."""
    table = [0] * (1 << LOOKAHEAD)
    code = 0
    index = 0
    for length, count in enumerate(counts, start=1):
        span = 1 << (LOOKAHEAD - length)
        for _ in range(count):
            if code >= 1 << length:
                raise JpegError("a JPEG Huffman table has more codes than its lengths hold")
            table[code * span:(code + 1) * span] = [(length << 8) | symbols[index]] * span
            code += 1
            index += 1
        code <<= 1
    return table


# The five entropy decoders. Each reads one restart interval over `blocks`, (component coefficients, offset of the block,
# DC table, AC table, predictor slot) in coding order. The bit reader is inlined: a call per symbol would double the time.
# `bits` holds the unread bits in its low `left` bits.

def _truncated():
    return JpegError("the JPEG image data is truncated")


def _bad_code():
    return JpegError("the JPEG image data holds a code its Huffman table does not have")


def _sequential(data, blocks):
    limit = len(data) * 8
    data += PADDING
    from_bytes = int.from_bytes
    zigzag = ZIGZAG
    bits = left = position = 0
    predictors = [0] * TABLE_SLOTS
    for coefficients, offset, dc_table, ac_table, slot in blocks:
        if left < LOW_BITS:
            bits = ((bits & ((1 << left) - 1)) << REFILL_BITS) | from_bytes(data[position:position + REFILL_BYTES], "big")
            position += REFILL_BYTES
            left += REFILL_BITS
        entry = dc_table[(bits >> (left - LOOKAHEAD)) & 0xFFFF]
        if not entry:
            raise _bad_code()
        left -= entry >> 8
        size = entry & 0xFF
        if size:
            if size > MAX_DC_BITS:
                raise JpegError("a JPEG DC difference is too wide")
            left -= size
            value = (bits >> left) & ((1 << size) - 1)
            if not value >> (size - 1):
                value -= (1 << size) - 1
            predictors[slot] += value
            if not -DC_LIMIT <= predictors[slot] < DC_LIMIT:
                raise JpegError("a JPEG DC coefficient is out of range")
        coefficients[offset] = predictors[slot]
        k = 1
        while k < BLOCK:
            if left < LOW_BITS:
                bits = ((bits & ((1 << left) - 1)) << REFILL_BITS) | from_bytes(data[position:position + REFILL_BYTES], "big")
                position += REFILL_BYTES
                left += REFILL_BITS
            entry = ac_table[(bits >> (left - LOOKAHEAD)) & 0xFFFF]
            if not entry:
                raise _bad_code()
            left -= entry >> 8
            size = entry & 15
            run = (entry >> 4) & 15
            if size:
                k += run
                if k >= BLOCK or size > MAX_AC_BITS:
                    raise JpegError("a JPEG AC coefficient is out of range")
                left -= size
                value = (bits >> left) & ((1 << size) - 1)
                if not value >> (size - 1):
                    value -= (1 << size) - 1
                coefficients[offset + zigzag[k]] = value
                k += 1
            elif run == 15:
                k += 16
            else:
                break
        if position * 8 - left > limit:
            raise _truncated()


def _dc_first(data, blocks, low):
    limit = len(data) * 8
    data += PADDING
    from_bytes = int.from_bytes
    bits = left = position = 0
    predictors = [0] * TABLE_SLOTS
    for coefficients, offset, dc_table, _, slot in blocks:
        if left < LOW_BITS:
            bits = ((bits & ((1 << left) - 1)) << REFILL_BITS) | from_bytes(data[position:position + REFILL_BYTES], "big")
            position += REFILL_BYTES
            left += REFILL_BITS
        entry = dc_table[(bits >> (left - LOOKAHEAD)) & 0xFFFF]
        if not entry:
            raise _bad_code()
        left -= entry >> 8
        size = entry & 0xFF
        if size:
            if size > MAX_DC_BITS:
                raise JpegError("a JPEG DC difference is too wide")
            left -= size
            value = (bits >> left) & ((1 << size) - 1)
            if not value >> (size - 1):
                value -= (1 << size) - 1
            predictors[slot] += value
        shifted = predictors[slot] << low
        if not -DC_LIMIT <= shifted < DC_LIMIT:
            raise JpegError("a JPEG DC coefficient is out of range")
        coefficients[offset] = shifted
        if position * 8 - left > limit:
            raise _truncated()


def _dc_refine(data, blocks, low):
    limit = len(data) * 8
    data += PADDING
    bit = 1 << low
    for position, (coefficients, offset, _, _, _) in enumerate(blocks):
        if position >= limit:
            raise _truncated()
        if data[position >> 3] & (0x80 >> (position & 7)):
            coefficients[offset] |= bit


def _ac_first(data, blocks, first, last, low):
    limit = len(data) * 8
    data += PADDING
    from_bytes = int.from_bytes
    zigzag = ZIGZAG
    bits = left = position = 0
    ended = 0  # blocks still to skip: their band is zero
    for coefficients, offset, _, ac_table, _ in blocks:
        if ended:
            ended -= 1
            continue
        k = first
        while k <= last:
            if left < LOW_BITS:
                bits = ((bits & ((1 << left) - 1)) << REFILL_BITS) | from_bytes(data[position:position + REFILL_BYTES], "big")
                position += REFILL_BYTES
                left += REFILL_BITS
            entry = ac_table[(bits >> (left - LOOKAHEAD)) & 0xFFFF]
            if not entry:
                raise _bad_code()
            left -= entry >> 8
            size = entry & 15
            run = (entry >> 4) & 15
            if size:
                k += run
                if k > last or size > MAX_AC_BITS or size + low > MAX_SHIFTED_BITS:
                    raise JpegError("a JPEG AC coefficient is out of range")
                left -= size
                value = (bits >> left) & ((1 << size) - 1)
                if not value >> (size - 1):
                    value -= (1 << size) - 1
                coefficients[offset + zigzag[k]] = value << low
                k += 1
            elif run == 15:
                k += 16
            else:
                left -= run
                ended = (1 << run) - 1 + ((bits >> left) & ((1 << run) - 1))
                break
        if position * 8 - left > limit:
            raise _truncated()


def _ac_refine(data, blocks, first, last, low):
    limit = len(data) * 8
    data += PADDING
    from_bytes = int.from_bytes
    zigzag = ZIGZAG
    plus = 1 << low
    bits = left = position = 0
    ended = 0  # blocks, this one included, that get no new coefficient: only their known ones are refined
    for coefficients, offset, _, ac_table, _ in blocks:
        k = first
        if not ended:
            while k <= last:
                if left < LOW_BITS:
                    bits = (((bits & ((1 << left) - 1)) << REFILL_BITS)
                            | from_bytes(data[position:position + REFILL_BYTES], "big"))
                    position += REFILL_BYTES
                    left += REFILL_BITS
                entry = ac_table[(bits >> (left - LOOKAHEAD)) & 0xFFFF]
                if not entry:
                    raise _bad_code()
                left -= entry >> 8
                size = entry & 15
                run = (entry >> 4) & 15
                new = 0
                if size:
                    if size != 1:
                        raise JpegError("a JPEG refinement scan adds a coefficient wider than one bit")
                    left -= 1
                    new = plus if (bits >> left) & 1 else -plus
                elif run != 15:
                    left -= run
                    ended = (1 << run) + ((bits >> left) & ((1 << run) - 1))
                    break
                # Past `run` coefficients that are still zero; each known one on the way takes a correction bit.
                while k <= last:
                    index = offset + zigzag[k]
                    value = coefficients[index]
                    if value:
                        if not left:
                            bits = from_bytes(data[position:position + REFILL_BYTES], "big")
                            position += REFILL_BYTES
                            left = REFILL_BITS
                        left -= 1
                        if (bits >> left) & 1 and not value & plus:
                            coefficients[index] = value + plus if value > 0 else value - plus
                    else:
                        if not run:
                            break
                        run -= 1
                    k += 1
                if new:
                    if k > last:
                        raise JpegError("a JPEG refinement scan adds a coefficient outside its band")
                    coefficients[offset + zigzag[k]] = new
                k += 1
        if ended:
            if any(coefficients[offset + 1:offset + BLOCK]):
                while k <= last:
                    index = offset + zigzag[k]
                    value = coefficients[index]
                    if value:
                        if not left:
                            bits = from_bytes(data[position:position + REFILL_BYTES], "big")
                            position += REFILL_BYTES
                            left = REFILL_BITS
                        left -= 1
                        if (bits >> left) & 1 and not value & plus:
                            coefficients[index] = value + plus if value > 0 else value - plus
                    k += 1
            ended -= 1
        if position * 8 - left > limit:
            raise _truncated()


def _blocks(frame, scan, units):
    """The blocks of the MCUs `units` of a scan of (component, DC table, AC table), in coding order."""
    if len(scan) == 1:
        # A scan of one component walks the blocks its samples need, row by row: an MCU is one block.
        component, dc_table, ac_table = scan[0]
        wide = _ceil_div(component.width, BLOCK_SIDE)
        for unit in units:
            row, column = divmod(unit, wide)
            yield component.coefficients, (row * component.blocks_wide + column) * BLOCK, dc_table, ac_table, 0
        return
    for unit in units:
        row, column = divmod(unit, frame.mcus_wide)
        for slot, (component, dc_table, ac_table) in enumerate(scan):
            for y in range(row * component.down, (row + 1) * component.down):
                start = (y * component.blocks_wide + column * component.across) * BLOCK
                for offset in range(start, start + component.across * BLOCK, BLOCK):
                    yield component.coefficients, offset, dc_table, ac_table, slot


class _Decoder:
    def __init__(self, data):
        self.data = data
        self.frame = None
        self.quant = {}  # slot -> the table in natural order
        self.huffman = {}  # (class, slot) -> (counts, symbols)
        self.built = {}  # (class, slot) -> (counts, symbols, the lookup table of them)
        self.restart_interval = 0
        self.scans = 0
        self.jfif = False
        self.adobe_transform = None

    def run(self):
        if self.data[:2] != bytes((0xFF, SOI)):
            raise JpegError("not a JPEG picture")
        position = 2
        while True:
            fill = FILL.match(self.data, position)
            if fill is None:
                if position >= len(self.data):
                    raise JpegError("the JPEG is truncated")
                raise JpegError("the JPEG has data where a marker belongs")
            if fill.end() >= len(self.data):
                raise JpegError("the JPEG is truncated")
            marker = self.data[fill.end()]
            position = fill.end() + 1
            if marker == EOI:
                return self._picture()
            if marker in REFUSED:
                raise JpegError(f"a {REFUSED[marker]} JPEG is not supported")
            known = marker in SKIPPED or marker in SEQUENTIAL_FRAMES or marker in (PROGRESSIVE_FRAME, SOS, DQT, DHT, DRI)
            if not known:
                raise JpegError(f"the JPEG has an unexpected marker 0x{marker:02X}")
            if position + 2 > len(self.data):
                raise JpegError("the JPEG is truncated")
            (length,) = struct.unpack_from("!H", self.data, position)
            if length < 2 or position + length > len(self.data):
                raise JpegError("the JPEG is truncated")
            body = self.data[position + 2:position + length]
            position += length
            if marker == SOS:
                position = self._scan(body, position)
            else:
                self._segment(marker, body)

    def _segment(self, marker, body):
        if marker in SEQUENTIAL_FRAMES or marker == PROGRESSIVE_FRAME:
            if self.frame is not None:
                raise JpegError("the JPEG has two frame headers")
            self.frame = _frame_of(body, marker == PROGRESSIVE_FRAME)
        elif marker == DQT:
            self._quant_tables(body)
        elif marker == DHT:
            self._huffman_tables(body)
        elif marker == DRI:
            if len(body) != 2:
                raise JpegError("the JPEG restart interval has the wrong size")
            (self.restart_interval,) = struct.unpack("!H", body)
        elif marker == APP0 and body.startswith(b"JFIF\x00"):
            self.jfif = True
        elif marker == APP14 and body.startswith(b"Adobe") and len(body) >= 12:
            self.adobe_transform = body[11]

    def _quant_tables(self, body):
        position = 0
        while position < len(body):
            wide, slot = body[position] >> 4, body[position] & 15
            if wide > 1 or slot >= TABLE_SLOTS:
                raise JpegError("a JPEG quantization table is not valid")
            end = position + 1 + BLOCK * (wide + 1)
            if end > len(body):
                raise JpegError("a JPEG quantization table is truncated")
            values = body[position + 1:end]
            if wide:
                values = struct.unpack(f"!{BLOCK}H", values)
            table = [0] * BLOCK
            for k, value in enumerate(values):
                table[ZIGZAG[k]] = value
            self.quant[slot] = table
            position = end

    def _huffman_tables(self, body):
        position = 0
        while position < len(body):
            kind, slot = body[position] >> 4, body[position] & 15
            if kind > 1 or slot >= TABLE_SLOTS:
                raise JpegError("a JPEG Huffman table is not valid")
            counts = body[position + 1:position + 1 + LOOKAHEAD]
            start = position + 1 + LOOKAHEAD
            end = start + sum(counts)
            if len(counts) != LOOKAHEAD or end > len(body):
                raise JpegError("a JPEG Huffman table is truncated")
            if end - start > 256:
                raise JpegError("a JPEG Huffman table has too many symbols")
            self.huffman[kind, slot] = (counts, body[start:end])
            position = end

    def _table(self, kind, slot):
        spec = self.huffman.get((kind, slot))
        if spec is None:
            raise JpegError("a JPEG scan uses a Huffman table that is not defined")
        built = self.built.get((kind, slot))
        if built is None or built[0] != spec:
            built = self.built[kind, slot] = (spec, _huffman_table(*spec))
        return built[1]

    def _scan(self, header, position):
        """Decodes the scan whose header is `header` and whose data starts at `position`; the position of what follows."""
        frame = self.frame
        if frame is None:
            raise JpegError("a JPEG scan comes before the frame header")
        self.scans += 1
        if self.scans > MAX_SCANS:
            raise JpegError(f"the JPEG has more than {MAX_SCANS} scans")
        count = header[0] if header else 0
        if not 1 <= count <= len(frame.components) or len(header) != 4 + 2 * count:
            raise JpegError("a JPEG scan header is not valid")
        first, last, approximation = header[1 + 2 * count:]
        high, low = approximation >> 4, approximation & 15
        if not frame.progressive:
            first, last, high, low = 0, BLOCK - 1, 0, 0
        else:
            band_valid = last == 0 if first == 0 else first <= last < BLOCK and count == 1
            if not band_valid or low > MAX_LOW_BIT or (high and low != high - 1):
                raise JpegError("a JPEG progressive scan has parameters that are not valid")
        needs_dc = first == 0 and high == 0
        needs_ac = last > 0
        scan = []
        for index in range(count):
            identifier, tables = header[1 + 2 * index:3 + 2 * index]
            component = next((each for each in frame.components if each.identifier == identifier), None)
            if component is None or any(component is each[0] for each in scan):
                raise JpegError("a JPEG scan names a component that is unknown or named twice")
            self._prepare(component, first, last, high, low)
            scan.append((component,
                         self._table(0, tables >> 4) if needs_dc else None,
                         self._table(1, tables & 15) if needs_ac else None))
        segments, position = self._intervals(position)
        if count == 1:
            component = scan[0][0]
            units = _ceil_div(component.width, BLOCK_SIDE) * _ceil_div(component.height, BLOCK_SIDE)
        else:
            units = frame.mcus_wide * frame.mcus_high
        interval = self.restart_interval or units
        if len(segments) != _ceil_div(units, interval):
            raise JpegError("the JPEG restart markers do not match its size")
        for number, segment in enumerate(segments):
            blocks = _blocks(frame, scan, range(number * interval, min(units, (number + 1) * interval)))
            data = segment.replace(b"\xff\x00", b"\xff")
            if not frame.progressive:
                _sequential(data, blocks)
            elif first == 0:
                (_dc_refine if high else _dc_first)(data, blocks, low)
            else:
                (_ac_refine if high else _ac_first)(data, blocks, first, last, low)
        return position

    def _prepare(self, component, first, last, high, low):
        """Checks that the scan follows what was read of the component, and latches what its first scan needs."""
        for k in range(first, last + 1):
            if component.bits[k] != (high or None):
                raise JpegError("the JPEG scans of a component repeat or skip a step")
            component.bits[k] = low
        if component.coefficients is None:
            table = self.quant.get(component.quant_slot)
            if table is None:
                raise JpegError("a JPEG component uses a quantization table that is not defined")
            component.quant = table
            size = component.blocks_wide * component.blocks_high * BLOCK
            component.coefficients = array.array("h", [0]) * size

    def _intervals(self, position):
        """The entropy data from `position` cut at its restart markers, and the position of the marker that ends it."""
        segments = []
        for match in MARKER.finditer(self.data, position):
            code = self.data[match.end() - 1]
            if code not in RESTARTS:
                segments.append(self.data[position:match.start()])
                return segments, match.start()
            if not self.restart_interval or code != RESTARTS[len(segments) % len(RESTARTS)]:
                raise JpegError("a JPEG restart marker is out of place")
            segments.append(self.data[position:match.start()])
            position = match.end()
        raise _truncated()

    def _picture(self):
        frame = self.frame
        if frame is None or any(component.bits[0] is None for component in frame.components):
            raise JpegError("the JPEG ends before every component has data")
        if len(frame.components) == 3 and not self.jfif:
            identifiers = bytes(component.identifier for component in frame.components)
            if self.adobe_transform == 0 or (self.adobe_transform is None and identifiers == b"RGB"):
                raise JpegError("an RGB JPEG (no YCbCr transform) is not supported")
        widest = max(component.across for component in frame.components)
        tallest = max(component.down for component in frame.components)
        planes = [
            _upsample(_rows(component), widest // component.across, tallest // component.down, frame.width, frame.height)
            for component in frame.components
        ]
        return Picture(frame.width, frame.height, _rgb(planes))


def _idct(x0, x1, x2, x3, x4, x5, x6, x7, half, shift):
    """One dimension of libjpeg's accurate integer inverse DCT (jidctint.c, 13-bit constants)."""
    z = (x2 + x6) * 4433
    even2 = z - x6 * 15137
    even3 = z + x2 * 6270
    even0 = ((x0 + x4) << 13) + half
    even1 = ((x0 - x4) << 13) + half
    t0, t3, t1, t2 = even0 + even3, even0 - even3, even1 + even2, even1 - even2
    z1 = x7 + x1
    z2 = x5 + x3
    z3 = x7 + x3
    z4 = x5 + x1
    z5 = (z3 + z4) * 9633
    z1 *= -7373
    z2 *= -20995
    z3 = z3 * -16069 + z5
    z4 = z4 * -3196 + z5
    odd0 = x7 * 2446 + z1 + z3
    odd1 = x5 * 16819 + z2 + z4
    odd2 = x3 * 25172 + z2 + z3
    odd3 = x1 * 12299 + z1 + z4
    return ((t0 + odd3) >> shift, (t1 + odd2) >> shift, (t2 + odd1) >> shift, (t3 + odd0) >> shift,
            (t3 - odd0) >> shift, (t2 - odd1) >> shift, (t1 - odd2) >> shift, (t0 - odd3) >> shift)


def _sample(value):
    return 0 if value < -CENTRE else 255 if value >= CENTRE else value + CENTRE


def _samples(block, quant):
    """The 64 samples of a block of coefficients."""
    if not any(block[1:]):  # a flat block, the common one of a plain background
        return bytes((_sample((block[0] * quant[0] + 4) >> 3),)) * BLOCK
    values = list(map(mul, block, quant))
    # The first pass keeps two extra bits, which the second one removes together with the transform's own factor of 8.
    for x in range(BLOCK_SIDE):
        values[x::BLOCK_SIDE] = _idct(*values[x::BLOCK_SIDE], 1 << 10, 11)
    out = []
    for start in range(0, BLOCK, BLOCK_SIDE):
        out += _idct(*values[start:start + BLOCK_SIDE], 1 << 17, 18)
    return bytes(map(_sample, out))


def _rows(component):
    """The rows of a component's samples."""
    columns, lines = _ceil_div(component.width, BLOCK_SIDE), _ceil_div(component.height, BLOCK_SIDE)
    stride = columns * BLOCK_SIDE
    plane = bytearray(stride * lines * BLOCK_SIDE)
    coefficients, quant = component.coefficients, component.quant
    for row in range(lines):
        for column in range(columns):
            start = (row * component.blocks_wide + column) * BLOCK
            samples = _samples(coefficients[start:start + BLOCK], quant)
            at = row * BLOCK_SIDE * stride + column * BLOCK_SIDE
            for line in range(0, BLOCK, BLOCK_SIDE):
                plane[at:at + BLOCK_SIDE] = samples[line:line + BLOCK_SIDE]
                at += stride
    return [bytes(plane[y * stride:y * stride + component.width]) for y in range(component.height)]


def _stretch(values, even_bias, odd_bias, shift):
    """Twice as many samples: each is three parts of its source and one of the neighbour on its side, the edges repeated."""
    before = values[:1] + values[:-1]
    after = values[1:] + values[-1:]
    out = bytearray(2 * len(values))
    out[0::2] = bytes([(3 * value + other + even_bias) >> shift for value, other in zip(values, before)])
    out[1::2] = bytes([(3 * value + other + odd_bias) >> shift for value, other in zip(values, after)])
    return bytes(out)


def _upsample(rows, across, down, width, height):
    """A component's rows at the picture's size: libjpeg's triangle filter ("fancy upsampling"), and plain repetition
    where libjpeg uses it too (a component at most two samples wide that is to be widened)."""
    smooth = across == 1 or len(rows[0]) > 2
    out = []
    for y, row in enumerate(rows):
        if not smooth:
            wide = bytearray(2 * len(row))
            wide[0::2] = wide[1::2] = row
            out += [bytes(wide)] * down
        elif down == 1:
            out.append(row if across == 1 else _stretch(row, 1, 2, 2))
        else:
            for neighbour, bias in ((rows[max(y - 1, 0)], 1), (rows[min(y + 1, len(rows) - 1)], 2)):
                if across == 1:
                    out.append(bytes([(3 * value + other + bias) >> 2 for value, other in zip(row, neighbour)]))
                else:
                    sums = [3 * value + other for value, other in zip(row, neighbour)]
                    out.append(_stretch(sums, 8, 7, 4))
    return b"".join(line[:width] for line in out[:height])


def _rgb(planes):
    pixels = bytearray(3 * len(planes[0]))
    if len(planes) == 1:
        pixels[0::3] = pixels[1::3] = pixels[2::3] = planes[0]
        return bytes(pixels)
    luma, blue, red = planes
    clamp, offset = CLAMP, CLAMP_BELOW
    red_by_cr, blue_by_cb, green_by_cr, green_by_cb = RED_BY_CR, BLUE_BY_CB, GREEN_BY_CR, GREEN_BY_CB
    pixels[0::3] = bytes([clamp[y + red_by_cr[cr] + offset] for y, cr in zip(luma, red)])
    pixels[1::3] = bytes([clamp[y + ((green_by_cb[cb] + green_by_cr[cr]) >> SCALE) + offset]
                          for y, cb, cr in zip(luma, blue, red)])
    pixels[2::3] = bytes([clamp[y + blue_by_cb[cb] + offset] for y, cb in zip(luma, blue)])
    return bytes(pixels)


def decode(data):
    """The `Picture` of the bytes of a JPEG. Raises JpegError for what is not supported and for a damaged file."""
    try:
        return _Decoder(bytes(data)).run()
    except (IndexError, KeyError, ValueError, OverflowError, struct.error) as error:
        # No check above should let one of these happen; a file that finds a way is refused like any other broken one.
        raise JpegError(f"the JPEG is broken: {type(error).__name__}: {error}") from error
