#!/usr/bin/env python3
"""
BagiEngine Meta-Generator CLI

Command-line tool for generating reflection code from C++ headers.
Called by CMake during the configure step.

Usage:
    python meta_generator.py --source-dir src/Modules/BECore/Logger \\
                             --output-dir build/Generated \\
                             --cache-dir build \\
                             --include-dir src/Modules

Features:
    - Incremental generation (only re-parses changed files via SHA-256 hash)
    - Fast regex-based parsing (no external dependencies)
    - Factory and enum generation for FACTORY_BASE classes
"""

import argparse
import json
import re
import sys
import time
from pathlib import Path
from typing import List, Set

# Add parent directory to path for imports
sys.path.insert(0, str(Path(__file__).parent))

from core.cache import MetadataCache
from core.parser import create_parser
from core.generator import CodeGenerator, compute_enum_type_name

_RE_CORE_ENUM = re.compile(r'\bCORE_ENUM\s*\(\s*(\w+)')
# `#include <Generated/Foo.gen.hpp>` (or in quotes; the line may sit behind an #if)
_RE_GEN_INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*[<"](?:[\w./-]*/)?Generated/(\w+)\.gen\.hpp[>"]', re.MULTILINE)
SOURCE_EXTENSIONS = ('.cpp', '.cc', '.cxx', '.mm')
_RE_IDENTIFIER = re.compile(r'[A-Za-z_]\w*')


def scan_headers(source_dirs: List[Path], extensions: List[str] = None) -> List[Path]:
    """Scan directories for header files."""
    if extensions is None:
        extensions = ['.h', '.hpp', '.hxx']

    headers: List[Path] = []

    for source_dir in source_dirs:
        if not source_dir.exists():
            continue
        for ext in extensions:
            headers.extend(source_dir.rglob(f'*{ext}'))

    return headers


def collect_known_enums(dirs: List[Path]) -> Set[str]:
    """Pre-scan all headers for CORE_ENUM(Name, ...) and return enum type names."""
    enums: Set[str] = set()
    for d in dirs:
        if not d.exists():
            continue
        for ext in ('.h', '.hpp', '.hxx'):
            for path in d.rglob(f'*{ext}'):
                try:
                    text = path.read_text(encoding='utf-8')
                except Exception:
                    continue
                for m in _RE_CORE_ENUM.finditer(text):
                    enums.add(m.group(1))
    return enums


def load_target_config(target: str, project_root: Path):
    """Load one entry of reflection_targets.json, or print an error and return None."""
    config_path = Path(__file__).parent / "reflection_targets.json"
    if not config_path.exists():
        print(f"ERROR: Reflection targets config not found: {config_path}", file=sys.stderr)
        return None
    with open(config_path, encoding='utf-8') as f:
        targets_config = json.load(f)
    if target not in targets_config:
        print(f"ERROR: Unknown target '{target}' in reflection_targets.json. Known: {list(targets_config.keys())}", file=sys.stderr)
        return None
    return targets_config[target]


def find_owned_files(cache: MetadataCache, owned_dirs: List[Path]) -> Set[str]:
    """The cached paths that lie inside one of *owned_dirs*, links and `..` resolved on both sides.

    `resolve()` asks the file system, which is what makes a configure with nothing changed slow:
    call this once per run and hand the set on, never resolve inside a loop over files and directories.
    """
    roots = [d.resolve() for d in owned_dirs]
    owned: Set[str] = set()
    for cached_path in cache.files:
        resolved = Path(cached_path).resolve()
        if any(resolved.is_relative_to(root) for root in roots):
            owned.add(cached_path)
    return owned


def collect_generated_includes(search_dirs: List[Path]) -> Set[str]:
    """The stems X of every `Generated/X.gen.hpp` that a source file under *search_dirs* includes.

    Computed on every run from the files themselves, never cached with a header: an edit of a
    `.cpp` changes the answer for a header that did not change.
    """
    roots = sorted({d.resolve() for d in search_dirs if d.exists()})
    roots = [d for d in roots if not any(other != d and d.is_relative_to(other) for other in roots)]
    included: Set[str] = set()
    for root in roots:
        for ext in SOURCE_EXTENSIONS:
            for path in root.rglob(f'*{ext}'):
                try:
                    text = path.read_text(encoding='utf-8', errors='replace')
                except OSError:
                    continue
                if 'gen.hpp' in text:
                    included.update(_RE_GEN_INCLUDE.findall(text))
    return included


