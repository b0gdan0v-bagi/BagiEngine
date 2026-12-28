# Tests of kinds the engine did not have, and the six faults they found

- Version: 1.89.18
- Entry: tests-kinds-missing
- Date: 2026-12-28
- Bump: patch

## Changed
- Control API: `job_cancel` of a job whose run was replaced by a newer one no longer cancels the newer run, which may be a person's.
- Room client: a late refusal of a request from the room just left no longer ends the wait for the answer to a new join.
- Editor: an edit of a bindings `document` and of a canvas `elements` list in the inspector takes effect at once.
- Scripts: an `__index` that runs while the engine looks for `stop`, or for `save` and `restore` of a state dump, may not edit the tree, as those hooks may not.
- Animation: `Timeline::GetTime()` of a very long endless run is at most the largest float, never infinity.
- Tests: random operation sequences against jobs, edit groups, rooms, music, resources and world streaming; full disks, damaged and hostile projects, limits and numbers; checks that a feature turned off gives its resources back.
- Checks: the new ctest `BagiComponentRules` asks of every engine component how the inspector and the state dump see it, and whether its script methods edit the tree (`CI/scripts/check_component_rules.py`).
