# Generate reads a project's reference pictures only from inside the project

- Version: 1.92.7
- Entry: artgen-preset-picture-outside-project
- Date: 2026-12-28
- Bump: patch

## Changed
- Generate: a reference picture named by a preset, by a draft of the form or by a set read from disk is read only from inside the app. A picture picked in the Reference slot, or named by a request of the control API or the command line, may still be anywhere.
- Save and `artgen_save_preset` refuse a preset whose reference picture is outside the app and name the path. Adapt: copy the picture into the app and pick it there.
- After an editor restart, a set with a picture from outside the app has to be queued again with the picture.
- Accept into an atlas group and `artgen_pack_atlas` refuse a sprite whose texture path leads out of the content.
