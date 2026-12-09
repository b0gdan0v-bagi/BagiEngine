"""`fetch_sheet` and `sheet_url` against a local server: each URL form, and each way a sheet can fail with its own message."""

import pytest
from conftest import FIXTURES, Workspace
from fetch import NOT_SHARED, FetchError, fetch_sheet, sheet_url
from manifest import TableSpec
from sheet_server import HANG, SheetServer
from tables import main

CSV = "id,name\r\nA,Ünit\r\n".encode("utf-8")
SHORT = 5.0  # a timeout that a working local server never reaches
SHARE_HINT = "Share > Anyone with the link > Viewer"


def spec(sheet: str = "Units", gid: str | None = None) -> TableSpec:
    return TableSpec("units", sheet, None, gid=gid)


def fetch(server: SheetServer, path: str, timeout: float = SHORT) -> bytes:
    return fetch_sheet(server.base_url + path, timeout, "Units")


def failure(server: SheetServer, path: str, timeout: float = SHORT) -> str:
    with pytest.raises(FetchError) as raised:
        fetch(server, path, timeout)
    assert raised.value.sheet == "Units"
    assert str(raised.value).startswith("Units: ")
    return raised.value.message


def test_a_tab_with_a_gid_is_asked_for_by_the_export_link() -> None:
    assert sheet_url("https://docs.google.com", "ID-1_x", spec(gid="0")) == "https://docs.google.com/spreadsheets/d/ID-1_x/export?format=csv&gid=0"


def test_a_tab_without_a_gid_is_asked_for_by_its_quoted_name_and_a_slash_of_the_base_is_dropped() -> None:
    url = sheet_url("http://localhost:8000/", "ID", spec(sheet="Unit Levels/ä&"))
    assert url == "http://localhost:8000/spreadsheets/d/ID/gviz/tq?tqx=out:csv&sheet=Unit%20Levels%2F%C3%A4%26"


def test_the_bytes_are_returned_as_received_and_the_tool_names_itself(sheet_server: SheetServer) -> None:
    sheet_server.serve("/ok", CSV)
    assert fetch(sheet_server, "/ok") == CSV
    assert sheet_server.requests == ["/ok"]
    assert sheet_server.user_agents == ["tools/tables"]


def test_a_bom_and_a_quoted_newline_come_through_untouched(sheet_server: SheetServer) -> None:
    body = b'\xef\xbb\xbfid,note\n1,"a\nb"\n'
    sheet_server.serve("/ok", body)
    assert fetch(sheet_server, "/ok") == body


@pytest.mark.parametrize("status", [400, 401, 403, 404])
def test_a_status_of_a_sheet_that_is_not_shared_says_to_share_it(sheet_server: SheetServer, status: int) -> None:
    sheet_server.routes["/no"] = (status, {"Content-Type": "text/plain"}, b"nope")
    message = failure(sheet_server, "/no")
    assert message.startswith(NOT_SHARED)
    assert SHARE_HINT in message and f"HTTP {status}" in message


def test_a_redirect_to_a_login_page_says_to_share_it(sheet_server: SheetServer) -> None:
    sheet_server.redirect("/sheet", sheet_server.base_url + "/ServiceLogin?continue=x")
    sheet_server.routes["/ServiceLogin?continue=x"] = (200, {"Content-Type": "text/plain"}, b"id\n1\n")
    message = failure(sheet_server, "/sheet")
    assert SHARE_HINT in message and "sign-in" in message


def test_a_html_page_in_place_of_csv_says_to_share_it(sheet_server: SheetServer) -> None:
    sheet_server.routes["/page"] = (200, {"Content-Type": "text/html; charset=utf-8"}, b"id\n1\n")
    assert SHARE_HINT in failure(sheet_server, "/page")


def test_a_body_that_starts_with_a_tag_says_to_share_it_whatever_its_type(sheet_server: SheetServer) -> None:
    sheet_server.routes["/page"] = (200, {"Content-Type": "text/csv"}, b"\xef\xbb\xbf \n<!DOCTYPE html><title>Sign in</title>")
    assert SHARE_HINT in failure(sheet_server, "/page")


def test_another_status_is_reported_with_its_code_and_reason(sheet_server: SheetServer) -> None:
    sheet_server.routes["/boom"] = (500, {"Content-Type": "text/plain"}, b"oops")
    message = failure(sheet_server, "/boom")
    assert message == "the server answered HTTP 500 Internal Server Error"


def test_a_server_that_does_not_answer_is_a_timeout(sheet_server: SheetServer) -> None:
    sheet_server.routes["/slow"] = HANG
    assert failure(sheet_server, "/slow", timeout=0.3) == "no answer within 0.3 s: the server is slow or the network is down (--timeout waits longer)"


def test_a_host_that_is_not_there_says_it_cannot_be_reached(sheet_server: SheetServer) -> None:
    url = sheet_server.base_url
    sheet_server.stop()
    with pytest.raises(FetchError, match="cannot reach the server"):
        fetch_sheet(url + "/ok", SHORT, "Units")


