# Linux Flatpak preview

The build creates a single-file Flatpak and SHA-256 checksum in `build/flatpak/`. The bundle contains Prismatic Launcher and uses the KDE 6.10 runtime from Flathub.

## Build and install

Use Ubuntu 24.04 or an equivalent toolchain. The distro compiler and libraries keep the host-built binary compatible with the Flatpak runtime. On Ubuntu, install the build dependencies with the following command.

```bash
sudo apt install git cmake ninja-build g++ qt6-base-dev libarchive-dev nlohmann-json3-dev flatpak python3-pil
```

The build requires CMake 3.28 or newer and Python 3 with Pillow 9.1 or newer. See the [native build instructions](../../README.md#build-from-source) for toolchain details.

Run from the repository root.

```bash
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user flathub org.kde.Platform//6.10
bash packaging/flatpak/build-bundle.sh

bundle="PrismaticLauncher-$(flatpak --default-arch).flatpak"
(cd build/flatpak && sha256sum -c "$bundle.sha256")
flatpak install --user "build/flatpak/$bundle"
flatpak run io.github.ChicoState.PrismaticLauncher
```

If OSTree rejects the export because the temporary filesystem is nearly full, rebuild with `TMPDIR` set to a writable filesystem with more free space. For example, on a Linux system with space available in `/dev/shm`, run `TMPDIR=/dev/shm bash packaging/flatpak/build-bundle.sh`.

Open **Settings** to detect or select your Stardew Valley installation. The preview grants read access to common Steam and GOG game locations and your Downloads folder. For a library at a custom location, give the app read access to its specific game folder before selecting it in Settings.

```bash
flatpak override --user --filesystem="/absolute/path/to/Stardew Valley:ro" io.github.ChicoState.PrismaticLauncher
```

The Flatpak keeps its launcher settings and per-instance mods under `~/.var/app/io.github.ChicoState.PrismaticLauncher/`. Check the game's save location before using an existing playthrough and test both vanilla and SMAPI launch with your game installation before publishing a preview.

## Push the source and publish on GitHub

Use an authenticated GitHub CLI session. Create a branch, commit the packaging files, then push and open a pull request.

```bash
git switch -c packaging/flatpak-preview
git add README.md documents/infrastructure_plan.md packaging/flatpak
git commit -m "Package Prismatic Launcher as a Flatpak preview"
git push -u origin packaging/flatpak-preview
gh pr create --fill
```

After the PR merges, switch to the commit you want to distribute and rebuild and test the bundle from that commit. For a first preview from `main`, run the following commands.

```bash
git switch main
git pull --ff-only
bash packaging/flatpak/build-bundle.sh
```

Repeat the install and launch checks above, then publish the bundle and checksum as release assets. Use a fresh `flatpak-preview-*` tag for each preview. The existing portable-archive workflow triggers on `v*` tags.

```bash
bundle="build/flatpak/PrismaticLauncher-$(flatpak --default-arch).flatpak"
gh release create flatpak-preview-0.1.0 "$bundle" "$bundle.sha256" \
  --target "$(git rev-parse HEAD)" \
  --title "Prismatic Launcher 0.1.0 Flatpak preview" \
  --notes "Linux Flatpak preview. Download the bundle for your architecture and install it with flatpak install --user ./PrismaticLauncher-<arch>.flatpak." \
  --prerelease
```
