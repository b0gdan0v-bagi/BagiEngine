# Builds

The editor's side of `bagi-ci`, the program that keeps a person's sent builds (it is not part of the engine; the engine names no address and no token: the program holds both). No ImGui. The person installs it and signs it in.

- **Finding it** (`BagiCi.h`): `BAGI_CI`, when set, is the path of the program (no file there: no program); else `PATH` and the usual install folders. Looked for once per run. It is the one lookup, of the projects and of the export's upload (`Export/Upload`). A test uses `SetBagiCiForTests`; `BagiEngineTests` sets "no program" for the whole program and nothing brings the lookup back. No test and no smoke runs the real program.
- **Commands:** `builds --kind project --json` and `get --into=<folder> --build=<id> -- <project>`. `<folder>` must not exist and its parent must: the program downloads beside it and renames at the end, so no half project is ever seen.
- **Answers:** one line of JSON on standard output, `{"ok", "error"?, ...}` with exit 0 or 1; a failure before that (exit 2) says why in the last line of standard error. The text is untrusted: a wrong shape is refused whole with a sentence.
- **Progress:** lines `[k/n] <name> <percent>%` on standard error. Only the numbers are read, since the name may be garbled by a Windows code page.
- **Running** (`BagiCiRunner.h`): one command per runner, polled, never blocking. Only its end wakes a sleeping loop, so whoever shows the progress keeps drawing while the command runs. A cancel on POSIX lets the program clean up; on Windows it is killed and may leave a `.bagi-get-*` folder beside the target.
