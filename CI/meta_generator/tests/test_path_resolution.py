"""Path resolution is a file system call; a run over an unchanged tree must not repeat it for every file and directory."""

from pathlib import Path


def resolve_calls(run_cli, root: Path, monkeypatch, headers: int, directories: int) -> int:
    """The `Path.resolve` calls of an unchanged run; the headers lie in the last directory, so a search visits every one."""
    scanned = [root / f"dir{index}" for index in range(directories)]
    for directory in scanned:
        directory.mkdir(parents=True)
    for index in range(headers):
        (scanned[-1] / f"Type{index}.h").write_text(f"struct Type{index} {{\n BE_CLASS(Type{index})\n}};\n", encoding="utf-8")
    extra = [part for directory in scanned for part in ("--scan-dir", str(directory))]
    # each case has its own cache: run_cli shares one per test, and the files of the other cases would be counted
    extra += ["--manifest", str(root / "manifest.txt"), "--cache-dir", str(root / "cache"), "--output-dir", str(root / "out")]
    source = root / "source"
    source.mkdir()
    run_cli(source, *extra)

    calls = 0
    resolve = Path.resolve

    def counting(path, *args, **kwargs):
        nonlocal calls
        calls += 1
        return resolve(path, *args, **kwargs)

    with monkeypatch.context() as patch:
        patch.setattr(Path, "resolve", counting)
        code, out, _ = run_cli(source, *extra)
    assert code == 0 and "All files up to date" in out
    assert len((root / "manifest.txt").read_text(encoding="utf-8").split()) == headers
    return calls


def test_the_resolve_calls_do_not_grow_with_files_times_directories(run_cli, tmp_path, monkeypatch):
    def calls(name: str, headers: int, directories: int) -> int:
        return resolve_calls(run_cli, tmp_path / name, monkeypatch, headers, directories)

    added_by_directories_few_files = calls("a", 2, 6) - calls("b", 2, 1)
    added_by_directories_many_files = calls("c", 12, 6) - calls("d", 12, 1)
    assert added_by_directories_many_files == added_by_directories_few_files
