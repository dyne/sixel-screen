# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
"""Independent RGB/SIXEL replay across completed geometry boundaries."""
import base64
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
import zlib
sys.dont_write_bytecode = True
from plain_decode import decode

presenter, artifact_dir = sys.argv[1:]
artifacts = Path(artifact_dir)
artifacts.mkdir(exist_ok=True)
results = []
active = set()


def selected(offer):
    mask = offer & 23
    return mask if mask & 5 == 5 else mask & ~2


class Peer:
    def __init__(self,name,offer,canvas=(64,48,8,6),source=(80,60)):
        self.name,self.features,self.canvas,self.source=name,selected(offer),canvas,source
        self.master,self.slave=os.openpty()
        self.resize(canvas)
        self.before=termios.tcgetattr(self.slave)
        self.flags=fcntl.fcntl(self.slave,fcntl.F_GETFL)
        self.process=subprocess.Popen([presenter,str(self.slave),*map(str,source)],
            pass_fds=(self.slave,),stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,bufsize=0)
        active.add(self.process)
        self.wire=bytearray(); self.states=[]; self.mode_replies=0
        deadline=time.monotonic()+2
        while b'\x1b[c' not in self.wire:
            assert time.monotonic()<deadline
            if select.select([self.master],[],[],.01)[0]: self.drain()
        self.send(f'\x1b[=1;{offer};96s\x1b[?63;4c'.encode())
        assert self.line()==b'FIXTURES 2\n'
        assert self.line()==f'OPEN {self.features}\n'.encode()

    def resize(self,geometry):
        w,h,columns,rows=geometry
        fcntl.ioctl(self.slave,termios.TIOCSWINSZ,struct.pack('HHHH',rows,columns,w,h))

    def drain(self):
        while select.select([self.master],[],[],0)[0]: self.wire.extend(os.read(self.master,65536))
        count=self.wire.count(b'\x1b[?80$p')
        while self.mode_replies<count:
            self.send(b'\x1b[?80;2$y'); self.mode_replies+=1

    def send(self,data): assert os.write(self.master,data)==len(data)

    def line(self,drain=True):
        data=b''; deadline=time.monotonic()+5
        while not data.endswith(b'\n'):
            assert time.monotonic()<deadline,self.name+': fixture deadline'
            ready=select.select([self.process.stdout,self.master] if drain else [self.process.stdout],[],[],.01)[0]
            if self.master in ready: self.drain()
            if self.process.stdout in ready:
                byte=os.read(self.process.stdout.fileno(),1)
                assert byte,(self.name,data,self.process.poll(),self.process.stderr.read())
                data+=byte
        if drain: self.drain()
        return data

    def call(self,command,drain=True):
        self.process.stdin.write((command+'\n').encode())
        state=json.loads(self.line(drain)); self.states.append(state)
        assert state['count']+bool(state['inflight'])<=2,state
        assert max(state['latest'],state['pending'])<=4096*4096*3
        return state

    def submit(self,seed=1,drain=True): return self.call(f's {seed}',drain)
    def poll(self,timeout=20,drain=True): return self.call(f'p {timeout}',drain)
    def ack(self,frame):
        self.send(f'\x1b[={frame}n'.encode())
        return self.poll()

    def wait_canvas(self,geometry,sequence):
        deadline=time.monotonic()+4
        while True:
            state=self.poll(50)
            if state['caps']==list(geometry) and not state['active'] and not state['pending']: break
            assert time.monotonic()<deadline,(self.name,state)
        assert state['sequence']==sequence,state
        return state

    def close(self):
        self.process.stdin.write(b'q\n')
        assert self.line()==b'CLOSE 0\n'
        assert self.process.wait(timeout=2)==0
        assert termios.tcgetattr(self.slave)==self.before
        assert fcntl.fcntl(self.slave,fcntl.F_GETFL)==self.flags
        (artifacts/(self.name+'.wire')).write_bytes(self.wire)
        (artifacts/(self.name+'.states.json')).write_text(json.dumps(self.states,indent=2)+'\n')

    def cleanup(self):
        if self.process.poll() is None: self.process.kill()
        self.process.communicate(timeout=2); active.discard(self.process)
        os.close(self.master); os.close(self.slave)


