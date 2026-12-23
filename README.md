# Cruelty Squad Mod Kit 1.2.1 · FBX converter source

This is the source for `modkit/tools/fbx.exe`, the sole native executable in `CrueltySquad-ModKit-v1.2.1-Nexus.zip`. It covers the main download only. The optional desktop editor is distributed separately.

## What the executable does

The [GDScript caller](loader/fbx.gd) starts this command-line tool when the game first loads an FBX model. In 1.2.1 the Pulse Beacon in Dividend Hall uses `mods/fieldkit/models/beacon.fbx`. The caller passes the local source path and a temporary output path under the modded profile, loads the GLB, then removes the temporary file. Subsequent uses can reuse the cached scene.

[fbx.cpp](fbx.cpp) reads one FBX of up to 64 MiB and creates one GLB. It disables external file loading, ignores embedded media and opens the output for exclusive creation. It uses no network or updater. The original ZIP contains the GDScript and Python tools in plain source form.

## Build and compare

Run the following from the directory containing this README in a clean copy. No game files or network downloads are needed to compile. The reference build used an x86-64 Linux host, MinGW-w64 GCC/G++ 16.2.0, binutils 2.47 and MinGW-w64 headers and CRT 14.0.0. The installed package versions were `mingw-w64-gcc 16.2.0-2.1`, `mingw-w64-binutils 2.47-1.1`, `mingw-w64-headers 14.0.0-1` and `mingw-w64-crt 14.0.0-1`.

The reproducible build uses the original link time and the original include paths recorded in header assertions. The prefix options affect the paths printed by assertions. The compiler reads the bundled headers, so the absolute directories do not need to exist. A different toolchain can produce a different hash.

```sh
#!/bin/sh
set -eu
export SOURCE_DATE_EPOCH=1797746744
x86_64-w64-mingw32-gcc -O2 -c ufbx/ufbx.c -o ufbx.o
x86_64-w64-mingw32-g++ -std=c++17 -municode -Wall -Wextra -O2 -static -s \
    -Iinclude -Iufbx \
    -fmacro-prefix-map=include=/tmp/csrig.qHLsOE2s/inc \
    -fmacro-prefix-map=ufbx=/tmp/csrig.qHLsOE2s/ufbx \
    fbx.cpp ufbx.o -o fbx.exe
sha256sum fbx.exe
```

| File | SHA-256 |
| --- | --- |
| Original 1.2.1 Nexus ZIP | `b3975ec75cea1680f59b99bcbc7c610544915cbe6f5dca9a1aeb3b5a18bdc5d5` |
| Original and reproduced fbx.exe, 708,608 bytes | `55ec553852728226dbe6fe0ff11223cacc197c1c6afe54c3321749b425c56d27` |
| fbx.cpp | `099f5a3b1f548e01f7ce6e8c7a9b8b1d338b20ed5198e7c244d5106d2ae8c929` |
| loader/fbx.gd | `002eb5986ba1550e7bda368566cdaa28a0a8edbc027f2c20d6755fb3646e32cf` |

To check the executable directly against the original download on Linux, put the original ZIP one directory above this source directory and run the command below. A match exits with status 0.

```sh
unzip -p ../CrueltySquad-ModKit-v1.2.1-Nexus.zip modkit/tools/fbx.exe | cmp - fbx.exe
```

For a functional test, copy `mods/fieldkit/models/beacon.fbx` from that same ZIP into a clean build directory. Run `fbx.exe beacon.fbx beacon.glb` on Windows or `wine ./fbx.exe beacon.fbx beacon.glb` on Linux. The output file must be new. The original and rebuilt converters produced SHA-256 `5e8e145016b7826da388fb344a5e6ad4600d58de0713a528894b626e70d477cf` for this output under Wine.

## Dependencies included as source

- [ufbx 0.25.0](https://github.com/ufbx/ufbx/tree/29903ab594e6c569e41ec1bf683aff23a5356116) supplies `ufbx/ufbx.c` and `ufbx/ufbx.h`. See the [ufbx notice](ufbx-LICENSE.txt).
- [nlohmann/json 3.12.0](https://github.com/nlohmann/json/tree/55f93686c01528224f448c19128836e7df245f72/include/nlohmann) supplies `include/nlohmann`. See the [JSON notice](json-LICENSE.txt).
