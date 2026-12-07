# Vulkan Loader (vendored)

This directory contains the Vulkan Loader runtime and import library for each supported platform.
It removes the dependency on an installed Vulkan SDK when building BagiEngine.

## Directory layout

```
Vulkan-Loader/
  LICENSE.txt           <- licence of the loader (goes into the third-party notices of a release)
  LICENSE-parts.txt     <- notices of its parts under other licences (goes there too)
  Windows/
    Lib/
      vulkan-1.lib      <- import library (linker input)
    Bin/
      vulkan-1.dll      <- runtime loader (copied next to the executable at build time)
  macOS/
    lib/
      libvulkan.1.dylib <- runtime loader (copied next to the executable at build time)
```

## Where to get the files

### Windows

Install the [Vulkan SDK for Windows](https://vulkan.lunarg.com/sdk/home#windows) (any recent version).
After installation, copy from `%VULKAN_SDK%`:

| Source                         | Destination                          |
|--------------------------------|--------------------------------------|
| `Lib\vulkan-1.lib`             | `Windows\Lib\vulkan-1.lib`           |
| `Bin\vulkan-1.dll`             | `Windows\Bin\vulkan-1.dll`           |

### macOS

Install the [Vulkan SDK for macOS](https://vulkan.lunarg.com/sdk/home#mac) (LunarG).
After installation, copy from `$VULKAN_SDK`:

| Source                             | Destination                        |
|------------------------------------|------------------------------------|
| `lib/libvulkan.1.dylib`            | `macOS/lib/libvulkan.1.dylib`      |

Alternatively, use [MoltenVK](https://github.com/KhronosGroup/MoltenVK) directly.
In that case, copy `MoltenVK/MoltenVK.xcframework/.../libMoltenVK.dylib` and rename or symlink
it to `libvulkan.1.dylib` in `macOS/lib/`.
MoltenVK is not the loader: its licence and notices then replace the loader's for macOS.

## Versions and licence

- `macOS/lib/libvulkan.1.dylib` (x86_64 and arm64): loader 1.4.363 of the LunarG Vulkan SDK 1.4.363.0, revision
  `fa218055ff4948b159f31d43f800c808a13d51df` of the loader (tag `vulkan-sdk-1.4.363.0`). It is signed by LunarG and byte-identical to
  `macOS/lib/libvulkan.1.4.363.dylib` of that SDK, whose `VERSIONS.txt` names the revision. The `current version 1.4.0` that
  `otool -L` prints belongs to the install name, not to the SDK.
  SHA-256 `2f2bacd1f5d3dcc3b7103801bd9371b5b40fbe0cf68869ed419dc77ab380233c`
- `Windows/Lib/vulkan-1.lib` (x86_64 import library, puts no loader code into an executable): **SDK version unknown**. The file has no
  version string and no usable date. Its exports (every core command of Vulkan 1.0 to 1.4 and window-system extension commands) show
  that it was made from a 1.4 loader, and nothing narrows that further.
  SHA-256 `75793a45e02d5831594742e2e76a0a1b4e82fe4cced086925e2e15343a67fbef`
- `Windows/Bin/vulkan-1.dll`: not in the repository (`*.dll` is git-ignored). A build copies `%VULKAN_SDK%\Bin\vulkan-1.dll`, else a file
  placed by hand at this path (`be_deploy_vulkan_loader`, `cmake/BagiEngine.cmake`), so the repository does not fix its version: with
  `VULKAN_SDK` set it is that of the build machine's SDK.

`LICENSE.txt` is the file of that name in [KhronosGroup/Vulkan-Loader](https://github.com/KhronosGroup/Vulkan-Loader) at the revision
above, byte for byte. `LICENSE-parts.txt` holds the notices of what is compiled into the loader under other licences, each a comment
block copied from its source at the same revision: `loader/cJSON.c`, `loader/loader_json.c` and `loader/dirent_on_windows.c` (Windows
builds only).

Replacing a binary also updates this section, both licence files (from the loader revision that the new SDK's `VERSIONS.txt` names)
and the `external/Vulkan-Loader` rows of `THIRD_PARTY_NOTICES.md`.

## Notes

- Commit the binary files to git after placing them here.
- CMake will fail with a descriptive error message if the expected files are missing.
- The DLL/dylib is automatically copied next to the game executable during POST_BUILD.
