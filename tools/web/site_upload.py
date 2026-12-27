"""The upload of a packaged page to a site (the contract is the site's `docs/builds.md`, "Загрузка через Google Диск"). The package
goes to the Google Drive with `bagi-ci drive put <page> <file>`, then `POST https://<site>/api/v1/builds/<page>/drive` tells the site
which Drive file it is, by id, sha256 and size. `build_and_deploy.py`, `web_target.py` and the app targets call it.

    read_token(env_dir)                       the bearer token, from ENGINE_SITE_UPLOAD_TOKEN of the environment or of `<env_dir>/.env`
    build_tar(dist, tar_path) -> int          the files of the package folder at the root of an uncompressed tar; returns their count
    tar_manifest(tar_path) -> dict            the package's manifest.json, read from that tar
    extract_tar(tar_path, folder) -> int      the files of that tar back into a new folder, nothing outside it
    file_sha256(path) -> str
    find_bagi_ci(which) -> str                the `bagi-ci` on PATH; UploadError naming it and `bagi-ci drive login` when it is missing
    drive_put(page, path, sha256, size) -> dict    runs `bagi-ci drive put` and checks its one JSON line `{drive, size, sha256, path}`
    upload(site, page, tar_path, sha256, token) -> dict    drive_put, then the POST; the site's answer on 200, UploadError on anything else
    upload(..., kind=APP) posts to `/api/v1/apps/<page>/drive` instead (an APK, `tools/mobile/apk_target.py`), kind=MACOS_APP a macOS app
    zip (`tools/export/app_target.py`); `tar_path` is the file whatever its kind
    upload(..., retry_waits=(), sleep=time.sleep) a 502, 503 or 504 and a connection that cannot be made or broke repeat the POST
    after each wait
    upload_put(...)                           the older `PUT /api/v1/builds/<page>` of the whole file, which stays until the site drops it

`drive put` runs once: the file is on the Drive after it, and a repeated POST of the same id is safe. Its line is trusted for nothing
but the Drive id: the `size` and the `sha256` must equal the file's own before the site is asked, and the POST carries the file's own.
A failed `put` is never answered by a PUT of the file, so a missing sign-in is not hidden; the error says what to run.

The token is a parameter of `upload` and goes into one header, never into a message, a `repr` or a printed command: every error text is
built here from fixed words, the status, the site's one-line `detail` (cleaned, with the token cut out of it), the exit code of `bagi-ci`
and the type and `strerror` of a socket error; what `bagi-ci` prints on stdout is never quoted (its stderr goes to the terminal as it is).
Standard library only.
"""

import hashlib
import http.client
import json
import os
import re
import shutil
import socket
import ssl
import subprocess
import tarfile
import time
from pathlib import Path

ENV_VARIABLE = "ENGINE_SITE_UPLOAD_TOKEN"
ENV_FILE = ".env"
# Printable ASCII with no space: whatever the value holds ends up in one header line, so nothing that could end the line may pass
TOKEN_PATTERN = re.compile(r"[!-~]{1,512}")
PAGE_PATTERN = re.compile(r"[a-z0-9][a-z0-9-]*")
SHA256_PATTERN = re.compile(r"[0-9a-f]{64}")
BUILDS_PATH = "/api/v1/builds/"
DRIVE_SUFFIX = "/drive"
BAGI_CI = "bagi-ci"
JSON_TYPE = "application/json"
MAX_DRIVE_ID_CHARS = 256


class Kind:
    """What is uploaded: the path under the site (the Drive route is `path + page + "/drive"`) and the body's type of the old PUT."""

    def __init__(self, path: str, content_type: str, what: str):
        self.path, self.content_type, self.what = path, content_type, what


