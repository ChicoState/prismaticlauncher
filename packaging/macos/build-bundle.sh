#!/usr/bin/env bash
# Build, test, and archive a self-contained, ad-hoc signed macOS application.
set -euo pipefail

if [[ "$(uname -s)" != Darwin ]]; then
    echo 'This packaging script requires macOS.' >&2
    exit 1
fi

package_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
project_dir=$(cd -- "$package_dir/../.." && pwd)
output_dir="$project_dir/build/macos"
native_dir="$output_dir/native"
macdeployqt=${MACDEPLOYQT:-macdeployqt}
version=$(< "$package_dir/VERSION")

for tool in cmake ninja ctest python3 "$macdeployqt" codesign ditto sips iconutil; do
    command -v "$tool" >/dev/null || { printf 'Missing tool: %s\n' "$tool" >&2; exit 1; }
done

# Canonical temporary paths avoid /var versus /private/var fixture mismatches.
export TMPDIR
TMPDIR=$(cd -- "${TMPDIR:-/tmp}" && pwd -P)
cmake -S "$project_dir" -B "$native_dir" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON "$@"
cmake --build "$native_dir" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
QT_QPA_PLATFORM=offscreen ctest --test-dir "$native_dir" --output-on-failure --timeout 90

staging_dir=$(mktemp -d "$output_dir/.package.XXXXXX")
trap 'rm -rf -- "$staging_dir"' EXIT
app_dir="$staging_dir/Prismatic Launcher.app"
ditto "$native_dir/bin/prismatic-launch.app" "$app_dir"
plist="$app_dir/Contents/Info.plist"
# CMake can generate this file with read-only permissions.
chmod u+w "$plist"
architecture=$(lipo -archs "$app_dir/Contents/MacOS/prismatic-launch" | tr ' ' '-')
asset_name="PrismaticLauncher-$version-macos-$architecture.zip"

/usr/libexec/PlistBuddy -c 'Set :CFBundleName Prismatic Launcher' "$plist"
/usr/libexec/PlistBuddy -c 'Set :CFBundleIdentifier io.github.ChicoState.PrismaticLauncher' "$plist"
/usr/libexec/PlistBuddy -c "Set :CFBundleVersion $version" "$plist"
/usr/libexec/PlistBuddy -c "Set :CFBundleShortVersionString $version" "$plist"
mkdir -p "$app_dir/Contents/Resources"
cp "$project_dir/LICENSE" "$app_dir/Contents/Resources/LICENSE"

icon_dir="$staging_dir/PrismaticLauncher.iconset"
mkdir -p "$icon_dir"
for size in 16 32 128 256 512; do
    sips -z "$size" "$size" "$project_dir/resources/logo.png" \
        --out "$icon_dir/icon_${size}x${size}.png" >/dev/null
    double_size=$((size * 2))
    sips -z "$double_size" "$double_size" "$project_dir/resources/logo.png" \
        --out "$icon_dir/icon_${size}x${size}@2x.png" >/dev/null
done
iconutil -c icns "$icon_dir" -o "$app_dir/Contents/Resources/PrismaticLauncher.icns"
/usr/libexec/PlistBuddy -c 'Set :CFBundleIconFile PrismaticLauncher.icns' "$plist"

# Deploy before signing because dependency relocation changes the Mach-O files.
"$macdeployqt" "$app_dir" -no-codesign -verbose=1
python3 "$package_dir/verify-bundle.py" "$app_dir"
codesign --force --deep --sign - "$app_dir"
codesign --verify --deep --strict --verbose=2 "$app_dir"
QT_QPA_PLATFORM=cocoa "$app_dir/Contents/MacOS/prismatic-launch" --help >/dev/null

ditto -c -k --sequesterRsrc --keepParent "$app_dir" "$staging_dir/$asset_name"
(cd -- "$staging_dir" && shasum -a 256 "$asset_name" > "$asset_name.sha256")
mv -- "$staging_dir/$asset_name" "$staging_dir/$asset_name.sha256" "$output_dir/"
printf 'Package: %s/%s\nAd-hoc signed; not notarized.\n' "$output_dir" "$asset_name"