def collect_warning_lines(cache: MetadataCache, owned: Set[str], known_enums: Set[str],
                          generated_includes: Set[str]) -> List[str]:
    """`path:line: warning: reflection: ...` for the *owned* cached files, sorted by path and line.

    Besides the warnings the parser stored, a `FACTORY_BASE` whose generated enum
    (`compute_enum_type_name`) has the name of an enum found in the sources by the pre-scan is
    reported: the generated and the handwritten declaration would disagree. A header with
    reflected classes whose `Generated/<Stem>.gen.hpp` is not in *generated_includes* is reported
    too: `Serialize` and `Deserialize` are declared by the macro and defined only there.
    """
    entries = []
    for cached_path, meta in cache.files.items():
        if cached_path not in owned:
            continue
        for w in meta.warnings:
            entries.append((cached_path, w.line, w.message))
        if meta.classes and Path(cached_path).stem not in generated_includes:
            first = meta.classes[0]
            names = ', '.join(cls.name for cls in meta.classes)
            entries.append((cached_path, first.marker_line or first.line, (
                f"{Path(cached_path).stem}.gen.hpp is included by no .cpp of this target; "
                f"Serialize / Deserialize of {names} are never defined (link error)")))
        for cls in meta.classes:
            enum_name = compute_enum_type_name(cls.name)
            if cls.is_factory_base and enum_name in known_enums:
                entries.append((cached_path, cls.line, (
                    f"FACTORY_BASE '{cls.name}' generates the enum '{enum_name}', which a CORE_ENUM "
                    f"in the sources already declares")))
    entries.sort()
    return [f"{path}:{line}: warning: reflection: {message}" for path, line, message in entries]


def collect_purpose_errors(cache: MetadataCache, owned: Set[str]) -> List[str]:
    """`path:line: error: reflection: ...` for each field whose type names a class of a conflicting purpose.

    A class of purpose P conflicts with a class of purpose Q when Q is not `common` and either Q differs
    from P or P is `common` (so `common` data never drags a part's types into every part). A type names a
    class by any identifier in it (`Vector<B>`, `Optional<B>`, `ns::B`); a name that is no class or that
    several classes of the run share is not checked. Works on the cached class data, so a file that was
    not parsed again is checked too.
    """
    by_name = {}
    ambiguous = set()
    for cls in cache.get_all_classes():
        if cls.name in by_name:
            ambiguous.add(cls.name)
        by_name[cls.name] = cls

    entries = set()
    for cached_path, meta in cache.files.items():
        if cached_path not in owned:
            continue
        for cls in meta.classes:
            for fld in cls.fields:
                for name in _RE_IDENTIFIER.findall(fld.type_name):
                    target = by_name.get(name)
                    if target is None or name in ambiguous or target.purpose == "common" or target.purpose == cls.purpose:
                        continue
                    entries.add((cached_path, cls.line, (
                        f"'{cls.name}' (purpose {cls.purpose}) has a field of type '{name}' "
                        f"(purpose {target.purpose})")))
    return [f"{path}:{line}: error: reflection: {message}" for path, line, message in sorted(entries)]


def collect_command_errors(cache: MetadataCache, owned: Set[str]) -> List[str]:
    """`path:line: error: reflection: ...` for the BE_EDITOR_COMMAND markers of the *owned* files.

    A marker the parser could not read (its `error`), an id declared twice in the owned files and a
    constant name declared twice in one file. A duplicate is reported at the later declaration. Works on
    the cached data, so a file that was not parsed again is checked too.
    """
    declaring = [(cached_path, meta) for cached_path, meta in sorted(cache.files.items())
                 if meta.commands and cached_path in owned]
    entries = set()
    first_of_id = {}
    for cached_path, meta in declaring:
        names = set()
        for command in meta.commands:
            if command.error:
                entries.add((cached_path, command.line, command.error))
                continue
            if command.name in names:
                entries.add((cached_path, command.line, f"BE_EDITOR_COMMAND '{command.name}' is declared twice in this file"))
            names.add(command.name)
            earlier = first_of_id.setdefault(command.id, (cached_path, command.line))
            if earlier != (cached_path, command.line):
                entries.add((cached_path, command.line, (
                    f"BE_EDITOR_COMMAND id \"{command.id}\" is already declared at {Path(earlier[0]).name}:{earlier[1]}")))
    return [f"{path}:{line}: error: reflection: {message}" for path, line, message in sorted(entries)]