EXPECTED_ACCESS_HEADER = "X-Expected-Access"
ACCESS_VALUES = ("open", "approved", "owner")
WEB = Kind(BUILDS_PATH, "application/x-tar", "package")
APP = Kind("/api/v1/apps/", "application/vnd.android.package-archive", "APK")
# The Drive route takes no body type, so the type matters only to the old PUT
MACOS_APP = Kind(APP.path, "application/zip", "app zip")
# A timeout of each socket operation. The publishers POST a small JSON body, so what is waited for is the site's download of the file
# from Drive with its checks and switch; `upload_put` shares it for its pieces
UPLOAD_TIMEOUT_SECONDS = 120
PIECE_BYTES = 1024 * 1024
# The answers of the site are short JSON; a longer body is not read to the end
MAX_ANSWER_BYTES = 64 * 1024
MAX_DETAIL_CHARS = 200
NO_DETAIL = "no detail"
# Files of the macOS tools that a package never lists and the site would refuse (422)
SKIPPED_NAMES = (".DS_Store",)
SKIPPED_PREFIX = "._"
MANIFEST_NAME = "manifest.json"
# A manifest only lists the files of its package; the limit keeps a wrong tar from filling the memory
MAX_MANIFEST_BYTES = 1024 * 1024
# A backslash separates folders on Windows, and a colon there names a drive
REFUSED_NAME_CHARS = ("\\", ":")
HIDDEN_TOKEN = "***"
# The site restarts the service when it is deployed, and what arrives then is a 502 (or 503, 504) or a refused connection. The tries last
# 2 minutes in all, a restart's length; a second upload of the same package is safe, since the site switches the page only when all of it
# arrived. Any other status says what is wrong with the request and stays an error at once.
RETRY_WAIT_SECONDS = (5, 10, 20, 40, 45)
RETRY_STATUSES = (502, 503, 504)


class UploadError(Exception):
    """The upload cannot be made or the site refused it; the message holds no token."""


class RetryableUploadError(UploadError):
    """An UploadError that a later try may not repeat: the site is restarting or the connection broke."""


def _clean_line(text: str, token: str | None = None) -> str:
    """One line of printable characters; the token, when the text happens to hold it, is cut out."""
    if token:
        text = text.replace(token, HIDDEN_TOKEN)
    return " ".join("".join(char if char.isprintable() else " " for char in text).split())


def env_value(path: Path, variable: str = ENV_VARIABLE) -> str | None:
    """The value of `variable` in the `.env` file (the last one when it is repeated); None when the name is absent."""
    try:
        text = path.read_text(encoding="utf-8-sig")
    except UnicodeDecodeError:
        raise UploadError(f"{path} is not UTF-8 text, so {variable} cannot be read from it") from None
    except OSError as error:
        raise UploadError(f"cannot read {path}: {type(error).__name__}") from None
    value = None
    for number, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if line.startswith("export "):
            line = line[len("export "):].lstrip()
        name, separator, raw = line.partition("=")
        if not separator or name.strip() != variable:
            continue
        raw = raw.strip()
        if raw[:1] in ("'", '"'):
            closing = raw.find(raw[0], 1)
            rest = raw[closing + 1:].strip() if closing > 0 else "-"
            if closing < 0 or (rest and not rest.startswith("#")):
                raise UploadError(f"line {number} of {path} is malformed: the quote of {variable} does not close cleanly")
            value = raw[1:closing]
        else:
            value = re.split(r"\s#", raw, maxsplit=1)[0].strip()
    return value


def main_checkout(folder: Path) -> Path:
    """The folder whose `.env` holds the secrets of `folder`: the main checkout when `folder` is a linked worktree of a repository (a CI job
    builds in a worktree it cleans each time, so no `.env` survives there), else `folder` itself (no git, a submodule)."""
    completed = subprocess.run(["git", "-C", str(folder), "rev-parse", "--path-format=absolute", "--git-common-dir"],
                               capture_output=True, text=True, encoding="utf-8", errors="replace", check=False)
    common = Path(completed.stdout.strip()) if completed.returncode == 0 and completed.stdout.strip() else None
    return common.parent if common is not None and common.name == ".git" else Path(folder)


