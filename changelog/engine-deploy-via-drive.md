# Web deploy: the site upload goes through the Google Drive

- Version: 0.52.3
- Entry: engine-deploy-via-drive
- Date: 2026-12-16
- Bump: patch

## Changed
- `tools/web` uploads a site page's package with `bagi-ci drive put` and then sends a JSON POST naming the Drive file; the old direct PUT stays as `upload_put`. The publishers look for `bagi-ci` before the build and the gate, and their lines say Drive and POST. Adapt: a machine that deploys a site page needs `bagi-ci` on its PATH.
