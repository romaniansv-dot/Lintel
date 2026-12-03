#!/usr/bin/env python3
"""Boot temporary QEMU VMs and confirm visible GOP pixel dimensions via QMP."""
import json, os, pathlib, re, socket, struct, subprocess, sys, tempfile, time
firmware, template = map(pathlib.Path, sys.argv[1:3])

def check(requested, expected):
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d); vars_file=d/'vars.fd'; vars_file.write_bytes(template.read_bytes())
        with vars_file.open('ab') as f: f.truncate(64*1024*1024)
        sockpath=d/'qmp.sock'; screenshot=d/'screen.ppm'; config=d/'display.bin'
        args=['qemu-system-aarch64','-machine','virt','-cpu','cortex-a57','-m','1024',
              '-drive',f'if=pflash,format=raw,readonly=on,file={firmware}',
              '-drive',f'if=pflash,format=raw,file={vars_file}', '-device','ramfb',
              '-display','none','-serial','none','-net','none','-qmp',f'unix:{sockpath},server=on,wait=off']
        if requested is not None:
            config.write_bytes(struct.pack('>II',*requested));args+=['-fw_cfg',f'name=opt/lintel/display,file={config}']
        proc=subprocess.Popen(args,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
        try:
            deadline=time.monotonic()+90
            while not sockpath.exists() and time.monotonic()<deadline:
                if proc.poll() is not None: raise RuntimeError(proc.stderr.read().decode(errors='replace'))
                time.sleep(.2)
            with socket.socket(socket.AF_UNIX,socket.SOCK_STREAM) as sock:
                sock.settimeout(10);sock.connect(str(sockpath));stream=sock.makefile('rwb',buffering=0)
                json.loads(stream.readline());stream.write(b'{"execute":"qmp_capabilities"}\n');json.loads(stream.readline())
                observed=None; consecutive=0
                while time.monotonic()<deadline:
                    stream.write(json.dumps({'execute':'screendump','arguments':{'filename':str(screenshot)}}).encode()+b'\n')
                    while True:
                        line=json.loads(stream.readline())
                        if 'return' in line or 'error' in line: break
                    if screenshot.exists():
                        with screenshot.open('rb') as f:
                            head=f.read(200)
                        match=re.search(rb'^P6\s+(?:#[^\n]*\n\s*)?(\d+)\s+(\d+)\s+255\s',head)
                        if match:
                            observed=tuple(map(int,match.groups()))
                            consecutive = consecutive + 1 if observed == expected else 0
                            if consecutive >= 3:
                                print(f'GOP {requested} -> {observed}: OK',flush=True);return
                    time.sleep(2)
                raise RuntimeError(f'expected {expected}, last observed {observed}, reply={line}')
        finally:
            proc.terminate()
            try: proc.wait(timeout=5)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()

check((1748,804),(1748,804))
check(None,(800,600))
check((50000,50000),(800,600))
