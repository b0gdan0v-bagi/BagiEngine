# Publish to the site fails when the site is being deployed: an upload answered with 502 is not tried again

- Version: 0.45.2
- Entry: site-upload-retry
- Date: 2026-12-09
- Bump: patch

## Changed
- `tools/web/site_upload.py` tries an upload again when the site answers 502, 503 or 504 or the connection breaks (DNS, TLS, a reset), over about two minutes (5, 10, 20, 40, 45 s); another 4xx fails at once. A publish made while the site is being deployed waits for it instead of failing. Adapt: nothing; a 503 that means a missing token now waits about two minutes before it fails.
