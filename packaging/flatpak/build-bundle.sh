#!/usr/bin/env bash
set -euo pipefail

app_id=io.github.ChicoState.PrismaticLauncher
runtime=org.kde.Platform
runtime_branch=6.10
runtime_repo=https://dl.flathub.org/repo/flathub.flatpakrepo
architecture=$(flatpak --default-arch)
package_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
project_dir=$(cd -- "$package_dir/../.." && pwd)
output_dir="$project_dir/build/flatpak"
native_dir="$output_dir/native"
asset_name="PrismaticLauncher-$architecture.flatpak"

if ! flatpak info "$runtime/$architecture/$runtime_branch" >/dev/null 2>&1; then
    printf 'Install %s//%s from Flathub before building the bundle.\n' "$runtime" "$runtime_branch" >&2
    exit 1
fi

cmake -S "$project_dir" -B "$native_dir" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build "$native_dir" --target prismatic-launch --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"

staging_dir=$(mktemp -d "${TMPDIR:-/tmp}/prismatic-flatpak.XXXXXX")
trap 'rm -rf -- "$staging_dir"' EXIT
app_dir="$staging_dir/app"
repo_dir="$staging_dir/repo"

# The binary is built on the host, so Flatpak only needs the runtime to stage it.
flatpak build-init --arch="$architecture" "$app_dir" "$app_id" "$runtime" "$runtime" "$runtime_branch"
install -Dm755 "$native_dir/bin/prismatic-launch" "$app_dir/files/bin/prismatic-launch"
install -Dm644 "$package_dir/$app_id.desktop" "$app_dir/files/share/applications/$app_id.desktop"
install -Dm644 "$package_dir/$app_id.metainfo.xml" "$app_dir/files/share/metainfo/$app_id.metainfo.xml"
install -Dm644 "$project_dir/LICENSE" "$app_dir/files/share/licenses/$app_id/LICENSE"

icon_dir="$app_dir/files/share/icons/hicolor/128x128/apps"
mkdir -p "$icon_dir"
python3 - "$project_dir/resources/logo.png" "$icon_dir/$app_id.png" <<'PY'
import sys
from PIL import Image

with Image.open(sys.argv[1]) as logo:
    logo.resize((128, 128), Image.Resampling.LANCZOS).save(sys.argv[2])
PY

# Let the launcher read common game folders and local mod downloads.
# Additional game libraries can be granted individually by the user.
flatpak build-finish \
    --command=prismatic-launch \
    --share=network --share=ipc \
    --socket=wayland --socket=fallback-x11 --socket=pulseaudio --device=dri \
    --filesystem=xdg-download:ro \
    '--filesystem=~/.local/share/Steam/steamapps/common/Stardew Valley:ro' \
    '--filesystem=~/.var/app/com.valvesoftware.Steam/data/Steam/steamapps/common/Stardew Valley:ro' \
    '--filesystem=~/snap/steam/common/.local/share/Steam/steamapps/common/Stardew Valley:ro' \
    '--filesystem=~/GOG Games/Stardew Valley/game:ro' \
    '--filesystem=~/GOGGames/StardewValley/game:ro' \
    "$app_dir"
flatpak build-export --arch="$architecture" --subject="Prismatic Launcher $(git -C "$project_dir" rev-parse --short HEAD)" \
    "$repo_dir" "$app_dir" stable
flatpak build-bundle --arch="$architecture" --runtime-repo="$runtime_repo" \
    "$repo_dir" "$staging_dir/$asset_name" "$app_id" stable

(cd -- "$staging_dir" && sha256sum "$asset_name" > "$asset_name.sha256")
mv -- "$staging_dir/$asset_name" "$staging_dir/$asset_name.sha256" "$output_dir/"
printf 'Bundle: %s/%s\n' "$output_dir" "$asset_name"
