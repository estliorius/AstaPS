#!/bin/sh
# Run at the repository root. Use the committed tree so local data, build
# outputs and operator credentials can never become part of the archive.
set -eu
out=${1:-build/native}
mkdir -p "$out"
rev=$(git rev-parse --short=12 HEAD)
name=astaps-native-src-$rev
git archive --format=tar.gz --prefix="$name/" --output="$out/$name.tar.gz" \
    --add-virtual-file="$name/README.md:See [native/README.md](native/README.md) for build and startup instructions." \
    HEAD -- CMakeLists.txt CMakePresets.json LICENSE compose.native.yaml native \
    src/main/resources/protocol/diagnostic-descriptors.pb
(cd "$out" && sha256sum "$name.tar.gz" > "$name.tar.gz.sha256")
