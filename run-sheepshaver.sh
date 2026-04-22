#!/bin/bash
# Launch Mac OS 9 in SheepShaver with Clawssic mounted
#
# Uses the VM setup from ../certainly/vm/ (ROM and OS image).
# Mounts Clawssic.dsk from the build directory.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
CERTAINLY_DIR="$SCRIPT_DIR/../certainly"
VM_DIR="$CERTAINLY_DIR/vm"
BUILD_DIR="$SCRIPT_DIR/build"

ROM="$VM_DIR/rom.bin"
DISK="$VM_DIR/macos9.img"

# --- Locate SheepShaver binary ---
SHEEPSHAVER=""
CANDIDATES=(
    "$HOME/Downloads/macemu/SheepShaver/src/MacOSX/build/Release/SheepShaver.app/Contents/MacOS/SheepShaver"
    "/Applications/SheepShaver.app/Contents/MacOS/SheepShaver"
)
for candidate in "${CANDIDATES[@]}"; do
    if [ -x "$candidate" ]; then
        SHEEPSHAVER="$candidate"
        break
    fi
done

if [ -z "$SHEEPSHAVER" ]; then
    echo "Error: SheepShaver not found."
    exit 1
fi

echo "Using: $SHEEPSHAVER"

# --- Check prerequisites ---
if [ ! -f "$ROM" ]; then
    echo "Error: ROM not found at $ROM"
    exit 1
fi

if [ ! -f "$DISK" ]; then
    echo "Error: Mac OS 9 disk image not found at $DISK"
    exit 1
fi

# --- Writable copy of OS disk ---
WORK_DISK="/tmp/clawssic-macos9.img"
if [ ! -f "$WORK_DISK" ]; then
    echo "Copying Mac OS 9 disk image (one-time)..."
    cp "$DISK" "$WORK_DISK"
fi

# --- Scratch disk ---
WORK_SCRATCH="/tmp/clawssic-scratch.img"
if [ ! -f "$WORK_SCRATCH" ]; then
    echo "Creating 2 GB scratch disk (one-time)..."
    echo "  After boot, open Drive Setup and initialize it as Mac OS Extended."
    dd if=/dev/zero of="$WORK_SCRATCH" bs=1m count=2048 2>/dev/null
fi

# --- Write prefs file ---
PREFS="$HOME/.sheepshaver_prefs"

{
    echo "rom $ROM"
    echo "disk $WORK_DISK"
    echo "disk $WORK_SCRATCH"
    if [ -f "$BUILD_DIR/Clawssic.dsk" ]; then
        echo "disk $BUILD_DIR/Clawssic.dsk"
    fi
    cat <<'EOF'
ramsize 134217728
screen win/800/600
nosound true
ignoresegv true
idlewait true
jit false
ether slirp
frameskip 1
gfxaccel true
EOF
} > "$PREFS"

echo "Starting Mac OS 9 in SheepShaver..."
echo "  - Clawssic.dsk mounted"
echo "  - Networking: SLiRP NAT"
echo ""
echo "Inside Mac OS 9:"
echo "  1. Set up TCP/IP (Ethernet + DHCP) if not already done"
echo "  2. Open the Clawssic disk on the desktop"
echo "  3. Create a 'Clawssic Prefs' file with your API key"
echo "  4. Double-click Clawssic to run"
echo ""

exec "$SHEEPSHAVER"