def expected(peer,width,height,seed):
    sw,sh=peer.source
    data=bytearray(width*height*3)
    for y in range(min(sh,height)):
        for x in range(min(sw,width)):
            v=y*sw+x+1+seed*7919
            v=(v^(v<<13))&0xffffffff; v^=v>>17; v=(v^(v<<5))&0xffffffff
            rgb=(v&255,(v>>8)&255,(v>>16)&255) if peer.features&1 else tuple(255 if v&bit else 0 for bit in (1,2,4))
            data[(y*width+x)*3:(y*width+x+1)*3]=bytes(rgb)
    return data


def replay(peer,frames):
    tokens=list(re.finditer(rb'\x1bP[^\x1b]*\x1b\\|\x1b\[=[0-9;]+[twvn]',peer.wire))
    geometry=peer.canvas; announce=None; stage=None; decoded=[]; geometries=[]
    has_geometry=bool(peer.features&17)
    previous=b''; previous_end=None
    assert len(re.findall(rb'\x1bP',peer.wire))==sum(t[0].startswith(b'\x1bP') for t in tokens)
    for token in tokens:
        data=token[0]
        if data==b'\x1b[=1w':
            assert peer.features&2
        elif data.endswith(b't'):
            values=list(map(int,data[3:-1].split(b';')))
            assert values[0]==1 and has_geometry
            if peer.features&2: assert previous==b'\x1b[=1w'
            geometry=tuple(values[1:]); geometries.append(geometry); announce=geometry
        elif data.startswith(b'\x1bP'):
            assert not has_geometry or announce is not None
            width,height,columns,rows=geometry
            if peer.features&1:
                match=re.fullmatch(rb'\x1bP=1;0;0;(\d+);(\d+);(\d+)r([A-Za-z0-9+/]+)\x1b\\',data)
                assert match,'new canvas must use one full RGB rectangle'
                w,h,count=map(int,match.groups()[:3]); payload=match[4]
                assert (w,h)==(width,height)
                compressed=base64.b64decode(payload+b'='*(-len(payload)%4),validate=True)
                assert len(compressed)==count and base64.b64encode(compressed).rstrip(b'=')==payload
                decoder=zlib.decompressobj(); stage=decoder.decompress(compressed,w*h*3+1)
                assert decoder.eof and not decoder.unused_data and not decoder.unconsumed_tail
            else:
                w,h,stage=decode(data)
                assert (w,h)==(width,height)
            assert len(stage)==width*height*3
            if not peer.features&4:
                want_geo,seed=frames[len(decoded)]
                assert geometry==want_geo
                assert max(abs(a-b) for a,b in zip(stage,expected(peer,width,height,seed)))<=(0 if peer.features&1 else 8)
                decoded.append(geometry); stage=None; announce=None
        elif data.endswith(b'n'):
            assert peer.features&4 and stage is not None
            assert previous.startswith(b'\x1bP') and previous_end==token.start(),'marker was spliced'
            frame=int(data[3:-1]); assert frame==len(decoded)+1
            want_geo,seed=frames[len(decoded)]; width,height=geometry[:2]
            assert geometry==want_geo
            assert max(abs(a-b) for a,b in zip(stage,expected(peer,width,height,seed)))<=(0 if peer.features&1 else 8)
            decoded.append(geometry); stage=None; announce=None
        else: assert False,('unexpected dependent/cursor command',data[:100])
        previous=data; previous_end=token.end()
    assert len(decoded)==len(frames) and stage is None
    assert geometries==[g for g,_ in frames] if has_geometry else not geometries
    if not peer.features&2: assert b'\x1b[=1w' not in peer.wire
    if not peer.features&4: assert not re.search(rb'\x1b\[=\d+n',peer.wire)
    return dict(frames=len(decoded),geometries=geometries)


def run(name,function,**options):
    peer=Peer(name,**options)
    try:
        details=function(peer); peer.close()
        results.append(dict(name=name,failures=0,**details))
    finally: peer.cleanup()


