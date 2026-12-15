# macOS local package

Run on a Mac with Xcode Command Line Tools, CMake 3.28+, Ninja, Python 3,
Qt 6 (including `macdeployqt`), nlohmann_json, and libarchive development files.
Use the dependencies already configured for the project; the script installs nothing.

```bash
bash packaging/macos/build-bundle.sh
```

Additional arguments go to CMake. For the repository's pinned vcpkg dependencies:

```bash
bash packaging/macos/build-bundle.sh \
  -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
```

Set `MACDEPLOYQT=/path/to/the/Qt/SDK/bin/macdeployqt` when it is not on `PATH`.
It must match the Qt SDK used by CMake. `CMAKE_PREFIX_PATH`, `Qt6_DIR`,
`LibArchive_ROOT`, and `CMAKE_OSX_DEPLOYMENT_TARGET` can also be passed as `-D` options.
The package targets the architecture of the configured dependencies, not a universal
binary by default. To use Apple's system libarchive with Homebrew's headers:

```bash
sdk_path=$(xcrun --show-sdk-path)
bash packaging/macos/build-bundle.sh \
  -DCMAKE_PREFIX_PATH=/opt/homebrew \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=14.4 \
  -DLibArchive_INCLUDE_DIR=/opt/homebrew/opt/libarchive/include \
  -DLibArchive_LIBRARY="$sdk_path/usr/lib/libarchive.tbd"
```

The script builds Release binaries, runs CTest with canonical temporary paths,
copies the app to an isolated staging directory, adds the app icon and license,
and deploys Qt plugins/frameworks and non-system library dependencies. It rejects
remaining absolute dependencies outside Apple's system directories, records the
highest minimum macOS version required by the bundled binaries in `Info.plist`,
ad-hoc signs the app, verifies its signature, and checks its `--help` entry point.
Dependencies can require a newer macOS version than `CMAKE_OSX_DEPLOYMENT_TARGET`;
supporting older systems requires dependencies built for those systems too.

Output: `build/macos/PrismaticLauncher-<version>-macos-<architecture>.zip` and
the accompanying `.zip.sha256`. Build and package output is ignored by Git.
`packaging/macos/VERSION` sets the archive version and both macOS bundle version
fields. It is independent of the CMake project version and other platforms' packaging.

Verify and extract from the output directory:

```bash
cd build/macos
shasum -a 256 -c PrismaticLauncher-*.zip.sha256
ditto -x -k PrismaticLauncher-1.0.0-macos-arm64.zip .
```

Move **Prismatic Launcher.app** to Applications and open it. This local preview is
ad-hoc signed and **not notarized**. Gatekeeper may require approval in System
Settings > Privacy & Security for a downloaded copy. Developer ID signing,
notarization, and public release publishing remain separate release steps.
The existing release workflow and packaging for other operating systems are unchanged.
