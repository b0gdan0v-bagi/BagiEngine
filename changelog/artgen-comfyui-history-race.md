# Artgen: a ComfyUI picture is lost to a race with /history, and one failed picture loses the whole CI run

- Version: 0.49.15
- Entry: artgen-comfyui-history-race
- Date: 2026-12-14
- Bump: patch

## Changed
- Artgen's ComfyUI client waits for the `/history` entry of a prompt after the success message instead of reading it once, so a picture ComfyUI made is no longer lost with "ComfyUI finished without an output file". Adapt: nothing.
- The CI step `ci_generate.py` makes a failed picture again (`ATTEMPTS` in all), then leaves it out with a `warning:` line; `MAX_LOST_IN_A_ROW` lost in a row or an error of a later service run ends the run early. A run that made any picture exits 0 and hands them on; exit 1 only when it made none. Adapt: a pipeline that relied on a failed picture failing the whole run reads the run's last lines for what is missing.
