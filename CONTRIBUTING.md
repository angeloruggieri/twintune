# Contributing

## Build and test

macOS, with the Xcode Command Line Tools and CMake:

```bash
scripts/build-macos.sh                     # dist/Twintune.app and dist/twintune
build/release/unit_tests
```

Accuracy, on generated songs (needs `ffmpeg` and Python with `numpy`):

```bash
python3 tests/make_songs.py build/songs 40
python3 tests/evaluate.py dist/twintune build/songs build/eval.db --strict
scripts/self-test-macos.sh build/songs     # drives the real app
```

Installer and portable zip:

```bash
scripts/package-macos.sh && scripts/check-packages-macos.sh   # build/packages
```

The engine and the command line on Linux (Debian/Ubuntu names) and Windows (Visual Studio 2022, vcpkg):

```bash
sudo apt install g++ cmake libsqlite3-dev ffmpeg
cmake -S . -B build && cmake --build build -j && ctest --test-dir build
```

```powershell
vcpkg install sqlite3:x64-windows-static
cmake -S . -B build -DVCPKG_TARGET_TRIPLET=x64-windows-static -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DCMAKE_TOOLCHAIN_FILE=C:/path/to/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
ctest --test-dir build -C Release
```

## Layout

| Path | Content |
|---|---|
| `core/` | Engine and C API (`core/include/twintune.h`) |
| `core/src/platform_*.cpp` | Everything specific to one operating system |
| `cli/` | Command line |
| `app/macos/` | Swift interface (AppKit and SwiftUI) |
| `packaging/` | Files used by the Windows and Linux packages |
| `tests/` | Unit tests, song generator, accuracy evaluation, file corruption |
| `site/` | Project website |

## Rules

- Every text of the interface has an English and an Italian version, side by side: `L("English", "Italiano")`.
- A change to the matching must keep `evaluate.py --strict` passing. Describe its effect on real songs in the pull request.
- Bump `kEngineVersion` only when the stored fingerprints change: it makes every user analyse the library again.
- Do not add songs to the repository or to issues.

## Release

1. Set the version in `CMakeLists.txt` and add its section to `CHANGELOG.md`.
2. Push the tag `vMAJOR.MINOR.PATCH`. GitHub Actions builds, tests and publishes the packages.
