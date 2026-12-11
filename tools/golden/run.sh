#!/usr/bin/env bash
# Build and run GoldenGen (C# LibVT reference output generator). WSL + Windows .NET SDK.
#
#   tools/golden/run.sh [seconds=20] [filter-substring]
#
# Env overrides:
#   DOTNET          path to dotnet.exe        (default: /mnt/c/Program Files/dotnet/dotnet.exe)
#   VT_CSHARP_REPO  C# repo root (WSL path)   (default: <repo>/../../../GitHub/VortexTracker-CSharp)
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
DOTNET="${DOTNET:-/mnt/c/Program Files/dotnet/dotnet.exe}"
CSREPO="${VT_CSHARP_REPO:-$(cd "$REPO/../../../../GitHub/VortexTracker-CSharp" && pwd)}"

w() { wslpath -w "$1"; }

[ -f "$CSREPO/LibVT/LibVT/LibVT.csproj" ] || { echo "LibVT.csproj not found under $CSREPO" >&2; exit 1; }

# Full runs start from an empty out/ so no stale files survive.
[ -z "${2:-}" ] && rm -rf "$HERE/out"
mkdir -p "$HERE/out" "$HERE/build"

# DirectoryBuildPropsPath injects GoldenGen/GoldenBuild.props into BOTH GoldenGen and the
# referenced LibVT project, redirecting their bin/ and obj/ to tools/golden/build, so nothing
# is written into the C# repository.
"$DOTNET" build "$(w "$HERE/GoldenGen/GoldenGen.csproj")" -c Release -nologo -v:minimal -clp:ErrorsOnly \
    "-p:DirectoryBuildPropsPath=$(w "$HERE/GoldenGen/GoldenBuild.props")" \
    "-p:LibVTProject=$(w "$CSREPO/LibVT/LibVT/LibVT.csproj")"

EXE="$HERE/build/bin/GoldenGen/Release/net8.0/GoldenGen.dll"
[ -f "$EXE" ] || EXE="$(find "$HERE/build/bin/GoldenGen" -name GoldenGen.dll | head -n1)"

"$DOTNET" "$(w "$EXE")" \
    "$(w "$CSREPO/Data/TestModules")" \
    "$(w "$HERE/out")" \
    "$(w "$HERE/manifest.json")" \
    "${1:-20}" ${2:+"$2"}