def read_token(env_dir: Path, environ=os.environ) -> str:
    """The upload token: the process environment first, else `<env_dir>/.env`. The value must fit TOKEN_PATTERN (no space, no control
    character); a missing, empty or unusable one is an UploadError that names the variable and where it looked, never the value."""
    value, where = environ.get(ENV_VARIABLE), "the environment"
    env_file = Path(env_dir) / ENV_FILE
    if not value:
        if not env_file.is_file():
            raise UploadError(f"{ENV_VARIABLE} is not set in the environment and {env_file} does not exist")
        value, where = env_value(env_file), str(env_file)
    if not value:
        raise UploadError(f"{ENV_VARIABLE} is missing or empty in the environment and in {env_file}")
    if not TOKEN_PATTERN.fullmatch(value):
        raise UploadError(f"{ENV_VARIABLE} in {where} is not usable: it must be printable ASCII with no space or control character")
    return value


def _tar_info(tar: tarfile.TarFile, path: Path, arcname: str) -> tarfile.TarInfo:
    info = tar.gettarinfo(str(path), arcname)
    info.uid = info.gid = 0
    info.uname = info.gname = ""
    return info


def _add_folder(tar: tarfile.TarFile, folder: Path, prefix: str) -> int:
    count = 0
    for path in sorted(folder.iterdir(), key=lambda entry: entry.name):
        if path.name in SKIPPED_NAMES or path.name.startswith(SKIPPED_PREFIX):
            continue
        arcname = prefix + path.name
        if path.is_symlink():
            raise UploadError(f"{path} is a symbolic link: a package holds only files and folders")
        if path.is_dir():
            tar.addfile(_tar_info(tar, path, arcname))
            count += _add_folder(tar, path, arcname + "/")
        elif path.is_file():
            with path.open("rb") as handle:
                tar.addfile(_tar_info(tar, path, arcname), handle)
            count += 1
        else:
            raise UploadError(f"{path} is neither a file nor a folder: a package holds only those")
    return count


def build_tar(dist: Path, tar_path: Path) -> int:
    """Writes the package folder `dist` as an uncompressed tar: paths relative to `dist` with `/`, sorted, owner 0, no `.DS_Store` and
    no `._*` files. `tarfile`, not the `tar` of macOS, which adds the `._*` attribute files the manifest does not list. USTAR keeps the
    archive free of extension records. Returns the number of files."""
    dist = Path(dist)
    if not dist.is_dir():
        raise UploadError(f"{dist} is not a folder: nothing to upload")
    try:
        with tarfile.open(tar_path, "w", format=tarfile.USTAR_FORMAT) as tar:
            return _add_folder(tar, dist, "")
    except ValueError as error:
        # USTAR refuses a name that does not fit its fields
        raise UploadError(f"cannot write the tar of {dist}: {error}") from None
    except OSError as error:
        raise UploadError(f"cannot write the tar of {dist}: {_error_text(error)}") from None


def tar_manifest(tar_path: Path) -> dict:
    """The one `manifest.json` at the root of the package in the uncompressed tar `tar_path`, read up to MAX_MANIFEST_BYTES."""
    try:
        with tarfile.open(tar_path, "r:") as tar:
            found = [member for member in tar.getmembers() if member.name == MANIFEST_NAME]
            if len(found) != 1 or not found[0].isreg():
                raise UploadError(f"{tar_path} does not hold one file {MANIFEST_NAME}: it is no package")
            if found[0].size > MAX_MANIFEST_BYTES:
                raise UploadError(f"{MANIFEST_NAME} of {tar_path} is over {MAX_MANIFEST_BYTES} bytes")
            with tar.extractfile(found[0]) as handle:
                body = handle.read()
    except (tarfile.TarError, OSError) as error:
        raise UploadError(f"cannot read {tar_path} as a tar: {_error_text(error)}") from None
    try:
        manifest = json.loads(body)
    except ValueError:
        manifest = None
    if not isinstance(manifest, dict):
        raise UploadError(f"{MANIFEST_NAME} of {tar_path} is not a JSON object")
    return manifest


