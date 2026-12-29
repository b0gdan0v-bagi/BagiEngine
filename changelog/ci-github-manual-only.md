# CI: the GitHub workflows start by hand only

- Version: 1.92.3
- Entry: ci-github-manual-only
- Date: 2026-12-28
- Bump: patch

## Changed
- `.github/workflows/macos.yml` and `windows.yml` start by hand only (`workflow_dispatch`), no longer on a push to `main` or a pull request; `README.md` shows no badges of them.
