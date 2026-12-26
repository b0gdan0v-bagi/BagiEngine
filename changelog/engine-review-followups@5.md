# Review follow-ups: defects of the tools and CI

- Version: 1.29.1
- Entry: engine-review-followups
- Merge: 5
- Date: 2026-12-24
- Bump: patch

## Added
- `/qa` reports an app that ends with a non-zero code, that has to be killed, or that prints a ThreadSanitizer finding.

## Changed
- `workMs` of `headless_frames.py` leaves out the wait for the window's next picture, so a windowed GPU run reads lower than its old baseline.
- An upload to the site stops at once on a certificate error or an unknown host name.
- An arena run of cases counts its speed in `case plays/s`.
- Fixes in the export, web publish, alltests, art generation, arena, control session, web edit, new app and remote agent tools, and clearer texts for an agent when a call is refused.
