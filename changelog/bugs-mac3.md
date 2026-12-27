# Control, network, scripts, tools: the other errors of the engine review

- Version: 1.85.13
- Entry: bugs-mac3
- Date: 2026-12-27
- Bump: patch

## Changed
- Control API: a program with an idle limit no longer ends while a job runs or calls are being answered, and a text with a NUL byte in a property write is refused as `out_of_range`.
- Network: a short lack of descriptors no longer ends the accept thread of a server, a refused client gets its 503 also when it is slow, and no socket is inherited by a program the process starts (on Windows a restarted editor can listen on its port again).
- Rooms: a refused or crossed `choose_seat` leaves the right seat and host flag.
- Telemetry: a feedback reported as failed leaves no picture and no state behind, and a crash report of a page holds no console line from before the consent.
- Scenarios: a recording refuses a state load and ends with its Play; the picture folders of the five newest runs are kept, and one run writes at most 512 MB of pictures.
- A quit during a Play ends the Play first, so an app does not save the levels of a test Play as its own.
- Values: a formula tree with an error fails to load instead of running in part; a cut trace names its result apart from its operands; explain refuses a context the value was not linked against.
- XML: a text with a NUL byte is reported when it is written, and `XmlSerializer::SaveToFile` keeps the old file instead of writing a cut one.