def live(peer):
    initial=peer.canvas
    peer.submit()
    grown=(96,72,12,9)
    peer.resize(grown); peer.wait_canvas(grown,2)
    if peer.features&4:
        peer.send(b'\x1b[=1n\x1b[=1x'); assert not peer.poll()['reference']
        peer.ack(2)
    grid=(96,72,6,9)
    peer.resize(grid); peer.wait_canvas(grid,3)
    if peer.features&4: peer.ack(3)
    for invalid in ((95,72,6,9),(0,72,6,9),(4097,72,1,1),(96,72,0,9)):
        peer.resize(invalid); state=peer.poll()
        assert state['caps']==list(grid) and state['sequence']==3,state
        assert state['event'] and state['event'][-1]==0,state
    final=(128,80,16,10)
    peer.resize(final); peer.wait_canvas(final,4)
    if peer.features&4: peer.ack(4)
    assert any(s['event'] and s['event'][-1]==1 for s in peer.states)
    return replay(peer,[(g,1) for g in (initial,grown,grid,final)])


def fixed_rgb(peer):
    peer.submit(); peer.resize((96,72,12,9))
    state=peer.poll()
    assert state['caps']==list(peer.canvas) and state['event'][-1]==0
    assert peer.submit()['sequence']==1
    return replay(peer,[(peer.canvas,1)])


def short_write(peer):
    state=peer.submit(drain=False)
    assert state['result']==3 and state['active'] and 0<state['offset']<state['packet'],state
    for geometry in ((160,128,10,8),(128,96,8,6),(192,144,12,9)):
        peer.resize(geometry); state=peer.poll(0,drain=False)
        assert state['caps']==list(peer.canvas) and state['event'][-1]==0,state
    state=peer.submit(2,drain=False)
    assert state['result']==0 and state['latest']==peer.source[0]*peer.source[1]*3
    final=(192,144,12,9)
    peer.wait_canvas(final,2)
    if peer.features&4:
        peer.send(b'\x1b[=1n\x1b[=1x'); assert not peer.poll()['reference']
        peer.ack(2)
    return replay(peer,[(peer.canvas,1),(final,2)])


def stalled_window(peer):
    peer.submit()
    first=(80,64,10,8)
    peer.resize(first); assert peer.wait_canvas(first,2)['count']==2
    final=None
    for geometry in ((96,72,12,9),(128,80,16,10),(144,96,18,12)):
        final=geometry; peer.resize(geometry); state=peer.poll()
        assert state['sequence']==2 and state['count']==2 and state['pending'],state
        assert state['caps']==list(first),state
    peer.send(b'\x1b[=999999n'); assert peer.poll()['sequence']==2
    peer.ack(1)
    state=peer.wait_canvas(final,3)
    assert state['count']==2 and not state['reference'],state
    peer.ack(2); assert not peer.poll()['reference']
    peer.ack(3)
    return replay(peer,[(peer.canvas,1),(first,1),(final,1)])


def smoke(peer):
    state=peer.submit(); assert state['result']==0
    if peer.features&4: peer.ack(1)
    return replay(peer,[(peer.canvas,1)])


try:
    run('live-only',live,offer=16)
    run('all-features',live,offer=23)
    run('rgb-fixed-startup',fixed_rgb,offer=1)
    run('plain-short-old-write',short_write,offer=16,canvas=(256,256,16,16),source=(320,300))
    run('rgb-short-old-write',short_write,offer=23,canvas=(256,256,16,16),source=(320,300))
    run('resize-stalled-ack-window',stalled_window,offer=23)
    for offer in range(32):
        run(f'production-offer-{offer}',smoke,offer=offer,canvas=(8,6,2,2),source=(10,8))
finally: assert not active,'unsettled fixture processes'
(artifacts/'summary.json').write_text(json.dumps(results,indent=2)+'\n')
print(f'plus_resize: {len(results)} PTY cases including all32 offer masks, {sum(x["frames"] for x in results)} decoded frames, 2 queued-event fixtures, 0 failures; 0 held operations')
