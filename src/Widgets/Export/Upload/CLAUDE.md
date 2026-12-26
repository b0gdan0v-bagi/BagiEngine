# Export/Upload

A send of export folders to the person's own builds, by the program `bagi-ci` found on the computer (`ExportUpload.{h,cpp}`, no ImGui). The engine names no address, token or service: the program is set up and signed in by the person, outside the editor. **No test runs the real program**: the launcher's tests use a stand-in script, the model's a fake launcher.

## The program's contract

- `bagi-ci put [--name N] [--engine-version V] <export folder>...`; a folder is one with `bagi-package.txt` and one `.apk`, `.zip` or `.ipa`, as every project export is. It reads no standard input.
- Standard error: progress lines `[k/n] <file name> <percent>%` (the name may hold spaces) and messages.
- Standard output: one line of JSON at the end, `{"ok": bool, "error"?: text, "builds": [{"path", "status": "sent" | "already" | "failed", "error"?}], "page": url | null}`. `builds` is in the order of the folders and may be shorter.
- Exit 0: all there. 1: something failed or was stopped, with the JSON. 2: no JSON, the reason is the last line of standard error.
- SIGTERM ends it cleanly, with JSON whose error is `stopped`. On Windows a cancel kills it at once, so there is none.

## The process

- It runs over `ChildProcess` with `errorLines`, not as the export script's process: the report has to be told apart from the messages, and both have to be read while it runs, which a file the two streams share cannot give. The lines reach the log only through `Poll`.
- Destroying a running send waits for its end, at most about the kill grace, which is why it is the short one of `ChildProcess` and not the export's.
