#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Create a non-bootable, optional RISC OS 3 RMA test disc."""
import argparse
import struct
import adfs


def run_image():
    # Absolute (&FF8), base &8000. No stack, guest RAM stores or file I/O.
    # The two OS_ReadDynamicArea calls let the passive monitor compare
    # OS_Module 5's R2/R3 with the heap. R4/R5 label these calls only.
    code = []
    branches = []
    labels = {}

    def branch(condition, label):
        branches.append((len(code), label))
        code.append(condition << 28 | 0x0a000000)

    def sample(after):
        code.extend([0xe3a00005, 0xef02001e])  # MOV r0,#5 / XOS_Module
        branch(6, 'unreadable')              # BVS
        code.extend([0xe3a00001,             # MOV r0,#1 (RMA)
                     0xe3a04277,             # MOV r4,#&70000007
                     0xe3a05000 | after,     # MOV r5,#phase
                     0xef02005c])            # XOS_ReadDynamicArea
        branch(6, 'unreadable')

    code.append(0xe3a06000)                  # MOV r6,#0
    sample(0)
    code.append(0xe3520802)                  # CMP r2,#128 KiB
    branch(2, 'recheck')                     # BHS
    # The largest hole need not be at the end of the area. Ask once for
    # a whole new contiguous span plus room for the four-byte heap header.
    code.extend([0xe3a00001,                 # MOV r0,#1
                 0xe3a01a21,                 # MOV r1,#33*4096
                 0xef02002a,                 # XOS_ChangeDynamicArea
                 0x63a06001])                # MOVVS r6,#1 (even a partial
                                             # change must be remeasured)
    labels['recheck'] = len(code)
    sample(1)
    code.append(0xe3560000)                  # CMP r6,#0
    branch(1, 'refused')                     # BNE
    code.append(0xe3520802)                  # CMP r2,#128 KiB
    branch(3, 'short')                       # BLO
    messages = [
        ('ready', 'RMAReady OK - 128 KiB available.'),
        ('short', 'RMAReady - largest block below 128 KiB.'),
        ('refused', 'RMAReady - RISC OS reported a resize error.'),
        ('unreadable', 'RMAReady - RMA query failed.'),
    ]
    for label, _ in messages:
        labels[label] = len(code)
        code.append(0xe59f0000)              # LDR r0,[pc,#literal offset]
        branch(14, 'print')
    labels['print'] = len(code)
    code.extend([0xef020002,                 # XOS_Write0
                 0xe3a00000, 0xe3a01000,     # zero R0, R1, R2
                 0xe3a02000, 0xef000011])    # OS_Exit
    for slot, label in branches:
        code[slot] |= (labels[label] - slot - 2) & 0x00ffffff
    start = 0x8000 + 4*(len(code) + len(messages))
    data = b''
    for label, message in messages:
        code[labels[label]] |= 4*(len(code)-labels[label]-2)
        code.append(start+len(data))
        data += message.encode('ascii') + b'\r\n\0'
    return struct.pack('<%dI' % len(code), *code) + data


def create(path):
    disc = adfs.Image(name='RMA70', data_only=True)
    disc.add_file('!RMAReady/!Run', b'Run <Obey$Dir>.!RunImage\n', 0xfeb)
    disc.add_file('!RMAReady/!RunImage', run_image(), 0xff8)
    disc.write(path)  # exclusive creation and FileCore readback


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output')
    create(parser.parse_args().output)