def main() -> int:
    """Main entry point for CLI."""
    parser = argparse.ArgumentParser(
        description='BagiEngine Meta-Generator - Reflection code generator',
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""
Examples:
  # Basic usage
  python meta_generator.py --source-dir src/Modules/BECore/Logger \\
                           --output-dir build/Generated \\
                           --cache-dir build

  # Multiple source directories with scan dirs for factory generation
  python meta_generator.py --source-dir src/Modules/BECore/Logger \\
                           --source-dir src/Modules/BECore/Widgets \\
                           --scan-dir src/Widgets \\
                           --output-dir build/Generated \\
                           --cache-dir build \\
                           --include-dir src/Modules

  # Use config for target (CMake mode)
  python meta_generator.py --target BECoreModule --project-root . \\
                           --output-dir build/Generated --cache-dir build
"""
    )

    parser.add_argument(
        '--target', '-t',
        help='Target name from reflection_targets.json (when set, source/scan/include dirs are loaded from config)'
    )

    parser.add_argument(
        '--project-root',
        help='Project root for resolving relative paths in reflection_targets.json (used with --target)'
    )

    parser.add_argument(
        '--source-dir', '-s',
        action='append',
        dest='source_dirs',
        default=[],
        help='Source directory to scan for headers (can be specified multiple times; not used with --target)'
    )

    parser.add_argument(
        '--output-dir', '-o',
        required=True,
        help='Output directory for generated files'
    )

    parser.add_argument(
        '--cache-dir', '-c',
        required=True,
        help='Directory for metadata cache file'
    )

    parser.add_argument(
        '--settings',
        help='(Ignored, kept for backwards compatibility)'
    )

    parser.add_argument(
        '--include-dir', '-I',
        action='append',
        dest='include_dirs',
        default=[],
        help='Include directory for computing include paths (can be specified multiple times)'
    )

    parser.add_argument(
        '--scan-dir', '-S',
        action='append',
        dest='scan_dirs',
        default=[],
        help='Additional directory to scan for derived classes (factory generation)'
    )

    parser.add_argument(
        '--reference-dir',
        action='append',
        dest='reference_dirs',
        default=[],
        help='Directory parsed only for class/enum information (factory bases, parents), '
             'never generated. Used when this target builds on classes owned by another target'
    )

    parser.add_argument(
        '--reference-target',
        help='Target name from reflection_targets.json whose source/scan dirs are used as reference dirs '
             'and whose include dirs are appended to --include-dir (paths resolved against --project-root)'
    )

    parser.add_argument(
        '--manifest',
        help='Write the list of .gen.hpp files owned by this run (all source/scan dirs, not only the '
             'regenerated ones) to this file, one path per line'
    )

    parser.add_argument(
        '--force', '-f',
        action='store_true',
        help='Force full rescan (ignore cache)'
    )

    parser.add_argument(
        '--warnings-as-errors',
        action='store_true',
        help='Exit with 1 when any reflection marker was skipped (a warning is printed for each); '
             'without it warnings never change the exit code'
    )

    parser.add_argument(
        '--verbose', '-v',
        action='store_true',
        help='Enable verbose output'
    )

    parser.add_argument(
        '--quiet', '-q',
        action='store_true',
        help='Suppress all output except errors'
    )

    args = parser.parse_args()

    output_dir = Path(args.output_dir)
    cache_dir = Path(args.cache_dir)

    project_root = Path(args.project_root).resolve() if args.project_root else Path.cwd()

    # Load dirs from config when --target is set
    if args.target:
        if args.source_dirs or args.scan_dirs or args.include_dirs:
            print("Warning: --source-dir/--scan-dir/--include-dir are ignored when --target is set", file=sys.stderr)
        cfg = load_target_config(args.target, project_root)
        if cfg is None:
            return 1
        source_dirs = [project_root / d for d in cfg.get("source_dirs", [])]
        scan_dirs = [project_root / d for d in cfg.get("scan_dirs", [])]
        include_dirs = [str(project_root / d) for d in cfg.get("include_dirs", [])]
    else:
        if not args.source_dirs:
            parser.error("Either --target or at least one --source-dir is required")
        source_dirs = [Path(d) for d in args.source_dirs]
        include_dirs = list(args.include_dirs)
        scan_dirs = [Path(d) for d in args.scan_dirs] if args.scan_dirs else source_dirs

    reference_dirs = [Path(d) for d in args.reference_dirs]
    if args.reference_target:
        ref_cfg = load_target_config(args.reference_target, project_root)
        if ref_cfg is None:
            return 1
        reference_dirs += [project_root / d for d in ref_cfg.get("source_dirs", []) + ref_cfg.get("scan_dirs", [])]
        include_dirs += [str(project_root / d) for d in ref_cfg.get("include_dirs", [])]

    def log(msg: str):
        if not args.quiet:
            print(msg)

    def verbose_log(msg: str):
        if args.verbose and not args.quiet:
            print(msg)

    # Pre-scan for CORE_ENUM types across all dirs
    all_scan_dirs = list(set(source_dirs + scan_dirs + reference_dirs))
    known_enums = collect_known_enums(all_scan_dirs)
    verbose_log(f"Known enums ({len(known_enums)}): {sorted(known_enums)}")

    # Load cache
    cache_path = cache_dir / "metadata_cache.json"
    cache = MetadataCache(cache_path)
    t0_load = time.perf_counter()
    cache_loaded = cache.load()
    cache_load_elapsed = time.perf_counter() - t0_load
    if args.verbose and not args.quiet:
        log(f"Cache load: {cache_load_elapsed:.2f} s")
    if cache_loaded:
        stats = cache.get_statistics()
        verbose_log(f"Loaded cache: {stats['files']} files, {stats['classes']} classes")
    else:
        verbose_log("No cache found, starting fresh")

    # Create parser (regex-based, no external dependencies)
    cpp_parser = create_parser(include_dirs, known_enums)
    verbose_log("Using regex parser")

    # Create generator
    generator = CodeGenerator(output_dir=output_dir)

    # Get files to process
    all_headers = scan_headers(source_dirs)

    def needs_processing(file_path: Path) -> bool:
        """Changed since the last run, or a header with reflected content whose .gen.hpp is gone.

        The cache hash never looks at the output, so a cleaned Generated/ folder would otherwise
        stay empty until the cache is deleted too.
        """
        if cache.is_file_changed(file_path):
            return True
        classes, enums = cache.get_file_data(file_path)
        return bool(classes or enums or cache.get_file_commands(file_path)) and not (output_dir / (file_path.stem + ".gen.hpp")).exists()

    if args.force:
        files_to_process = all_headers
        log(f"Force mode: processing all {len(files_to_process)} files")
    else:
        files_to_process = [path for path in all_headers if needs_processing(path)]
        if files_to_process:
            log(f"Processing {len(files_to_process)} changed files")
        else:
            log("All files up to date")

    # Pass 1: parse all files and update cache.
    # Parsing is done first for ALL files so that factory base information is
    # complete before any code generation begins.
    processed_count = 0
    generated_count = 0
    error_count = 0

    files_to_generate: List[Path] = []
    # A header in both source_dirs and scan_dirs (scan_dirs defaults to source_dirs) is parsed once,
    # also when it fails: its error is printed once.
    attempted: Set[Path] = set()

    for file_path in files_to_process:
        resolved = file_path.resolve()
        if resolved in attempted:
            continue
        attempted.add(resolved)
        verbose_log(f"  Parsing: {file_path.name}")
        try:
            classes, enums = cpp_parser.parse_file(file_path)
            cache.update_file(file_path, classes, enums, cpp_parser.last_warnings, cpp_parser.last_commands)
            processed_count += 1
            if classes or enums or cpp_parser.last_commands:
                files_to_generate.append(file_path)
                for cls in classes:
                    if cls.is_factory_base:
                        verbose_log(f"    Found factory base: {cls.name}")
        except Exception as e:
            error_count += 1
            if not args.quiet:
                print(f"Error processing {file_path}: {e}", file=sys.stderr)

    # Reference headers belong to another target: parse them so factory bases, parents and
    # CORE_ENUMs are known, but never queue them for generation.
    if reference_dirs:
        reference_files = scan_headers(reference_dirs) if args.force else cache.get_outdated_files(reference_dirs)
        verbose_log(f"Parsing {len(reference_files)} reference files")
        for file_path in reference_files:
            try:
                classes, enums = cpp_parser.parse_file(file_path)
                cache.update_file(file_path, classes, enums, cpp_parser.last_warnings, cpp_parser.last_commands)
            except Exception as e:
                error_count += 1
                if not args.quiet:
                    print(f"Error processing reference {file_path}: {e}", file=sys.stderr)

    if scan_dirs:
        verbose_log("Scanning for derived classes...")
        scan_headers_list = scan_headers(scan_dirs)
        for file_path in scan_headers_list:
            # Decided as for source_dirs; --force covers the scan-only folders too.
            resolved = file_path.resolve()
            if resolved in attempted:
                continue
            if args.force or needs_processing(file_path):
                attempted.add(resolved)
                verbose_log(f"  Parsing: {file_path.name}")
                try:
                    classes, enums = cpp_parser.parse_file(file_path)
                    cache.update_file(file_path, classes, enums, cpp_parser.last_warnings, cpp_parser.last_commands)
                    if classes or enums or cpp_parser.last_commands:
                        files_to_generate.append(file_path)
                except Exception as e:
                    error_count += 1
                    if not args.quiet:
                        print(f"Error processing {file_path}: {e}", file=sys.stderr)

    # After all parsing: build the complete factory-base picture once.
    all_classes = cache.get_all_classes()
    factory_bases = generator.build_factory_bases(all_classes, include_dirs)
    if factory_bases:
        verbose_log(f"Factory bases found: {[fb.name for fb in factory_bases]}")

    # Pass 2: generate code for all files that had reflected content.
    for file_path in files_to_generate:
        classes, enums = cache.get_file_data(file_path)
        try:
            output_path = generator.generate_reflection(
                classes, enums, file_path, include_dirs, all_classes, factory_bases,
                cache.get_file_commands(file_path),
            )
            if output_path:
                generated_count += 1
                verbose_log(f"    Generated: {output_path.name}")
        except Exception as e:
            error_count += 1
            if not args.quiet:
                print(f"Error generating {file_path}: {e}", file=sys.stderr)

    # Cleanup deleted files from cache
    scanned_dirs = source_dirs + scan_dirs + reference_dirs
    existing_files_in_scanned_dirs = set(scan_headers(scanned_dirs))

    resolved_scanned_dirs = [scan_dir.resolve() for scan_dir in scanned_dirs]

    to_remove = []
    for cached_path in cache.files.keys():
        cached_path_obj = Path(cached_path)
        for scan_dir in resolved_scanned_dirs:
            try:
                cached_path_obj.relative_to(scan_dir)
                if cached_path_obj not in existing_files_in_scanned_dirs and \
                   Path(cached_path) not in existing_files_in_scanned_dirs:
                    to_remove.append(cached_path)
                break
            except ValueError:
                continue

    for path in to_remove:
        cache.remove_file(Path(path))

    if to_remove:
        verbose_log(f"Removed {len(to_remove)} deleted files from cache")

    # Warnings: every marker the parser skipped, from the cache too (an unchanged file is not
    # parsed again, but its warnings stay). Reference dirs belong to another target's run.
    owned_dirs = source_dirs + scan_dirs
    owned = find_owned_files(cache, owned_dirs)
    # The `.cpp` that defines a class's Serialize / Deserialize may sit beside the header or in a
    # folder the target's headers are reached through (its include dirs): a test target includes
    # the .gen.hpp of a probe header from its own folder. A `.cpp` anywhere else does not count.
    generated_includes = collect_generated_includes(owned_dirs + [Path(d) for d in include_dirs])
    warning_lines = collect_warning_lines(cache, owned, known_enums, generated_includes)
    if not args.quiet:
        for line in warning_lines:
            print(line, file=sys.stderr)

    # A field of a type of another part: an error of the class, from the cache like the warnings.
    purpose_errors = collect_purpose_errors(cache, owned)
    for line in purpose_errors:
        print(line, file=sys.stderr)

    # A command marker the generator cannot use: an error, as for the purposes (the configure stops)
    command_errors = collect_command_errors(cache, owned)
    for line in command_errors:
        print(line, file=sys.stderr)

    # Manifest: every .gen.hpp this run owns, including files that were up to date
    if args.manifest:
        outputs = set()
        for cached_path, meta in cache.files.items():
            if not (meta.classes or meta.enums or meta.commands):
                continue
            if cached_path in owned:
                outputs.add(str(output_dir / (Path(cached_path).stem + ".gen.hpp")))
        manifest_path = Path(args.manifest)
        manifest_path.parent.mkdir(parents=True, exist_ok=True)
        manifest_path.write_text("\n".join(sorted(outputs)) + "\n", encoding="utf-8")
        verbose_log(f"Manifest: {len(outputs)} files -> {manifest_path}")

    # Save cache
    t0_save = time.perf_counter()
    cache.save()
    cache_save_elapsed = time.perf_counter() - t0_save
    if args.verbose and not args.quiet:
        log(f"Cache save (serialization): {cache_save_elapsed:.2f} s")
    verbose_log(f"Cache saved to {cache_path}")

    # Summary
    if not args.quiet:
        stats = cache.get_statistics()
        log(f"Done: {processed_count} files processed, {generated_count} files generated, "
            f"{len(warning_lines)} reflection warnings")
        if error_count > 0:
            log(f"  Errors: {error_count}")
        verbose_log(f"  Cache: {stats['files']} files, {stats['classes']} classes, {stats['enums']} enums")
        log(f"  Cache load: {cache_load_elapsed:.2f} s | Cache save (serialization): {cache_save_elapsed:.2f} s")

    if error_count > 0 or purpose_errors or command_errors:
        return 1
    if args.warnings_as_errors and warning_lines:
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