def _check_members(tar_path: Path, members: list[tarfile.TarInfo]) -> None:
    names, files = set(), set()
    for member in members:
        parts = member.name.split("/")
        # An empty first part is a leading `/`
        if any(char in member.name for char in REFUSED_NAME_CHARS) or any(part in ("", ".", "..") for part in parts):
            raise UploadError(f"{tar_path}: {member.name!r} is not a plain relative name")
        if not (member.isreg() or member.isdir()):
            raise UploadError(f"{tar_path}: {member.name!r} is neither a file nor a folder")
        if member.name in names:
            raise UploadError(f"{tar_path}: {member.name!r} is there twice")
        names.add(member.name)
        if member.isreg():
            files.add(member.name)
    for name in names:
        parts = name.split("/")
        if any("/".join(parts[:length]) in files for length in range(1, len(parts))):
            raise UploadError(f"{tar_path}: {name!r} lies inside a file")


def extract_tar(tar_path: Path, folder: Path) -> int:
    """Writes the package of the uncompressed tar `tar_path` into `folder`, which must not exist yet, and returns the number of files.
    The whole archive is checked before anything is written: only files and folders under plain relative names. `tarfile.extract` is
    not used, because its filters are not in every Python 3.10."""
    try:
        with tarfile.open(tar_path, "r:") as tar:
            members = tar.getmembers()
            _check_members(tar_path, members)
            folder = Path(folder)
            folder.mkdir()
            count = 0
            for member in members:
                target = folder.joinpath(*member.name.split("/"))
                if member.isdir():
                    target.mkdir(parents=True, exist_ok=True)
                    continue
                target.parent.mkdir(parents=True, exist_ok=True)
                # "x": two names that are one file on this file system (upper and lower case) are an error, not an overwrite
                with tar.extractfile(member) as source, target.open("xb") as out:
                    shutil.copyfileobj(source, out, PIECE_BYTES)
                count += 1
            return count
    except (tarfile.TarError, OSError) as error:
        raise UploadError(f"cannot extract {tar_path} into {folder}: {_error_text(error)}") from None


def file_sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with Path(path).open("rb") as handle:
        while piece := handle.read(PIECE_BYTES):
            digest.update(piece)
    return digest.hexdigest()


def _error_text(error: BaseException) -> str:
    """An OS, socket or TLS error by its type and `strerror`, nothing else: an exception text may quote what was sent or received."""
    reason = getattr(error, "strerror", None) or getattr(error, "reason", None)
    return f"{type(error).__name__}: {_clean_line(str(reason))}" if reason else type(error).__name__


def _detail(body: bytes, token: str) -> str:
    try:
        detail = json.loads(body).get("detail")
    except (ValueError, AttributeError):
        return NO_DETAIL
    if not isinstance(detail, str):
        return NO_DETAIL
    detail = _clean_line(detail, token)
    if not detail:
        return NO_DETAIL
    return detail if len(detail) <= MAX_DETAIL_CHARS else detail[:MAX_DETAIL_CHARS] + "..."


def _is_socket_timeout(error: BaseException) -> bool:
    """True for the socket's own timeout. A connection the system gave up on is a TimeoutError too, one with an `errno`, and that one is
    a broken connection: nothing says it stood for the whole timeout."""
    return isinstance(error, TimeoutError) and error.errno is None


def _answer(connection: http.client.HTTPConnection, site: str, token: str, timeout: float) -> tuple[int, bytes]:
    """The status and the (limited) body of the site's answer."""
    try:
        response = connection.getresponse()
        return response.status, response.read(MAX_ANSWER_BYTES)
    except (OSError, http.client.HTTPException) as error:
        if _is_socket_timeout(error):
            raise UploadError(f"{site} did not answer within {timeout:g} s") from None
        raise RetryableUploadError(f"no answer from {site}: {_error_text(error)}") from None


def _refused(status: int, body: bytes, token: str) -> UploadError:
    text = f"the site refused the upload ({status}): {_detail(body, token)}"
    return RetryableUploadError(text) if status in RETRY_STATUSES else UploadError(text)


