#!/usr/bin/env python3
"""Judge the disks of test_write_abort.c with the independent FAT12 reader.

Each record is a line (call, ordinal of the refused write, once/stuck, answer)
and a disk. FATs equal, no cluster lost, shared or free under a live file; the
files nobody touched are whole; the file the call was changing is as it was or
as the call would leave it; the next program's file is whole.
"""
import collections
import struct
import sys
sys.dont_write_bytecode = True
from check_conservation import check  # noqa: E402

SIZE = 400 * 512


class Disk:
    def __init__(self, data):
        self.data = data

    def read_bytes(self):
        return self.data


def files(disk):
    """Name -> bytes of every file and directory, by the FAT itself."""
    word = lambda off: struct.unpack_from('<H', disk, off)[0]
    spc, roots, spf = disk[13], word(17), word(22)
    root = word(14) + disk[16] * spf
    data = root + roots * 32 // 512
    fat = disk[word(14) * 512:]
    found = {}

    def body(start):
        out = b''
        while 2 <= start < 0xff0:
            off = (data + (start - 2) * spc) * 512
            out += disk[off:off + spc * 512]
            pair = fat[start * 3 // 2] | fat[start * 3 // 2 + 1] << 8
            start = pair >> 4 if start & 1 else pair & 4095
        return out

    def walk(raw, parent):
        for off in range(0, len(raw), 32):
            e = raw[off:off + 32]
            if not e[0]:
                break
            if e[0] in (0xe5, 0x2e) or e[11] & 8:
                continue
            name = parent + e[:11].decode('ascii')
            start, size = struct.unpack_from('<HI', e, 26)
            if e[11] & 16:
                found[name] = 'directory'
                walk(body(start), name + '/')
            else:
                found[name] = body(start)[:size]
    walk(disk[root * 512:data * 512], '')
    return found


base = files(open(sys.argv[1], 'rb').read())
stream = open(sys.argv[2], 'rb')
bad, total, wanted = collections.Counter(), 0, None
while True:
    head = stream.readline().decode('ascii').split()
    if not head:
        break
    disk = stream.read(SIZE)
    total += 1
    problems = []
    try:
        check(Disk(disk))
    except (AssertionError, IndexError) as error:
        problems.append(str(error) or type(error).__name__)
    now = files(disk)
    if now.pop('AFTER   TXT', None) != bytes(ord('a') + i % 26 for i in range(3000)):
        problems.append("the next program's file is damaged")
    if head[1] == '0':
        wanted = now
    # A wildcard call may have done some of its files; each is old or new.
    for name in set(base) | set(wanted) | set(now):
        if now.get(name) not in (base.get(name), wanted.get(name)):
            # These two write character by character or record by record:
            # what was written before an Abort stays, and Fail goes on.
            if head[0] in ('redirected', 'fcb-write') and (
                    head[3] == 'Fail' or wanted[name].startswith(now[name])):
                continue
            problems.append(f'{name} is neither as before nor as wanted')
    if problems:
        bad[head[0] + ' ' + head[3]] += 1
        if bad[head[0] + ' ' + head[3]] <= 2:
            print('FAIL', *head, '|', '; '.join(problems))
for key, count in sorted(bad.items()):
    print(f'{key}: {count} disks wrong')
print(f'INITECH_CHECKS {total} failures={sum(bad.values())}')
sys.exit(bool(bad))