def test_an_empty_answer_is_refused(sheet_server: SheetServer) -> None:
    sheet_server.serve("/empty", b"")
    assert failure(sheet_server, "/empty").startswith("the answer is empty")


def test_an_answer_of_blanks_only_is_empty_too(sheet_server: SheetServer) -> None:
    sheet_server.serve("/blank", b" \r\n\n")
    assert failure(sheet_server, "/blank").startswith("the answer is empty")


def test_an_answer_that_is_not_utf8_names_the_byte(sheet_server: SheetServer) -> None:
    sheet_server.serve("/latin", b"id,name\nA,caf\xe9\n")
    assert failure(sheet_server, "/latin").startswith("the answer is not UTF-8 (the first bad byte is at position 13)")


def test_an_answer_over_the_size_cap_is_refused(sheet_server: SheetServer, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr("fetch.CELL_SIZE_LIMIT", 100)
    sheet_server.serve("/exact", b"x" * 100)
    sheet_server.serve("/big", b"x" * 101)
    assert fetch(sheet_server, "/exact") == b"x" * 100
    assert failure(sheet_server, "/big") == "the answer is over 100 bytes, a sheet that big is not a table of balance data"


def test_a_redirect_to_a_good_csv_is_followed(sheet_server: SheetServer) -> None:
    sheet_server.redirect("/sheet", "/moved")
    sheet_server.serve("/moved", CSV)
    assert fetch(sheet_server, "/sheet") == CSV
    assert sheet_server.requests == ["/sheet", "/moved"]


@pytest.mark.parametrize("target", ["file:///etc/hosts", "ftp://127.0.0.1/sheet.csv"])
def test_a_redirect_to_another_kind_of_address_is_never_opened(sheet_server: SheetServer, target: str) -> None:
    sheet_server.redirect("/sheet", target)
    assert "only http and https are opened" in failure(sheet_server, "/sheet")
    assert sheet_server.requests == ["/sheet"]


@pytest.mark.parametrize("url", ["file:///etc/hosts", "ftp://127.0.0.1/x.csv", "nonsense"])
def test_an_address_that_is_not_http_is_refused_before_anything_opens(url: str) -> None:
    with pytest.raises(FetchError, match="not an address that can be opened") as raised:
        fetch_sheet(url, SHORT, "Units")
    assert raised.value.sheet == "Units"


# ---- the command

SPREADSHEET = "SHEET-1_id"
GIDS = {"Factions": "0", "Units": 12, "UnitLevels": "345", "Perks": 7}  # the roster sheets with a gid; Items and Rewards are asked for by name


def path_of(sheet: str, spreadsheet: str = SPREADSHEET) -> str:
    gid = GIDS.get(sheet)
    if gid is None:
        return f"/spreadsheets/d/{spreadsheet}/gviz/tq?tqx=out:csv&sheet={sheet}"
    return f"/spreadsheets/d/{spreadsheet}/export?format=csv&gid={gid}"


def sheet_names(workspace: Workspace) -> list[str]:
    return sorted(path.stem for path in workspace.csv_dir.glob("*.csv"))


def served(sheet_server: SheetServer, roster: Workspace, spreadsheet: str = SPREADSHEET, missing: tuple[str, ...] = ()) -> Workspace:
    """The roster manifest names the spreadsheet and the gids above, and the server answers with the sheets of the roster fixture."""

    def name_the_sheets(manifest: dict) -> None:
        manifest["spreadsheet"] = SPREADSHEET
        by_sheet = {}
        stack = list(manifest["configs"][0]["tables"])
        while stack:
            table = stack.pop()
            by_sheet[table["sheet"]] = table
            stack.extend(table.get("children", []))
        for sheet, gid in GIDS.items():
            by_sheet[sheet]["gid"] = gid

    roster.edit_manifest(name_the_sheets)
    for sheet in sheet_names(roster):
        if sheet not in missing:
            sheet_server.serve(path_of(sheet, spreadsheet), (roster.csv_dir / f"{sheet}.csv").read_bytes())
    return roster


def test_fetch_then_import_gives_the_golden_config_and_each_table_is_asked_for_by_its_form(sheet_server: SheetServer, roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    served(sheet_server, roster)
    assert main(roster.fetch_args(sheet_server.base_url)) == 0
    assert sorted(sheet_server.requests) == sorted(path_of(sheet) for sheet in sheet_names(roster))
    assert sorted(path.name for path in roster.fetched_dir.iterdir()) == [f"{sheet}.csv" for sheet in sheet_names(roster)]
    assert capsys.readouterr().out.count("wrote ") == 6
    args = roster.import_args()
    args[args.index("--csv-dir") + 1] = str(roster.fetched_dir)
    assert main(args) == 0
    assert roster.roster_xml.read_bytes() == (FIXTURES / "roster" / "expected" / "Roster.xml").read_bytes()


def test_the_fetched_bytes_are_those_of_the_sheet(sheet_server: SheetServer, roster: Workspace) -> None:
    served(sheet_server, roster)
    (roster.csv_dir / "Items.csv").write_bytes(b'\xef\xbb\xbfid,name\r\nx,"a\r\nb"\r\n')
    sheet_server.serve(path_of("Items"), (roster.csv_dir / "Items.csv").read_bytes())
    assert main(roster.fetch_args(sheet_server.base_url)) == 0
    assert (roster.fetched_dir / "Items.csv").read_bytes() == (roster.csv_dir / "Items.csv").read_bytes()


def test_one_sheet_that_fails_writes_none_and_every_failure_is_listed(sheet_server: SheetServer, roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    served(sheet_server, roster, missing=("Perks",))
    sheet_server.routes[path_of("Items")] = (500, {"Content-Type": "text/plain"}, b"oops")
    assert main(roster.fetch_args(sheet_server.base_url)) == 1
    lines = capsys.readouterr().err.splitlines()
    assert lines[0].startswith("Items: the server answered HTTP 500")
    assert lines[1].startswith("Perks: the sheet is not shared by link")
    assert lines[2:] == ["2 sheet(s) could not be fetched, nothing written"]
    assert len(sheet_server.requests) == 6
    assert not roster.fetched_dir.exists()


def test_a_folder_with_older_sheets_keeps_them_when_one_sheet_fails(sheet_server: SheetServer, roster: Workspace) -> None:
    served(sheet_server, roster, missing=("Perks",))
    roster.fetched_dir.mkdir()
    (roster.fetched_dir / "Items.csv").write_bytes(b"old\n")
    assert main(roster.fetch_args(sheet_server.base_url)) == 1
    assert [(path.name, path.read_bytes()) for path in roster.fetched_dir.iterdir()] == [("Items.csv", b"old\n")]


def test_a_second_fetch_replaces_the_older_sheets(sheet_server: SheetServer, roster: Workspace) -> None:
    served(sheet_server, roster)
    roster.fetched_dir.mkdir()
    (roster.fetched_dir / "Items.csv").write_bytes(b"old\n")
    assert main(roster.fetch_args(sheet_server.base_url)) == 0
    assert (roster.fetched_dir / "Items.csv").read_bytes() == (roster.csv_dir / "Items.csv").read_bytes()


def test_the_spreadsheet_of_the_command_line_overrides_the_manifests(sheet_server: SheetServer, roster: Workspace) -> None:
    served(sheet_server, roster, spreadsheet="OTHER")
    assert main(roster.fetch_args(sheet_server.base_url, "--spreadsheet", "OTHER")) == 0
    assert all(request.startswith("/spreadsheets/d/OTHER/") for request in sheet_server.requests) and len(sheet_server.requests) == 6


def test_no_spreadsheet_anywhere_is_a_usage_error_and_asks_nothing(sheet_server: SheetServer, roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    served(sheet_server, roster)
    roster.edit_manifest(lambda manifest: manifest.pop("spreadsheet"))
    assert main(roster.fetch_args(sheet_server.base_url)) == 2
    assert capsys.readouterr().err == "tables: name the spreadsheet in the manifest ('spreadsheet') or with --spreadsheet\n"
    assert sheet_server.requests == []


def test_a_spreadsheet_that_is_no_link_id_is_a_usage_error(sheet_server: SheetServer, roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    served(sheet_server, roster)
    assert main(roster.fetch_args(sheet_server.base_url, "--spreadsheet", "a/b?x")) == 2
    assert "--spreadsheet must be the id of the spreadsheet's link" in capsys.readouterr().err
    assert sheet_server.requests == []


@pytest.mark.parametrize("base_url", ["docs.google.com", "ftp://example.com", "file:///tmp", "http://"])
def test_a_base_url_that_is_not_http_is_a_usage_error(sheet_server: SheetServer, roster: Workspace, capsys: pytest.CaptureFixture[str], base_url: str) -> None:
    served(sheet_server, roster)
    assert main(roster.fetch_args(base_url)) == 2
    assert f"--base-url must be an http:// or https:// address, not {base_url!r}" in capsys.readouterr().err
    assert not roster.fetched_dir.exists()


@pytest.mark.parametrize("timeout", ["0", "-3", "nan"])
def test_a_timeout_that_is_not_above_zero_is_a_usage_error(sheet_server: SheetServer, roster: Workspace, capsys: pytest.CaptureFixture[str], timeout: str) -> None:
    served(sheet_server, roster)
    assert main(roster.fetch_args(sheet_server.base_url, "--timeout", timeout)) == 2
    assert "--timeout must be a number of seconds above 0" in capsys.readouterr().err
    assert sheet_server.requests == []


def test_a_bad_manifest_is_a_usage_error(sheet_server: SheetServer, roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    served(sheet_server, roster)
    roster.edit_manifest(lambda manifest: manifest.update(spreadsheet="a b"))
    assert main(roster.fetch_args(sheet_server.base_url)) == 2
    assert "'spreadsheet' of the manifest must be the id" in capsys.readouterr().err
