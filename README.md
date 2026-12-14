<p align="center">
  <img src="resources/logo.png" width="128" height="128" alt="Prismatic Launcher logo">
</p>

<h1 align="center">Prismatic Launcher</h1>

<p align="center">A desktop launcher for managing and playing Stardew Valley instances on Windows, macOS, and Linux.</p>

<p align="center">
  <a href="#install-on-linux">Install on Linux</a> ·
  <a href="#features">Features</a> ·
  <a href="#build-from-source">Build from source</a> ·
  <a href="#using-the-launcher">Using the launcher</a> ·
  <a href="#developer-checks">Developer checks</a> ·
  <a href="LICENSE">License</a>
</p>

## Install on Linux

The 0.1.0 prerelease includes a Flatpak for x86-64 Linux and a `.deb` for Ubuntu 24.04-compatible amd64 systems. [View the GitHub release](https://github.com/ChicoState/prismaticlauncher/releases/tag/flatpak-preview-0.1.0).

### Flatpak

Install Flatpak through your distribution's package manager if needed. Then open a terminal in the directory where you saved the bundle. [Download the Flatpak](https://github.com/ChicoState/prismaticlauncher/releases/download/flatpak-preview-0.1.0/PrismaticLauncher-x86_64.flatpak).

```bash
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user flathub org.kde.Platform//6.10
flatpak install --user ./PrismaticLauncher-x86_64.flatpak
flatpak run io.github.ChicoState.PrismaticLauncher
```

If Stardew Valley is in a custom game library, grant the Flatpak read access to the game folder, then select it in the launcher settings. [Flatpak game folder setup](packaging/flatpak/README.md#build-and-install).

### Debian package (.deb)

Open a terminal in the directory where you saved the package. [Download the .deb](https://github.com/ChicoState/prismaticlauncher/releases/download/flatpak-preview-0.1.0/prismatic-launcher_0.1.0_amd64.deb).

```bash
sudo apt install ./prismatic-launcher_0.1.0_amd64.deb
prismatic-launch
```

## Features

| Feature | What you can do |
| --- | --- |
| **Instance library** | Add, play, and edit instances with their own mod folders and saved launch modes. [Instance storage](documents/instance-storage.md) |
| **Mod management** | Drop in folders or archives, browse Nexus Mods, and enable or disable installed mods per instance. [Mod installation](documents/mod-installation.md) |
| **Game and SMAPI setup** | Detect a Stardew Valley installation, save its location, and check SMAPI status. [Game setup](#set-the-game-path) |
| **Instance logs** | See game console output and launcher activity for the current session. [Instance console](documents/instance-console.md) |
| **ChickPix artwork** | Customize the library with bundled or personal images and adjustable opacity. [ChickPix settings](documents/chickpix-settings.md) |

## Build from source

### Prerequisites

| Tool | Requirement |
| --- | --- |
| [Git](https://git-scm.com/downloads) | A supported stable release |
| [CMake](https://cmake.org/download/) | 3.28 or newer |
| [Ninja](https://ninja-build.org/) and a C++20 compiler | MSVC Build Tools on Windows, Xcode Command Line Tools on macOS, or GCC/Clang on Linux |
| [Qt](https://www.qt.io/download-qt-installer) | Qt 6.8 LTS SDK for native UI development |
| [vcpkg](https://github.com/microsoft/vcpkg) | Bootstrapped locally for the manifest-based build |
| [Docker](https://www.docker.com/products/docker-desktop/) | Docker Desktop or Engine for Linux validation |

### Build with vcpkg

Set `VCPKG_ROOT` to your bootstrapped checkout. The `dev-vcpkg` preset installs Qt, nlohmann-json, and libarchive using the pinned baseline in `vcpkg-configuration.json`. The first configure requires network access and may take time to build Qt.

```bash
export VCPKG_ROOT=/path/to/vcpkg
cmake --preset dev-vcpkg
cmake --build --preset dev-vcpkg
ctest --preset dev-vcpkg
./build/dev-vcpkg/bin/prismatic-launch
```

Windows builds produce `bin/prismatic-launch.exe` and macOS builds produce `bin/prismatic-launch.app` in the preset's build directory. Development executables require the Qt runtime.

### Other build options

<details>
<summary>Build with system packages or Unix Makefiles</summary>

With the Qt, nlohmann_json, and libarchive development packages on CMake's search path, use the `dev` preset. Its build directory is separate from the vcpkg build.

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev --output-on-failure
./build/dev/bin/prismatic-launch
```

- On Ubuntu, install `qt6-base-dev`, `nlohmann-json3-dev`, and `libarchive-dev`.
- On macOS, libarchive is available through `brew install libarchive`. Pass its prefix as `LibArchive_ROOT` if needed.
- For a Qt SDK outside system paths, pass `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/gcc_64` with the actual SDK path for your platform. See the [Qt CMake integration guide](https://doc.qt.io/qt-6/cmake-get-started.html).
- To use the pinned vcpkg manifest with a custom configure command, pass `-DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"`. CMake links the mod installer through `LibArchive::LibArchive`.

With Make installed, you can also build with Unix Makefiles.

```bash
cmake -S . -B build/local -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build build/local -j
ctest --test-dir build/local --output-on-failure
./build/local/bin/prismatic-launch
```

</details>

## Using the launcher

### Set the game path

1. Open **Settings** from the library.
2. Select **Auto Detect Directory** or use **Browse** to choose your installation.
3. Select **Save game path**, then use the library's **SMAPI** button to check the saved directory.

If detection finds nothing, the launcher keeps your current entry and suggests browsing manually. The SMAPI window reads the installed files and reports the detected version, missing files, or mismatched components.

<details>
<summary>Game detection and configuration files</summary>

`src/qt/config/defaults.ini` supplies `~/.local/share/Steam/steamapps/common/Stardew Valley`, the conventional Ubuntu Steam location. The launcher expands `~` for the current user. Detection checks the current path first, then common Steam locations on Windows, macOS, and Linux (including Flatpak and Snap), additional libraries from Steam's `libraryfolders.vdf`, and standard GOG locations. It accepts a folder only when the platform's game executable is present. On macOS it selects the bundle root, with the executable under `Contents/MacOS`. See [SMAPI's game-path discovery](https://github.com/Pathoschild/SMAPI/blob/develop/build/find-game-folder.targets).

The launcher saves the game path in a per-user INI file. On Ubuntu the default is `~/.config/Prismatic/Prismatic Launcher/launcher.ini` (or under `XDG_CONFIG_HOME` when set). The UI shows the exact path. Use `--config /absolute/path/launcher.ini` to select a different file. See [Qt's settings API](https://doc.qt.io/qt-6/qsettings.html).

```ini
[game]
directory=/home/your-user/.local/share/Steam/steamapps/common/Stardew Valley
```

</details>

### Play and edit instances

- **Play** validates the game path and starts the selected instance. Vanilla uses `StardewValley` on Ubuntu. Modded uses an existing `StardewModdingAPI` installation and the instance's `Mods` folder.
- **Add Instance**, **Edit Instance**, and double-clicking an instance open its window. **Settings** shares the launcher-wide game path, **Mods** offers Installed and Browse Nexus tabs, and **Modpacks** is a preview page.
- Instance names and launch modes save immediately to `<INI basename>.instances/<user-provided name>/instance.json`, beside the INI file. Use a portable folder name that is unique across variations in case and Unicode normalization.

Each instance has its own `Mods/` directory for mods and their configuration. Game saves and existing game-folder mods stay in their original locations. Console output and launcher activity last for the current session. See [instance storage](documents/instance-storage.md) for layout, recovery, and limitations.

### Install local mods

1. Set the Stardew Valley game directory in **Settings** and save it. Install SMAPI separately and quit the game before changing mods.
2. On Nexus Mods, use the mod's **Files → Manual download** flow, checking the author's requirements and compatibility notes. The launcher's **Open download page** button opens that Files tab.
3. Open **Edit Instance → Mods → Installed**. Drop one or more extracted folders or `.zip`, `.7z`, or `.rar` archives onto the page, or use **Choose files…** / **Choose folder…**. This works offline without a Nexus key.
4. Read the installation result and installed-mod list. Each instance has its own `Mods` folder.

The installer finds `manifest.json` inside download wrappers and multi-mod bundles, preserves each mod's assets, and copies complete mod folders. Dropping an individual file inside an extracted mod installs its enclosing mod folder. Loose files without a manifest, including standalone DLLs and legacy XNB replacements, receive an explanatory error. Sources are preserved; base-game files are never replaced. These rules follow the [Stardew installation guide](https://stardewvalleywiki.com/Modding:Player_Guide/Getting_Started) and [SMAPI manifest format](https://stardewvalleywiki.com/Modding:Modder_Guide/APIs/Manifest).

The full selection is validated and staged before installation. Existing mod IDs and folder collisions are rejected, so updates require removing the existing copy manually first. Unsafe archive paths, links, encrypted or corrupt archives, and oversized inputs are rejected. Limits per selection are 100,000 entries, 2 GiB of extracted/copied data, 512 MiB per file/archive input, and 64 folder levels. Install SMAPI, Content Patcher, and required dependencies separately; dependency warnings do not install anything or guarantee game compatibility. See [the design](documents/mod-installation.md) for details.

Select an installed mod to enable or disable it in the opened instance. Its files and settings are kept when disabled, and it still counts as installed. The advanced load preference applies on the next modded launch. SMAPI still resolves dependencies, and loading later does not guarantee a mod will win a conflict. See [instance storage](documents/instance-storage.md) for backup and isolation details.

### Browse Nexus Mods

For personal use and testing, get a personal key from your [Nexus Mods API Access page](https://www.nexusmods.com/users/myaccount?tab=api). Open **Settings → Nexus Mods**, enter the key, and select **Save API key**. Open **Browse Nexus mods** in the library or **Browse Nexus** in an instance's Mods tab. If the browser is already open, select **Refresh** to use the saved key.

The launcher stores the key unencrypted in a file beside its settings. Save the field empty to remove the saved key. When no key is saved, the desktop browser uses `NEXUS_API_KEY` from the launcher's environment if set.

The list shows 50 mods per page, sorted by latest update. Use **Previous** and **Next** to page through results, **Refresh** to return to the first page, or **Back to library** to return to your instances. The filter applies to the current page. Select a mod to see its author, version, endorsements, summary, and details. **Open download page** takes you to the mod's Files tab.

<details>
<summary>Run the read-only Nexus Mods probe</summary>

The probe fetches the ten most recently updated mods and prints each mod's detailed metadata. Supply the key through the process environment. Output contains mod details only.

```bash
NEXUS_API_KEY='your-api-key' ./build/dev/nexus-fetch-list
```

</details>
Play validates and starts the selected game's executable from that folder. On Linux and macOS, Vanilla uses `StardewValley-original` when present, preserving vanilla behavior after [SMAPI replaces the normal launcher](https://github.com/Pathoschild/SMAPI/blob/develop/src/SMAPI.Installer/assets/README.txt); otherwise it uses `StardewValley`. These launchers reside under `Contents/MacOS` on macOS. An existing original launcher that cannot run produces a launch error. Modded uses an already-installed `StardewModdingAPI` with the selected instance's `Mods` directory. Edit Instance, double-clicking an instance, and Add Instance open a separate instance window; its Settings tab shares the configured game path. Instance entries and launch modes persist immediately in `<INI basename>.instances/<user-provided name>/instance.json`, beside the INI file. Each instance has its own `Mods/` directory for installed mods and their configuration. Names must be valid portable folder names and unique without regard to case or Unicode normalization; invalid names are rejected rather than changed. Existing game-folder mods and game saves are not moved or isolated. Mods provides Installed and Browse Nexus tabs; Modpacks remains a preview page. Console output and launcher activity remain session-only. See [instance storage](documents/instance-storage.md) for layout, recovery, and limitations.

### Configure ChickPix artwork

Open **Settings → Configure ChickPix**, directly beneath **Save game path**.
Choose a bundled or custom image by filename. Duplicate pictures and filenames
appear once; bundled images take precedence over custom copies. The dialog
previews your changes and lets you enable artwork and adjust
opacity from 0% to 100%. **Save** applies the changes to the library and remembers
them for future launches; **Cancel** discards pending edits. The library's
**ChickPix** button toggles artwork; opacity is configured only in settings.

To add your own pictures, select **Add image...** in the dialog. The launcher
copies the selected readable image into the `chickens` folder beside
`launcher.ini`, then adds it to the catalog; no manifest changes or rebuild are
required. You can also put images in a `chickens` folder beside `launcher.ini`
or beside the launcher executable, then select **Refresh**. The dialog shows
the exact folder locations. With a custom `--config` path, the first folder
follows that settings file. Image availability depends on installed Qt image
decoders.
Unsupported, unreadable, oversized files and links outside these folders are
ignored. Limits are 16 MiB per file, 8192 pixels per dimension, and 16 megapixels.
If a selected picture disappears or becomes unreadable, ChickPix uses
the bundled Default artwork until it is restored or you save another choice.

## Developer checks

The CTest suite runs offline, including Nexus response parsing and filtering tests. The launcher uses local instance directories and JSON metadata. Keep secrets, certificates, and game data out of the repository.

### Linux validation in Docker

Build and run the Linux validation image:

```bash
docker build --pull=false -f Dockerfile.ci -t prismaticlauncher-ci:local .
docker run --rm prismaticlauncher-ci:local
docker run --rm --entrypoint bash prismaticlauncher-ci:local -lc ./scripts/verify-infrastructure.sh
```

The image is disposable and exposes no ports or volumes. Remove the local image when no longer needed with `docker image rm prismaticlauncher-ci:local`.

### Quality checks

```bash
./scripts/format-check.sh
./scripts/static-analysis.sh
./scripts/verify-infrastructure.sh
```

Formatting and analysis include `src/qt` and `tests`. Static analysis needs a configured and built compilation database; set `PRISMATIC_BUILD_DIR=build/local` for an alternate build directory. Linux CI uses the coverage build when the dev build is unavailable; a fresh standalone analysis run configures and builds the dev preset automatically. The 60% coverage floor applies to tested core configuration logic (`LauncherConfig.cpp`); UI presentation and tests are outside this initial core threshold.

To capture offscreen screenshots alongside the UI test run:

```bash
PRISMATIC_SCREENSHOTS=/tmp/prismatic-preview ctest --preset dev --output-on-failure
```

## CI and releases

The [PR checks workflow](.github/workflows/pr-checks.yml) runs three jobs on pull requests, pushes to `main`, and a twice-weekly schedule (Monday and Thursday, 08:23 UTC).

- **Linux quality and coverage** builds the `Dockerfile.ci` image (Ubuntu's Qt 6.4.2, `nlohmann-json3-dev`, and `libarchive-dev`), runs the Qt tests with coverage inside it, and runs the infrastructure smoke test. On failure it uploads the coverage report, CTest logs, and CMake configure log from the container as `linux-diagnostics`. Formatting and static-analysis checks are currently disabled in CI.
- **Native CMake validation** runs on `windows-2022` and `macos-15`. Each runner installs Qt 6.8.3 (`qtbase` only) and installs `nlohmann-json` and `libarchive[core,bzip2,lz4,lzma,zstd]` with the repository-pinned vcpkg revision in classic mode, then configures the `dev` preset (Ninja) with vcpkg's toolchain, `VCPKG_MANIFEST_MODE=OFF`, and the installed `VCPKG_TARGET_TRIPLET`. Windows activates the MSVC 2022 x64 environment, compiles with `cl` to match the Qt kit, and adds vcpkg's runtime DLL directory to `PATH`. CTest logs are uploaded on failure.
- **CodeQL** analyzes the C++ sources with `build-mode: none` and the `security-and-quality` query suite.

<details>
<summary>Native caches and workflow triggers</summary>

The native jobs cache two directories with `actions/cache`. The Qt cache key combines the runner OS, architecture, Qt version, and `qtbase`. The vcpkg binary cache key combines the runner OS, architecture, vcpkg commit, package list, and runner image version; when only the image changes, vcpkg restores the closest older cache and rebuilds only packages whose ABI changed, and stale archives are pruned before the new cache is saved. Changes that touch only Markdown, `documents/`, agent configuration, `.vscode/`, or `LICENSE` skip this workflow. A newer push to the same pull request cancels its in-progress run.

</details>

[Secret scan](.github/workflows/secret-scan.yml) runs Gitleaks on every pull request and push to `main`, including docs-only changes.

### Release packaging

Linux Flatpak previews can be built locally and uploaded to GitHub Releases. See the [Flatpak build and publishing guide](packaging/flatpak/README.md).

Tags matching `v*` start the guarded [GitHub Release workflow](.github/workflows/release.yml). It intentionally fails before publishing until product-owned `packaging/` scripts exist and the protected `release` environment contains the required Apple notarization configuration. Future releases will publish portable archives: Windows ZIP, macOS ZIP, and Linux `tar.gz`, along with SHA-256 checksums.

<details>
<summary>Release maintainer prerequisites</summary>

Create a protected `release` environment and configure `APPLE_CERTIFICATE`, `APPLE_CERTIFICATE_PASSWORD`, `APPLE_ID`, `APPLE_APP_SPECIFIC_PASSWORD`, and `APPLE_TEAM_ID` for macOS signing/notarization. If Windows signing is adopted, also configure `WINDOWS_CODESIGN_CERTIFICATE` and `WINDOWS_CODESIGN_PASSWORD` and update the product packaging implementation.

macOS release maintainers need an Apple Developer account, signing certificate, and notarization credentials. Release maintainers also need their platform's packaging tools.

</details>

## Troubleshooting

| Problem | What to check |
| --- | --- |
| CMake cannot find Ninja | Install Ninja and make sure it is on `PATH`, or use the [Unix Makefiles build](#other-build-options). |
| CMake cannot find Qt | Set `Qt6_DIR` or `CMAKE_PREFIX_PATH` to point to your Qt SDK, or use the [vcpkg preset](#build-with-vcpkg). |
| Docker cannot connect to the daemon | Start Docker Desktop or Docker Engine and rerun the [Docker validation commands](#linux-validation-in-docker). |
| Release workflow stops at prerequisites | Check for the product-owned `packaging/` scripts and the protected `release` environment. |

## Repository map

| Path | Contents |
| --- | --- |
| [`src/qt/`](src/qt/) · [`src/smapi/`](src/smapi/) · [`src/mods/`](src/mods/) | Qt interface, SMAPI services, and staged mod installation |
| [`tests/ui/`](tests/ui/) · [`tests/smapi/`](tests/smapi/) · [`tests/mods/`](tests/mods/) | Offscreen UI tests, SMAPI fixtures, and mod filesystem tests |
| [`CMakeLists.txt`](CMakeLists.txt) · [`CMakePresets.json`](CMakePresets.json) | C++20 builds and CTest configuration |
| [`vcpkg.json`](vcpkg.json) · [`vcpkg-configuration.json`](vcpkg-configuration.json) | Dependency manifest and pinned registry baseline |
| [`scripts/`](scripts/) · [`Dockerfile.ci`](Dockerfile.ci) · [`.github/workflows/`](.github/workflows/) | Quality checks, Linux validation, and GitHub Actions |
| [`documents/`](documents/) · [`.agents/skills/`](.agents/skills/) | Project design and repository-specific agent skills |

See the [infrastructure plan](documents/infrastructure_plan.md) for build, validation, and release decisions.
