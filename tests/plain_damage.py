# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Compose standard cursor-positioned SIXEL with real PTY cell geometry.
Each candidate is compared with a forced full-frame baseline and two decoders.
"""
import fcntl
import json
import os
from pathlib import Path
import re
import select
import struct
import subprocess
import sys
import termios
import time

sys.dont_write_bytecode = True
from plain_decode import decode
presenter, oracle, directory = sys.argv[1:]
artifacts = Path(directory)
artifacts.mkdir(exist_ok=True)
colors = [(255,0,0),(0,255,0),(0,0,255),(255,255,0),
          (255,0,255),(0,255,255),(255,255,255),(0,0,0)]


def run(name, commands, baseline=False, initial_zero=False):
    master, slave = os.openpty()
    process = None
    before = termios.tcgetattr(slave)
    flags = fcntl.fcntl(slave, fcntl.F_GETFL)
    scene = [[colors[(13*x+7*y+(x*y)%19)%8] for x in range(96)] for y in range(90)]
    canvas = b''
    active_palette = None
    geometry = (6,12,0,0) if initial_zero else (9,12,96,90)
    effective = (96,96) if initial_zero else (96,90)
    wire = b''
    outcomes = []
    try:
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', *geometry))
        process = subprocess.Popen([presenter, str(slave), str(int(baseline))],
            pass_fds=(slave,), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, bufsize=0)
        def pump(marker, hold=False):
            nonlocal wire
            captured = b''
            deadline = time.monotonic() + 3
            while True:
                assert time.monotonic() < deadline, (name, marker, 'deadline')
                ready = select.select([process.stdout] if hold else [master,process.stdout], [], [], .01)[0]
                if master in ready:
                    block = os.read(master,65536)
                    captured += block
                    wire += block
                    if b'\x1b[c' in block:
                        os.write(master,b'\x1b[?63;4c')
                    if b'\x1b[?6$p' in block:
                        os.write(master,b'\x1b[?6;2$y')
                    if b'\x1b[?80$p' in block:
                        os.write(master,b'\x1b[?80;2$y')
                if process.stdout in ready:
                    line = process.stdout.readline()
                    if not line:
                        raise AssertionError((name,marker,process.wait(timeout=1),process.stderr.read()))
                    assert line.startswith(marker), (name,marker,line,process.poll())
                    while select.select([master],[],[],0)[0]:
                        block = os.read(master,65536)
                        captured += block
                        wire += block
                    return captured, line
        pump(b'OPEN')
        for step, command in enumerate(commands):
            if command == 'w':
                # Poll both changes on a static scene, with no present between them.
                for size in ((7,9,72,70), geometry):
                    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', *size))
                    process.stdin.write(b's'); process.stdin.flush()
                    captured, line = pump(b'RESIZE ')
                    assert tuple(map(int, line.split()[1:])) == size, (name,line,size)
                    assert b'\x1bP' not in captured, (name,'pixel output during resize poll')
                continue
            if command == 'g':
                geometry = (10,12,96,90)  # cell height 10 -> 9
                effective = (96,90)
            if command == 'r':
                geometry = (8,10,80,72)
                effective = (80,72)
            if command == 'z':
                geometry = (7,13,0,0) if initial_zero else (9,11,0,0)
                effective = (104,112) if initial_zero else (88,81)
            if command == 'm':
                geometry = (8,14,0,0)
                effective = (112,128)
            if command == 'X':
                geometry = (9,12,4097,90)
                effective = (4097,90)
            if command == 'h':
                geometry = (9,12,96,90)
                effective = (96,90)
            fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', *geometry))
            if command in 'itebn':
                x,y = {'i':(25,21),'t':(25,21),'e':(95,34),'b':(37,89),'n':(33,25)}[command]
                scene[y][x] = colors[5 if command == 't' else 0 if command == 'b' else 6]
            if command == 'p':
                for y in range(8,20):
                    for x in range(8,20): scene[y][x] = (120,60,180)
            process.stdin.write(command.encode()); process.stdin.flush()
            captured, line = pump(b'STEP '+command.encode(), hold=command=='t')
            (artifacts/f'{name}-{step}-{command}.wire').write_bytes(captured)
            matches = list(re.finditer(rb'\x1b\[\?80([hl])\x1b\[(?:(\d+);(\d+))?H(\x1bP[^\x1b]*\x1b\\)',captured))
            all_packets = re.findall(rb'\x1bP[^\x1b]*\x1b\\',captured)
            assert len(matches) == len(all_packets), (name,command,'unpositioned packet')
            width,height = effective
            modes = []
            for index, match in enumerate(matches):
                mode,row,column,packet = match.groups()
                patch = mode == b'l'
                definitions = {int(v[0]):tuple(map(int,v[1:])) for v in
                    re.findall(rb'#(\d+);2;(\d+);(\d+);(\d+)',packet)}
                path = artifacts/f'{name}-{step}-{index}.sixel'
                path.write_bytes(packet)
                pw,ph,pixels = decode(packet)
                independent = subprocess.run([oracle,path],capture_output=True,check=True).stdout
                dimensions, oracle_pixels = independent.split(b'\n',1)
                assert dimensions == f'{pw} {ph}'.encode()
                assert len(pixels) == len(oracle_pixels)
                assert max(abs(a-b) for a,b in zip(pixels,oracle_pixels)) <= 1
                if patch:
                    # Check register identity as well as RGB composition: a
                    # receiver retaining indexed pixels must not recolor the
                    # previous image outside this patch.
                    assert definitions == active_palette, (name,command,'palette registers')
                    cw,ch = geometry[2]//geometry[1],geometry[3]//geometry[0]
                    x,y = (int(column)-1)*cw,(int(row)-1)*ch
                    assert x >= 0 and y >= 0
                    assert ph % 6 == 0, (name,command,'band padding')
                    assert y+ph+ch <= height, (name,command,'bottom scrolling')
                    assert x+pw <= width and y+ph <= height
                    assert len(canvas) == width*height*3
                else:
                    active_palette = definitions
                    assert (pw,ph)==(width,height), (name,command,pw,ph,width,height)
                    x=y=0
                    canvas=bytes(width*height*3)
                canvas=bytearray(canvas)
                for offset in range(ph):
                    at=((y+offset)*width+x)*3
                    canvas[at:at+pw*3]=pixels[offset*pw*3:(offset+1)*pw*3]
                canvas=bytes(canvas)
                modes.append('patch' if patch else 'full')
            if command == 'X':
                assert line.split()[2:] == [b'2',b'0'], (name,line)
                assert not matches and not captured
            elif command == 't':
                assert line.split()[2:] == [b'3',b'0'], (name,line)
                assert not matches, (name,'zero-write precondition not achieved')
            else:
                expected=bytes(c for y in range(height) for x in range(width)
                    for c in (scene[y][x] if y<90 and x<96 else (0,0,0)))
                assert len(canvas)==len(expected), (name,command,'canvas length')
                assert max(abs(a-b) for a,b in zip(canvas,expected)) <= 8, (name,command,'pixels')
                (artifacts/f'{name}-{step}.rgb').write_bytes(canvas)
            outcomes.append(dict(command=command,bytes=len(captured),modes=modes,
                                 canvas=[width,height],pixels=canvas.hex() if command not in 'tX' else None))
        process.stdin.write(b'q');process.stdin.flush()
        pump(b'CLOSE')
        stdout,stderr=process.communicate(timeout=1)
        assert process.returncode==0,(name,stdout,stderr)
        assert termios.tcgetattr(slave)==before
        assert fcntl.fcntl(slave,fcntl.F_GETFL)==flags
        assert b'\x1b[=' not in wire.replace(b'\x1b[=1s',b'') and b'\x1bP=' not in wire
        (artifacts/f'{name}.wire').write_bytes(wire)
        return outcomes
    finally:
        if process and process.poll() is None:
            process.kill();process.communicate()
        os.close(slave);os.close(master)


commands='fuiebpgrzn'
optimized=run('damage',commands)
baseline=run('baseline',commands,True)
for candidate,full in zip(optimized,baseline):
    command=candidate['command']
    assert candidate['pixels']==full['pixels'], (command,'composed differs from baseline')
    if command=='u': assert candidate['bytes']==0 and candidate['modes']==[]
    elif command in 'ie':
        assert candidate['modes']==['patch'], (command,candidate['modes'])
        assert candidate['bytes']<full['bytes'], (command,candidate['bytes'],full['bytes'])
    else: assert candidate['modes']==['full'], (command,candidate['modes'])
pressure=run('pressure','fitv')
assert pressure[-1]['modes']==['patch','full'], pressure[-1]['modes']
fallback=run('cell-only-defaults','fzmn',initial_zero=True)
assert all(x['modes']==['full'] for x in fallback)
rejected=run('rejected-resize','fXh')
assert rejected[-1]['modes']==['full']
roundtrip=run('polled-resize-roundtrip','fuwvu')
assert roundtrip[2]['modes']==['full'], ('observed resize round-trip needs full repaint',roundtrip[2]['modes'])
assert roundtrip[2]['pixels']==roundtrip[0]['pixels']
assert all(roundtrip[i]['bytes']==0 for i in (1,3))
cases=(optimized,baseline,pressure,fallback,rejected,roundtrip)
summary=dict(cases=len(cases),submissions=sum(map(len,cases)),
    failures=0,heldOperations=0,optimized=[{k:v for k,v in x.items() if k!='pixels'} for x in optimized],
    baseline=[{k:v for k,v in x.items() if k!='pixels'} for x in baseline],
    pressure=[{k:v for k,v in x.items() if k!='pixels'} for x in pressure],
    fallback=[{k:v for k,v in x.items() if k!='pixels'} for x in fallback],
    rejected=[{k:v for k,v in x.items() if k!='pixels'} for x in rejected],
    roundtrip=[{k:v for k,v in x.items() if k!='pixels'} for x in roundtrip])
(artifacts/'damage-summary.json').write_text(json.dumps(summary,indent=2)+'\n')
print(f'plain_damage: {summary["cases"]} cases, {summary["submissions"]} submissions, 0 failed/skipped; 0 held operations')