def find_bagi_ci(which=shutil.which) -> str:
    """The path of `bagi-ci` on PATH; the Drive step cannot run without it, and a caller looks before it spends minutes on a build."""
    found = which(BAGI_CI)
    if not found:
        raise UploadError(f"{BAGI_CI} is not on PATH: the upload goes through the Google Drive, so install it and sign in once with "
                          f"`{BAGI_CI} drive login`")
    return found


def _drive_id(value) -> bool:
    return (isinstance(value, str) and 0 < len(value) <= MAX_DRIVE_ID_CHARS and value.isprintable() and value.isascii()
            and " " not in value)


def drive_put(page: str, path: Path, sha256: str, size: int, which=shutil.which, runner=subprocess.run) -> dict:
    """Runs `bagi-ci drive put <page> <path>` and returns the JSON object of the last non-empty line it prints on stdout. Its stderr is
    the terminal's (the progress and the reason of a failure). The `drive` id must be printable ASCII with no space, and the line's
    `size` and `sha256` the ones of the file given here, so a stale or wrong `bagi-ci` is stopped before the site is asked. Every
    error text is built from fixed words, the exit code and the type of the error, never from what the command printed."""
    command = [find_bagi_ci(which), "drive", "put", page, str(path)]
    try:
        completed = runner(command, stdout=subprocess.PIPE, text=True, encoding="utf-8", errors="replace", check=False)
    except OSError as error:
        raise UploadError(f"cannot run {BAGI_CI}: {_error_text(error)}") from None
    if completed.returncode != 0:
        raise UploadError(f"{BAGI_CI} drive put failed (exit code {completed.returncode}); its message is above")
    lines = [line for line in (completed.stdout or "").splitlines() if line.strip()]
    if not lines:
        raise UploadError(f"{BAGI_CI} drive put printed no line: no Drive file to tell the site about")
    try:
        line = json.loads(lines[-1])
    except ValueError:
        line = None
    if not isinstance(line, dict):
        raise UploadError(f"the last line of {BAGI_CI} drive put is not a JSON object")
    missing = [key for key in ("drive", "size", "sha256") if key not in line]
    if missing:
        raise UploadError(f"the line of {BAGI_CI} drive put has no {', '.join(missing)}")
    if not _drive_id(line["drive"]):
        raise UploadError(f"the drive id of {BAGI_CI} drive put is not usable: it must be printable ASCII with no space, "
                          f"at most {MAX_DRIVE_ID_CHARS} characters")
    if not isinstance(line["size"], int) or isinstance(line["size"], bool) or line["size"] != size:
        raise UploadError(f"the size {BAGI_CI} drive put reports is not the size of {path}")
    if line["sha256"] != sha256:
        raise UploadError(f"the sha256 {BAGI_CI} drive put reports is not the sha256 of {path}")
    return line


def _retrying(attempt, retry_waits: tuple[float, ...], sleep):
    """The result of `attempt()`, called again after each of `retry_waits` seconds while it raises a RetryableUploadError; the error of
    the last try is raised, with the number of tries."""
    tries = len(retry_waits) + 1
    for number, wait in enumerate((*retry_waits, None), start=1):
        try:
            return attempt()
        except RetryableUploadError as error:
            if wait is None:
                if tries == 1:
                    raise
                raise UploadError(f"{error} (after {tries} tries)") from None
            # The text is built here from fixed words, so it holds no token
            print(f"{error}; trying again in {wait:g} s (try {number + 1} of {tries})", flush=True)
            sleep(wait)
    raise AssertionError("the loop ends in a return or a raise")


