# Tests: the Python tool suites of artgen, export, mobile and CI/scripts are green on Windows

- Version: 1.75.1
- Entry: tests-python-windows-red
- Date: 2026-12-26
- Bump: patch

## Changed
- `artgen_stock.py` and the notices of an Android build print and write paths with `/` on Windows too.
- The `windows-tests` pipeline runs the pytest suites of `artgen`, `export`, `mobile` and `CI/scripts` after ctest, through `CI/scripts/run_python_suites.py`; one red suite does not hide the others.
