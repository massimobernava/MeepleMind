#!/usr/bin/env bash
# build.sh — configure and build MeepleMind
#
# Usage:
#   ./build.sh            # Release build
#   ./build.sh debug      # Debug build
#   ./build.sh clean      # Wipe build/ then rebuild
#
# Dependencies (macOS):
#   brew install luajit asio
#   (libcurl is bundled with Xcode CommandLineTools)
#
# Dependencies (Ubuntu/Debian):
#   sudo apt install libluajit-5.1-dev libcurl4-openssl-dev libasio-dev

set -e

BUILD_TYPE="Release"

for arg in "$@"; do
    case "$arg" in
        debug|Debug) BUILD_TYPE="Debug" ;;
        clean)       rm -rf build ;;
        *)           echo "Unknown argument: $arg"; exit 1 ;;
    esac
done

mkdir -p build

cmake -S . -B build \
    -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON

cmake --build build -- -j"$(sysctl -n hw.logicalcpu 2>/dev/null || nproc 2>/dev/null || echo 4)"

echo ""
echo "Build complete: build/meeple  ($BUILD_TYPE)"
echo ""
echo "Run:"
echo "  ./build/meeple --provider ollama --model llama3.2"
echo "  ./build/meeple --provider openrouter --or-key sk-or-... --or-model anthropic/claude-3.5-sonnet"
echo "  # Then open: http://localhost:8080"