def _checked_file(page: str, path: Path, sha256: str, token: str, access: str | None) -> tuple[Path, int]:
    """The argument checks of `upload` and `upload_put`; the size of the file."""
    if access is not None and access not in ACCESS_VALUES:
        raise UploadError(f"{access!r} is not an access rule ({', '.join(ACCESS_VALUES)})")
    if not PAGE_PATTERN.fullmatch(page):
        raise UploadError(f"{page!r} is not a page name")
    if not SHA256_PATTERN.fullmatch(sha256):
        raise UploadError("the sha256 is not 64 lower-case hex digits")
    if not TOKEN_PATTERN.fullmatch(token):
        raise UploadError(f"the {ENV_VARIABLE} value is not usable: it must be printable ASCII with no space or control character")
    path = Path(path)
    try:
        return path, path.stat().st_size
    except OSError as error:
        raise UploadError(f"cannot read {path}: {type(error).__name__}") from None


def upload(site: str, page: str, tar_path: Path, sha256: str, token: str, *, connect=http.client.HTTPSConnection,
           timeout: float = UPLOAD_TIMEOUT_SECONDS, kind: Kind = WEB, access: str | None = None,
           retry_waits: tuple[float, ...] = RETRY_WAIT_SECONDS, sleep=time.sleep, which=shutil.which,
           runner=subprocess.run) -> dict:
    """Puts `tar_path` on the Google Drive (`drive_put`), then posts its Drive id, sha256 and size as JSON to
    `<site>/api/v1/builds/<page>/drive` (an APK or an app zip, `kind=APP` or `MACOS_APP`, to `/api/v1/apps/<page>/drive`) and returns
    the site's JSON answer of a 200. `connect(site, timeout=timeout)` makes the connection (a test hands a plain one to a local server).
    A redirect is not followed, so the token goes only to `site`. Any other status is an UploadError with the status and the site's
    `detail`. `access` (`open`, `approved` or `owner`) goes as `X-Expected-Access`: the site refuses (422) a page whose rule differs, so a
    closed app never lands on an open page by a mistake of either side.
    A 502, 503 or 504 and a connection that cannot be made or broke repeat the POST on a new connection after each of `retry_waits`
    seconds (`sleep(seconds)` waits; `()` means one try only); the Drive step is not repeated. The error of the last try is raised,
    with the number of tries. A connect that times out is one that cannot be made. No progress or no answer within `timeout` on a
    connection that stands, a refused certificate, a host name that does not exist, any other status and every local error end the
    upload at once. `which` and `runner` stand for `shutil.which` and `subprocess.run` when `bagi-ci` is looked for and started."""
    tar_path, size = _checked_file(page, tar_path, sha256, token, access)
    drive = drive_put(page, tar_path, sha256, size, which, runner)["drive"]
    body = json.dumps({"drive": drive, "sha256": sha256, "size": size}).encode()
    return _retrying(lambda: _try_post(site, page, body, token, connect, timeout, kind, access), retry_waits, sleep)


def upload_put(site: str, page: str, tar_path: Path, sha256: str, token: str, *, connect=http.client.HTTPSConnection,
               timeout: float = UPLOAD_TIMEOUT_SECONDS, kind: Kind = WEB, access: str | None = None,
               retry_waits: tuple[float, ...] = RETRY_WAIT_SECONDS, sleep=time.sleep) -> dict:
    """The older upload, unused by the publishers: sends `tar_path` itself to `<site>/api/v1/builds/<page>` (an APK, `kind=APP`, to
    `/api/v1/apps/<page>`) and returns the site's JSON answer of a 200. `connect(site, timeout=timeout)`
    makes the connection (a test hands a plain one to a local server). The body is streamed from the file with a known Content-Length,
    never chunked; a redirect is not followed, so the token goes only to `site`. Any other status is an UploadError with the status and
    the site's `detail`. `access` (`open`, `approved` or `owner`) goes as `X-Expected-Access`: the site refuses (422) a page whose rule differs, so a
    closed app never lands on an open page by a mistake of either side.
    A 502, 503 or 504 and a connection that cannot be made or broke are tried again, each time from the first byte on a new connection,
    after each of `retry_waits` seconds (`sleep(seconds)` waits; `()` means one try only); the error of the last try is raised, with the
    number of tries. What `upload` ends at once on ends here at once too."""
    tar_path, size = _checked_file(page, tar_path, sha256, token, access)
    return _retrying(lambda: _try_upload(site, page, tar_path, size, sha256, token, connect, timeout, kind, access), retry_waits, sleep)


