#!/usr/bin/env bash
# Builds Design Studio's BIM add-on: Lapin (MIT, github.com/Ciuntuc-BIM-Studio/lapin) at the commit in PIN, with
# the patches here. Windows x64 only, from a Visual Studio x64 environment (.github/workflows/bim-addon.yml).
#   lapin-addon/build.sh <output folder> [lapin commit]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=$(mkdir -p "$1" && cd "$1" && pwd)
commit=${2:-$(tr -d ' \r\n' < "$here/PIN")}
src=${LAPIN_SRC:-$out/lapin-src}
# The whole history: Lapin's version is 0.1.<commit count>.
[ -d "$src/.git" ] || git clone -q https://github.com/Ciuntuc-BIM-Studio/lapin "$src"
cd "$src"
git -c core.autocrlf=false checkout -q -f "$commit"
for p in "$here"/patches/*.patch; do git apply --ignore-whitespace "$p"; done
# A Visual Studio prompt sets Platform=x64, which .NET takes for a solution platform Lapin does not have.
unset Platform PLATFORM
CI=true pnpm install --frozen-lockfile
# Git's bash puts its own tools first, and two of them are the wrong ones here: its tar takes "C:" in a
# path for another computer's name, and its link is not Visual Studio's linker.
if command -v cygpath >/dev/null; then
  PATH="$(dirname "$(command -v cl.exe)"):$(cygpath "$SYSTEMROOT")/System32:$PATH"
fi
LAPIN_NO_UPDATER=1 pnpm build:product lapin
zips=(build/lapin/bundle/nsis/*portable.zip)
cp "${zips[0]}" "$out/Design-Studio-BIM-win-x64.zip"
# Lapin's licence travels inside the add-on.
cp LICENSE "$out/LAPIN-LICENSE.txt"
(cd "$out" && powershell -NoProfile -Command "Compress-Archive -Update -Path LAPIN-LICENSE.txt -DestinationPath Design-Studio-BIM-win-x64.zip")
(cd "$out" && sha256sum Design-Studio-BIM-win-x64.zip > Design-Studio-BIM-win-x64.zip.sha256)
echo "Lapin $commit -> $out/Design-Studio-BIM-win-x64.zip"
