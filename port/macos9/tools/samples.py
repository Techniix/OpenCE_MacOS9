#!/usr/bin/env python3
"""Names the functions of sampler.c's file, the most met first:

    python3 port/macos9/tools/samples.py build/macos9/bench/ppc/halo-retro samples.bin [lines]
"""

import bisect
import collections
import subprocess
import sys

program, file = sys.argv[1:3]
big = open(program, "rb").read(6)[5] == 2
tool = "powerpc-linux-gnu-nm" if big else "nm"
names = sorted((int(line[0], 16), line[2]) for line in
               map(str.split, subprocess.check_output([tool, program], text=True).splitlines())
               if len(line) == 3 and line[1] in "tTwW")
starts = [address for address, _ in names]
data = open(file, "rb").read()
found = collections.Counter()
for at in range(0, len(data) - 3, 4):
    address = int.from_bytes(data[at:at + 4], "big" if big else "little")
    index = bisect.bisect_right(starts, address) - 1
    found[names[index][1] if 0 <= index and address < starts[-1] + 0x10000 else "(made code, or none)"] += 1
total = sum(found.values())
for name, count in found.most_common(int(sys.argv[3]) if len(sys.argv) > 3 else 40):
    print(f"{100 * count / total:5.1f}%  {name}")