def _connect(connection: http.client.HTTPConnection, site: str) -> None:
    """Makes the connection, the TLS handshake included, as a step of its own: a failure here is never one of sending, a timeout
    neither."""
    try:
        connection.connect()
    except OSError as error:
        text = f"cannot connect to {site}: {_error_text(error)}"
        # Neither a certificate that is refused nor a name that does not exist gets better by waiting
        if isinstance(error, ssl.SSLCertVerificationError) or (isinstance(error, socket.gaierror) and error.errno == socket.EAI_NONAME):
            raise UploadError(text) from None
        raise RetryableUploadError(text) from None


def _exchange(connection: http.client.HTTPConnection, site: str, token: str, timeout: float, send) -> tuple[int, bytes, bool]:
    """Connects, runs `send()`, which writes the request and returns whether all of the body went, and reads the site's answer: the
    status, the body and that flag."""
    _connect(connection, site)
    try:
        sent_all = send()
    except OSError as error:
        if _is_socket_timeout(error):
            raise UploadError(f"sending to {site} stopped: no progress within {timeout:g} s") from None
        # The site may have answered before the body ended (401, 409 and 413 do) and closed: that answer says why, a broken pipe
        # does not. Socket readability is no sign of an answer: TLS 1.3 sends session tickets after the handshake.
        try:
            status, body = _answer(connection, site, token, timeout)
        except UploadError:
            raise RetryableUploadError(f"the connection to {site} broke while sending: {_error_text(error)}") from None
        raise _refused(status, body, token) from None
    status, body = _answer(connection, site, token, timeout)
    return status, body, sent_all


def _json_object(body: bytes) -> dict:
    try:
        answer = json.loads(body)
    except ValueError:
        answer = None
    if not isinstance(answer, dict):
        raise UploadError("the site answered 200 with something that is no JSON object")
    return answer


def _try_post(site: str, page: str, body: bytes, token: str, connect, timeout: float, kind: Kind, access: str | None) -> dict:
    """One try of `upload` on its own connection."""
    connection = connect(site, timeout=timeout)
    try:
        def send() -> bool:
            connection.putrequest("POST", kind.path + page + DRIVE_SUFFIX)
            connection.putheader("Authorization", f"Bearer {token}")
            connection.putheader("Content-Type", JSON_TYPE)
            connection.putheader("Content-Length", str(len(body)))
            if access is not None:
                connection.putheader(EXPECTED_ACCESS_HEADER, access)
            connection.endheaders(body)
            return True

        status, answer, _ = _exchange(connection, site, token, timeout, send)
        if status != 200:
            raise _refused(status, answer, token)
        return _json_object(answer)
    finally:
        connection.close()


def _try_upload(site: str, page: str, tar_path: Path, size: int, sha256: str, token: str, connect, timeout: float, kind: Kind,
                access: str | None) -> dict:
    """One try of `upload_put` on its own connection."""
    connection = connect(site, timeout=timeout)
    try:
        def send() -> bool:
            connection.putrequest("PUT", kind.path + page)
            connection.putheader("Authorization", f"Bearer {token}")
            connection.putheader("Content-Type", kind.content_type)
            connection.putheader("Content-Length", str(size))
            connection.putheader("X-Content-Sha256", sha256)
            if access is not None:
                connection.putheader(EXPECTED_ACCESS_HEADER, access)
            connection.endheaders()
            sent = 0
            with tar_path.open("rb") as handle:
                while sent < size:
                    piece = handle.read(PIECE_BYTES)
                    if not piece:
                        break
                    connection.send(piece)
                    sent += len(piece)
            return sent == size

        status, body, sent_all = _exchange(connection, site, token, timeout, send)
        if status != 200:
            raise _refused(status, body, token)
        if not sent_all:
            raise UploadError(f"the site answered 200 before the whole {kind.what} was sent: {_detail(body, token)}")
        return _json_object(body)
    finally:
        connection.close()
