#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Writes a float64 .npy of the given shape from flat values: `python mknpy.py out.npy 2 2 -- 1.3 2.7 3.1 4.9`."""
import struct
import sys

path = sys.argv[1]
i = sys.argv.index('--')
shape = tuple(int(v) for v in sys.argv[2:i])
vals = [float(v) for v in sys.argv[i + 1:]]
header = "{'descr': '<f8', 'fortran_order': False, 'shape': %s, }" % (shape,)
pad = 64 - ((10 + len(header) + 1) % 64)
header = header + ' ' * pad + '\n'
with open(path, 'wb') as f:
    f.write(b'\x93NUMPY\x01\x00')
    f.write(struct.pack('<H', len(header)))
    f.write(header.encode('latin1'))
    f.write(struct.pack('<%dd' % len(vals), *vals))
print('wrote', path, shape, len(vals), 'values')