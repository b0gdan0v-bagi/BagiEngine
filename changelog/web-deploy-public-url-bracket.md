# Web deploy: an editor service whose PUBLIC_URL is a malformed https://[...] passes the access check on the venv's Python

- Version: 0.45.24
- Entry: web-deploy-public-url-bracket
- Date: 2026-12-10
- Bump: patch

## Changed
- `tools/web/serve.py`: the host of `PUBLIC_URL` is checked explicitly (`public_host_is_valid`) instead of relying on `urlsplit` raising, so a bracketed host that is not IPv6, user info, an empty host, a bad port or a fragment is refused on any Python, the venv's 3.10 included; the host check is a strict allow-list (no trailing-dot, underscore or IDN host). Adapt: a game whose editor service sets such a `PUBLIC_URL` writes a plain `https://host[:port]` address.
