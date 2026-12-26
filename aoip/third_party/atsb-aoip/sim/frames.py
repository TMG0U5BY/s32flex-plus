# Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
"""Ethernet frames for the benches: build them, read them back, and write the file that sim/rmii.v plays."""
import struct
import zlib

MAC = bytes.fromhex('02533d123456')          # ours in the benches
OTHER = bytes.fromhex('001dc12d4a18')
IP = bytes([192, 168, 7, 20])
PEER = bytes([192, 168, 7, 9])
BROADCAST = b'\xff' * 6


def checksum(b):
    s = sum(struct.unpack('>%dH' % (len(b) // 2), b))
    s = (s & 0xffff) + (s >> 16)
    return ~((s & 0xffff) + (s >> 16)) & 0xffff


def group_mac(ip):
    return bytes([1, 0, 0x5e, ip[1] & 127, ip[2], ip[3]])


def ipv4(proto, payload, dst=IP, src=PEER, to=None, options=b'', cut=0, tos=0, ttl=32):
    head = struct.pack('>BBHHHBBH4s4s', 0x45 + len(options) // 4, tos, 20 + len(options) + len(payload), 0, cut, ttl, proto, 0, src, dst) + options
    head = head[:10] + struct.pack('>H', checksum(head)) + head[12:]
    if to is None:
        to = group_mac(dst) if dst[0] >= 224 else MAC
    return pad(to + OTHER + b'\x08\x00' + head + payload)


def udp(port, payload, sport=50000, length=None, **ip):
    return ipv4(17, struct.pack('>HHHH', sport, port, 8 + len(payload) if length is None else length, 0) + payload, **ip)


def arp(to=BROADCAST):
    return pad(to + OTHER + b'\x08\x06' + bytes.fromhex('0001080006040001') + OTHER + PEER + bytes(6) + IP)


def pad(frame):
    return frame + bytes(max(0, 60 - len(frame)))


def fcs_ok(frame):
    return zlib.crc32(frame[:-4]) == struct.unpack('<I', frame[-4:])[0]


def play(path, frames):
    """frames: (start in units of 10 ns, frame without FCS, faults)."""
    with open(path, 'w') as f:
        for at, frame, fault in frames:
            f.write((struct.pack('>IHB', at, len(frame), fault) + frame).hex(' ') + '\n')
        f.write('00 00 00 00 00 00 00\n')


def pcap(path):
    data, at, out = open(path, 'rb').read(), 24, []
    while at < len(data):
        n = struct.unpack('<I', data[at + 8:at + 12])[0]
        out.append(data[at + 16:at + 16 + n])
        at += 16 + n
    return out
