# An updated APK reads its own content on Android, not the copy of its first install

- Version: 0.37.2
- Entry: engine-android-bundle-stale-update
- Date: 2026-12-05
- Bump: patch

## Added
- `BundleLayout::kUnpackedFolder`, `BundleUnpackFolder(storage)` and `UnpackBundleIntoStorage(source, storage)` (`BECore/FileSystem/BundledContent.h`): the start of a mobile app removes the bundle copy of an older engine from the storage and unpacks into a folder of its own.

## Changed
- On Android the APK's bundle is unpacked into `<internal storage>/bagi-unpacked`, and the old `<internal storage>/bagi` is removed at the first start. SDL3 opens a relative path in the internal storage before the assets, so the old copy was read as the source: an APK installed over an older one kept the content of the first install (a grey screen after a content version bump). Adapt: nothing; an installed game gets the new content at its next start.
- `UnpackBundle` refuses a destination equal to its source. Adapt: nothing.
