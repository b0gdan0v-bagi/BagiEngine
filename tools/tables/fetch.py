"""One sheet of a Google spreadsheet by its CSV export link, with a message for each way that can fail.

The spreadsheet has to be shared as "Anyone with the link: Viewer"; no key and no sign-in is used, so a sheet that is not shared answers with a login
page or an error, which this module turns into one text that says what to do. Only `http` and `https` are ever opened (`file:` and `ftp:` not even
through a redirect). The bytes are returned as received, so a diff of the CSV in git shows data and nothing else. Standard library only.
"""

import http.client
import urllib.error
import urllib.parse
import urllib.request

from csv_table import CELL_SIZE_LIMIT
from manifest import TableSpec
from tables_common import EXPORT_URL_TEMPLATE, NAME_URL_TEMPLATE, USER_AGENT

LOGIN_HOST = "accounts.google.com"
LOGIN_PATH_WORDS = ("login", "signin")
NOT_SHARED_STATUSES = {400, 401, 403, 404}
NOT_SHARED = "the sheet is not shared by link (or the spreadsheet id or the tab is wrong): in Google Sheets set Share > Anyone with the link > Viewer"


class FetchError(Exception):
    """A sheet could not be fetched; `str()` is `<sheet>: <what to do>` for the designer."""

    def __init__(self, message: str, sheet: str = "") -> None:
        super().__init__(f"{sheet}: {message}" if sheet else message)
        self.sheet = sheet
        self.message = message


def sheet_url(base: str, spreadsheet: str, spec: TableSpec) -> str:
    """The export link of the tab of a table: by its `gid` when the manifest has one, else by the name of the sheet (Google answers the first tab for a
    name it does not know, so a `gid` is the safer form)."""
    base = base.rstrip("/")
    if spec.gid is not None:
        return EXPORT_URL_TEMPLATE.format(base=base, spreadsheet=spreadsheet, gid=spec.gid)
    return NAME_URL_TEMPLATE.format(base=base, spreadsheet=spreadsheet, sheet=urllib.parse.quote(spec.sheet, safe=""))


def fetch_sheet(url: str, timeout: float, sheet: str = "") -> bytes:
    """The CSV bytes behind `url`; `sheet` only names the table in a `FetchError`."""
    try:
        return _fetch(url, timeout)
    except FetchError as error:
        raise FetchError(error.message, sheet) from None


def _fetch(url: str, timeout: float) -> bytes:
    try:
        request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
        with _opener().open(request, timeout=timeout) as response:
            final_url = response.geturl()
            content_type = response.headers.get_content_type()
            body = response.read(CELL_SIZE_LIMIT + 1)
    except urllib.error.HTTPError as error:
        error.close()
        raise _http_failure(error) from None
    except urllib.error.URLError as error:
        if isinstance(error.reason, TimeoutError):
            raise _timeout(timeout) from None
        if isinstance(error.reason, str) and error.reason.startswith("unknown url type"):
            raise FetchError(f"not an address that can be opened ({error.reason}), only http and https are opened") from None
        raise FetchError(f"cannot reach the server: {error.reason}") from None
    except TimeoutError:
        raise _timeout(timeout) from None
    except (OSError, http.client.HTTPException) as error:
        raise FetchError(f"the connection failed: {error}") from None
    except ValueError as error:
        raise FetchError(f"not an address that can be opened ({error}), only http and https are opened") from None
    if final_url != url and _is_login_address(final_url):
        raise FetchError(f"{NOT_SHARED} (the answer was a sign-in page)")
    if content_type == "text/html" or body.lstrip(b"\xef\xbb\xbf \t\r\n").startswith(b"<"):
        raise FetchError(f"{NOT_SHARED} (the answer was a web page, not CSV)")
    if len(body) > CELL_SIZE_LIMIT:
        raise FetchError(f"the answer is over {CELL_SIZE_LIMIT} bytes, a sheet that big is not a table of balance data")
    if not body.strip():
        raise FetchError("the answer is empty: the tab has no cells, or the tab name or gid is wrong")
    try:
        body.decode("utf-8")
    except UnicodeDecodeError as error:
        raise FetchError(f"the answer is not UTF-8 (the first bad byte is at position {error.start}), the sheet is not a CSV export") from None
    return body


def _opener() -> urllib.request.OpenerDirector:
    """An opener of the HTTP and HTTPS handlers only: the default one also opens `file:` and `ftp:`, and a redirect could name them. The unknown
    handler makes any other scheme an error instead of a silent `None`."""
    opener = urllib.request.OpenerDirector()
    for handler in (
        urllib.request.HTTPHandler,
        urllib.request.HTTPSHandler,
        urllib.request.HTTPRedirectHandler,
        urllib.request.HTTPDefaultErrorHandler,
        urllib.request.HTTPErrorProcessor,
        urllib.request.UnknownHandler,
    ):
        opener.add_handler(handler())
    return opener


def _http_failure(error: urllib.error.HTTPError) -> FetchError:
    if error.code in NOT_SHARED_STATUSES:
        return FetchError(f"{NOT_SHARED} (the answer was HTTP {error.code} {error.reason})")
    if 300 <= error.code < 400:
        return FetchError(f"the server redirected to an address that cannot be followed (HTTP {error.code}: {error.reason}), only http and https are opened")
    return FetchError(f"the server answered HTTP {error.code} {error.reason}")


def _timeout(timeout: float) -> FetchError:
    return FetchError(f"no answer within {timeout:g} s: the server is slow or the network is down (--timeout waits longer)")


def _is_login_address(url: str) -> bool:
    parts = urllib.parse.urlsplit(url)
    return parts.hostname == LOGIN_HOST or any(word in parts.path.lower() for word in LOGIN_PATH_WORDS)
