#!/usr/bin/env python3
"""Print `poke` lines that put a save file with progress in Pilotwings 64's
memory, for test scripts that need what a new save keeps locked.

The game keeps its EEPROM contents in RAM (sSaveFiles, src/app/save.c,
0x100 bytes per file) and loads a file from there when it is picked in the
file menu. Poking a valid file there before the file menu opens (the title
screen) makes the game load it as if it had been saved earlier, on the port
and on the original alike. sSaveFiles is static, so the port has it at
another address: the lines name it, and run-tests.sh gives each side its
own address (game.conf "addr=" for the original's).

The file has the format saveFileWrite() writes: "PW", then from bit 16 the
points of each test, 7 bits each, in the order vehicle, class, test (main
vehicles 4 classes, bonus games 3); then 0x408 flag bits (left clear); the
last byte is the sum of the others. 0x7F means "not played".

    make-save.py           every test played with full points: all classes,
                           bonus games and Birdman open, gold everywhere

Test counts per (class, vehicle) come from the tasks in the ROM (UPWT COMM
records, docs/pilotwings64_filesystem.md in the decomp).
"""
FRAME = 1100            # on the title screen, before START opens the file menu

# Tests per class (Beginner, A, B, Pilot) for each vehicle.
TESTS = {
    0: [1, 2, 3, 3],  # hang glider
    1: [1, 2, 3, 3],  # rocket belt
    2: [1, 2, 3, 3],  # gyrocopter
    3: [4, 4, 4],     # cannonball: a test per target
    4: [1, 1, 1],     # sky diving
    5: [1, 1, 1],     # jumble hopper
    6: [4, 4, 4],     # birdman (not scored)
}
NOT_PLAYED = 0x7F


def points(veh):
    if veh <= 2 or veh in (4, 5):
        return 100
    if veh == 3:
        return 25  # four targets make 100
    return NOT_PLAYED


def save_image():
    raw = bytearray(0x100)
    raw[0:2] = b"PW"
    bit = 0x10
    for veh in range(7):
        for count in TESTS[veh]:
            for _ in range(count):
                val = points(veh) & 0x7F
                for i in range(7):
                    if val & (1 << i):
                        raw[bit // 8] |= 1 << (bit % 8)
                    bit += 1
    raw[0xFF] = sum(raw[:0xFF]) & 0xFF
    return raw


def main():
    raw = save_image()
    # A fresh file in RAM is all zero but its "pw" magic (saveFileInit), so
    # only the words that differ from zero need writing, plus the first.
    print("# save file 1: every test played, full points (tests/make-save.py)")
    for off in range(0, 0x100, 4):
        word = int.from_bytes(raw[off:off + 4], "big")
        if word or off == 0:
            print(f"poke {FRAME} sSaveFiles+0x{off:x} {word:08x}")


if __name__ == "__main__":
    main()
