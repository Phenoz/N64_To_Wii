# Source this before building the decomp:  source ../toolchain/env.sh
# Puts the locally unpacked MIPS binutils on PATH (no system install needed).
_tc="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
export PATH="$_tc/mips/usr/bin:$PATH"
export LD_LIBRARY_PATH="$_tc/mips/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
# Build with:  make -j8 PYTHON=../.venv/bin/python
unset _tc

# Wii toolchain (devkitPPC + libogc), unpacked by fetch-devkitppc.py
_tc="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
export DEVKITPRO="$_tc/devkitpro"
export DEVKITPPC="$DEVKITPRO/devkitPPC"
export PATH="$DEVKITPRO/tools/bin:$DEVKITPPC/bin:$PATH"
unset _tc
