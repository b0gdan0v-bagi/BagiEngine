# Licence texts of what Emscripten links into a web page

The rows of `THIRD_PARTY_NOTICES.md`, "Web builds", name these files. They are committed copies of the texts of the Emscripten SDK
4.0.23 (`upstream/emscripten/` of an installed SDK, `python CI/scripts/setup_emsdk.py --where`), because a machine without the SDK writes the notices too. They
are not packed into a page.

| File | A copy of |
|------|-----------|
| `Emscripten-LICENSE.txt` | `LICENSE` |
| `musl-COPYRIGHT.txt` | `system/lib/libc/musl/COPYRIGHT` |
| `LLVM-LICENSE.txt` | `system/lib/libcxx/LICENSE.TXT` (libc++'s; it stands for libc++abi and compiler-rt too) |
| `dlmalloc-LICENSE.txt` | the public-domain paragraph and the version line of the comment of `system/lib/dlmalloc.c` |
| `emdawnwebgpu-LICENSE.txt` | the two BSD 3-Clause texts of the port `emdawnwebgpu`: the head of `webgpu/include/webgpu/webgpu.h` and `webgpu_cpp/LICENSE` of the package in `cache/ports/`, without their comment marks |

A bump of `EMSDK_VERSION` (`CI/scripts/setup_emsdk.py`) copies them again with `cp`, never retyped, and updates the versions of the
rows; the port's version is the `_VERSION` of `tools/ports/emdawnwebgpu.py` of the new SDK. ctest `BagiThirdPartyNotices` holds the rows to the pinned version and, where that SDK is installed on the machine, the three
whole-file copies to their sources.
