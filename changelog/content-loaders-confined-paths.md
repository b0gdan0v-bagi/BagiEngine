# Content cannot name a file outside the project

- Version: 1.92.4
- Entry: content-loaders-confined-paths
- Date: 2026-12-28
- Bump: patch

## Added
- `FileSystem::AllowPickedFile()`: lets `ResolveContentPath()` take one exact file outside the content that the person chose.
- `OpenDeserializerOfFile()`: `OpenDeserializer()` for a real file the program found itself.

## Changed
- Every loader of a path from content (pictures, sounds, models, fonts, terrain, materials, colour tables, environments, decals, scatter maps, asset parts, XML, screens, skeletons, RmlUi documents) refuses an absolute path outside the content roots, the project, the overlay and the mount layers, with a warning in the log. Adapt: import the file into the project, or mount its folder.
- `RmlUiFileInterface` no longer tries a path that the file system refused as a real one, network paths included.
