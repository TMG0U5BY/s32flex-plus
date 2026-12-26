#!/usr/bin/env python3
# Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors
"""Packs the web page of the SD16 for one firmware: the whole HTTP answer, headers included, with the page compressed.

    pack_page.py <firmware> <header> <beside> [<words beside>]

There is one page, for every firmware that shows it: page.txt next to this file, which names its style and its script. What only one
firmware has is not in them. Where such a part belongs they say {{name}}, and <firmware> is the file of the firmware that is being
built, with its parts: each begins behind a line that is {{name}} and nothing else, what stands before the first one describes the
file. A firmware without a part gets nothing in its place, so no page carries what belongs to another firmware. A part that no
{{name}} asks for is a mistake.

Lines are joined and their indentation goes: the page must not depend on it (no // comments in its script). <!-- --> and /* */
comments are left out. The bytes start in the middle of the first word, as fw/web.h asks. The first words go to the file <beside>,
for the bits beside the program memory (rtl/cpu/prog_rom.v), what is left into the C header. <words beside>: how many there are, if
not PAGE_BESIDE of fw/page_rom.h of the sd16 target.
"""
import os
import re
import struct
import sys
import zlib

PAGE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'page.txt')
BESIDE = 896                              # PAGE_BESIDE in fw/page_rom.h


def compress(data, memory):
    """gzip. How often zlib starts a new code table depends on the memory it may use: the best for this page has to be tried."""
    c = zlib.compressobj(9, zlib.DEFLATED, 31, memory)
    return c.compress(data) + c.flush()


def joined(text):
    """`text` as it is sent: without its comments, the indentation and the ends of its lines."""
    text = re.sub(r'<!--.*?-->|/\*.*?\*/', '', text, flags=re.S)
    return ''.join(line.strip() for line in text.splitlines())


def parts(firmware):
    """The parts of the file `firmware`, by name, each as it is sent."""
    found, name = {}, None
    with open(firmware, encoding='utf-8') as f:
        for line in f:
            head = re.fullmatch(r'\{\{(\w+)\}\}\n', line)
            if head:
                name = head[1]
                if name in found:
                    sys.exit('%s: the part %s is there twice' % (firmware, name))
                found[name] = ''
            elif name:
                found[name] += line
    return {name: joined(text) for name, text in found.items()}


def whole(name):
    """The text of the file `name`, with the files that it names as %name%, of the same folder, in their places."""
    with open(name, encoding='utf-8') as f:      # the names of the authors; the page itself is ASCII, pack() sees to it
        return re.sub(r'^%([\w.]+)%\n', lambda m: whole(os.path.join(os.path.dirname(name), m[1])), f.read(), flags=re.M)


def page(firmware, source=PAGE):
    """The page `source` for the firmware whose parts are in the file `firmware`, as it is sent."""
    own = parts(firmware)
    used = set()

    def part(m):
        used.add(m[1])
        return own.get(m[1], '')
    text = re.sub(r'\{\{(\w+)\}\}', part, joined(whole(source)))
    if set(own) - used:
        sys.exit('%s: no {{%s}} in the page' % (firmware, '}}, {{'.join(sorted(set(own) - used))))
    return text


def pack(text):
    """The HTTP answer for the page `text`."""
    body = min((compress(text.encode('ascii'), level) for level in range(1, 10)), key=len)
    head = ('HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Encoding: gzip\r\n'
            'X-Frame-Options: DENY\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: %d\r\n\r\n' % len(body))
    return head.encode('ascii') + body


def main():
    beside = 4 * (int(sys.argv[4]) if len(sys.argv) > 4 else BESIDE)
    answer = pack(page(sys.argv[1]))
    data = bytes(2) + answer
    data += bytes(-len(data) % 4)
    with open(sys.argv[3], 'wb') as f:
        f.write(data[:beside])
    rest = data[beside:] or bytes(4)
    words = ['0x%08x' % w for w in struct.unpack('<%dI' % (len(rest) // 4), rest)]
    with open(sys.argv[2], 'w') as f:
        f.write('/* Made from the web page of the SD16 and %s by pack_page.py. Do not edit. */\n#define PAGE_LEN %du\n' % (sys.argv[1], len(answer)))
        f.write('static const uint32_t page_rest[] = {\n%s };\n' % ',\n'.join(', '.join(words[i:i + 10]) for i in range(0, len(words), 10)))
    print('web page: %d bytes, %d of them beside the program' % (len(answer), min(len(answer), beside - 2)))


if __name__ == '__main__':
    main()
