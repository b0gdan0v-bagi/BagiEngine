# Art generation CI: the subject comes from a file, and the pipeline block adds the todo line

- Version: 0.46.2
- Entry: artgen-ci-subject-file
- Date: 2026-12-11
- Bump: patch

## Added
- `ci_generate.py --subject-file FILE`: the subject of a CI art run is read from a file.
- `artgen.py pipeline --todo-tag TAG`: the generated `[pipelines.artgen]` block carries the todo line for its tag, and `pipeline --check` accepts that form.
