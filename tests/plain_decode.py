# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Independent RGB-palette SIXEL packet replay for the PTY fixtures."""
import re


def decode(packet):
    body = packet[packet.index(b'q') + 1:-2].decode('ascii')
    palette, painted = {}, {}
    x = y = color = 0
    width = height = 0
    tokens = re.findall(r'![0-9]+[?-~]|#[0-9]+(?:;[0-9]+)*|"[0-9;]+|[$-]|[?-~]', body)
    assert ''.join(tokens) == body, repr(body)
    for token in tokens:
        if token[0] == '"':
            aspect_x, aspect_y, width, height = map(int, token[1:].split(';'))
            assert aspect_x == aspect_y == 1
        elif token[0] == '#':
            values = list(map(int, token[1:].split(';')))
            color = values[0]
            if len(values) > 1:
                assert len(values) == 5 and values[1] == 2
                palette[color] = tuple((channel * 255 + 50)//100 for channel in values[2:])
        elif token == '$':
            x = 0
        elif token == '-':
            x = 0
            y += 6
        else:
            count, char = (int(token[1:-1]), token[-1]) if token[0] == '!' else (1, token)
            assert 0 < count <= 4096
            bits = ord(char) - 63
            for column in range(x, x + count):
                for bit in range(6):
                    if bits & (1 << bit) and column < width and y + bit < height:
                        painted[column, y + bit] = palette[color]
            x += count
    return width, height, bytes(channel for row in range(height) for column in range(width)
                                for channel in painted.get((column,row),(0,0,0)))
