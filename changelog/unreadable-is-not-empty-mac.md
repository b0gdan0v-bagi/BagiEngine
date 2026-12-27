# A script store that cannot be read is not written over, and a telemetry refusal is kept

- Version: 1.87.1
- Entry: unreadable-is-not-empty-mac
- Date: 2026-12-27
- Bump: patch

## Changed
- Script values (`ScriptStore`): a file that another program holds is waited for up to a second and is never written over unread; once it reads, its values are merged under those of the run.
- Script values: a damaged file is renamed to `<slot>.save.refused` before the first write instead of being lost.
- Telemetry: an answer to the consent question that could not be stored is written again, and a stored consent that was taken back does not return at the next launch.
