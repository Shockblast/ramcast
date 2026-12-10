#!/bin/sh
# ramcast - Toolchain Requirements Checker
# Usage: check_reqs.sh [dreamcast|pc|pc32|all]

set -e

TARGET="${1:-all}"

check_cmd() {
    if command -v "$1" >/dev/null 2>&1; then
        echo "  [FOUND] $1"
    else
        echo "  [MISS]  $1"
        return 1
    fi
}

check_dreamcast() {
    echo "--- Dreamcast (KOS) Requirements ---"
    if [ -z "${KOS_BASE}" ]; then
        echo "  [MISS]  KOS_BASE not set"
        return 1
    else
        echo "  [FOUND] KOS_BASE=$KOS_BASE"
    fi
    check_cmd sh-elf-gcc
    check_cmd sh-elf-ld
    check_cmd sh-elf-ar
    # SH4ZAM (USE_SH4ZAM=yes) is linked from the KOS sysroot. Soft warning
    # only: 'no' in config.mk is a valid configuration without it.
    if [ -n "${KOS_SYSROOT:-}" ]; then
        if [ -f "$KOS_SYSROOT/lib/libsh4zam.a" ]; then
            echo "  [FOUND] libsh4zam.a in sysroot ($KOS_SYSROOT/lib)"
        else
            echo "  [WARN]  libsh4zam.a missing from sysroot — build it with:"
            echo "          make -C \${KOS_PORTS} sh4zam   (or set USE_SH4ZAM=no)"
        fi
    fi
}

check_pc() {
    echo "--- PC / Linux Requirements ---"
    check_cmd gcc
    check_cmd ar
    echo "  [INFO]  include path: -Iinclude"
    echo "  [INFO]  platform:     PLATFORM_LINUX"
}

check_pc32() {
    echo "--- PC 32-bit (Linux x86) Requirements ---"
    check_cmd gcc
    check_cmd ar
    echo "  [INFO]  Compiler must support -m32 (install gcc-multilib if missing)"
}

echo "===== ramcast Requirements Check ($TARGET) ====="

FAILED=0

case "$TARGET" in
    dreamcast)
        check_dreamcast || FAILED=1
        ;;
    pc)
        check_pc || FAILED=1
        ;;
    pc32)
        check_pc32 || FAILED=1
        ;;
    all)
        check_dreamcast || FAILED=1
        check_pc || FAILED=1
        check_pc32 || FAILED=1
        ;;
    *)
        echo "Unknown target: $TARGET"
        echo "Usage: $0 [dreamcast|pc|pc32|all]"
        exit 1
        ;;
esac

if [ "$FAILED" -ne 0 ]; then
    echo "===== [SOME REQUIREMENTS MISSING] ====="
else
    echo "===== [ALL REQUIREMENTS SATISFIED] ====="
fi
exit "$FAILED"