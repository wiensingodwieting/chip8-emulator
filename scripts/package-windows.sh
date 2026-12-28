#!/usr/bin/env bash
# Build a relocatable Windows x64 candidate using the current MSYS2 UCRT64 toolchain.
set -euo pipefail
export LC_ALL=C
[[ "${MSYSTEM:-}" == UCRT64 ]] || { echo "Use the MSYS2 UCRT64 shell." >&2; exit 1; }
[[ $# == 2 ]] || { echo "Usage: bash scripts/package-windows.sh BUILD_DIR STAGE_DIR" >&2; exit 1; }
build="$1"; stage="$2"
[[ -f "$build/chip8.exe" && ! -e "$stage" ]] || { echo "Build chip8.exe first; stage must not exist." >&2; exit 1; }
bin="${MSYSTEM_PREFIX:?}/bin"
plugins=$(cygpath -u "$(qmake6 -query QT_INSTALL_PLUGINS | tr -d "\\r")")
system32="$(cygpath -u "${SystemRoot:-C:\Windows}")/System32"
mkdir -p "$stage/platforms" "$stage/licenses" "$stage/roms"
cp -- "$build/chip8.exe" "$stage/chip8.exe"
cp -- "$plugins/platforms/qwindows.dll" "$stage/platforms/qwindows.dll"
cp -- LICENSE README.md "$stage/"
cp -- roms/test.ch8 "$stage/roms/"
printf '[Paths]\nPrefix=.\nPlugins=.\n' > "$stage/qt.conf"

# Resolve transitive PE imports of the executable and the dynamically loaded Qt
# platform plugin. Only copy DLLs from this UCRT64 toolchain; Windows provides
# system and API-set DLLs. Fail instead of silently copying unknown binaries.
declare -A seen=() owners=()
queue=("$build/chip8.exe" "$plugins/platforms/qwindows.dll")
for ((i=0; i<${#queue[@]}; ++i)); do
  src="${queue[i]}"
  if [[ "$src" != "$build/chip8.exe" ]]; then
    owner=$(pacman -Qoq -- "$src")
    owners["$owner"]=1
    # Current MSYS2 SDL2 is sdl2-compat, which dynamically loads SDL3.dll
    # in DllMain. PE import inspection cannot discover this dependency.
    if [[ "$owner" == mingw-w64-ucrt-x86_64-sdl2-compat && -z "${seen[sdl3.dll]:-}" ]]; then
      cp -- "$bin/SDL3.dll" "$stage/SDL3.dll"
      seen[sdl3.dll]=1
      queue+=("$bin/SDL3.dll")
      echo "Staged SDL3.dll for sdl2-compat"
    fi
  fi
  imports=$(objdump -p -- "$src" | sed -n "s/^[[:space:]]*DLL Name:[[:space:]]*//p" | tr -d "\\r")
  while IFS= read -r dll; do
    [[ -n "$dll" ]] || continue
    [[ "$dll" =~ ^[A-Za-z0-9_.+-]+\.[Dd][Ll][Ll]$ ]] || { echo "Unexpected import: $dll" >&2; exit 1; }
    key="${dll,,}"
    [[ -z "${seen[$key]:-}" ]] || continue
    seen["$key"]=1
    if [[ -f "$bin/$dll" ]]; then
      cp -- "$bin/$dll" "$stage/$dll"
      queue+=("$bin/$dll")
    elif [[ "$key" == api-ms-win-* || "$key" == ext-ms-win-* || -f "$system32/$dll" ]]; then
      : # provided by Windows 10/11
    else
      echo "Unresolved dependency: $dll (imported by $src)" >&2; exit 1
    fi
  done <<< "$imports"
done

# Keep package identities and all packaged license texts together with the
# candidate. Public redistribution also requires review of source obligations.
: > "$stage/THIRD_PARTY_PACKAGES.txt"
for owner in "${!owners[@]}"; do
  pacman -Q "$owner" >> "$stage/THIRD_PARTY_PACKAGES.txt"
  files=$(pacman -Qql "$owner")
  while IFS= read -r path; do
    case "$path" in
      "$MSYSTEM_PREFIX"/share/licenses/*)
        [[ -f "$path" ]] || continue
        dst="$stage/licenses/$owner/${path#"$MSYSTEM_PREFIX"/share/licenses/}"
        mkdir -p "$(dirname "$dst")"
        cp -- "$path" "$dst";;
    esac
  done <<< "$files"
done
sort -o "$stage/THIRD_PARTY_PACKAGES.txt" "$stage/THIRD_PARTY_PACKAGES.txt"
echo "Candidate staged at $stage"
printf "Runtime DLLs:\n"
find "$stage" -iname "*.dll" -type f -print | sort
