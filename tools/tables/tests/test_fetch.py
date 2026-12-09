"""`fetch_sheet` and `sheet_url` against a local server: each URL form, and each way a sheet can fail with its own message."""

import pytest
from fetch import NOT_SHARED, FetchError, fetch_sheet, sheet_url
from manifest import TableSpec
from sheet_server import HANG, SheetServer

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
