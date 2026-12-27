"""Bounded Windows x64 leaf-PC sampler for a launched F355 run (no dependencies).

Samples the highest-CPU thread using SuspendThread/GetThreadContext/ResumeThread.
This is wall-time sampling, not ETW CPU accounting or an inclusive call tree.
Use unprofiled repeated runs for speed measurements. MSVC /MAP resolves symbols;
unknown modules and folded/inlined functions are reported without invented detail.
"""
import argparse
import bisect
import ctypes as c
from ctypes import wintypes as w
from collections import Counter
import hashlib
import json
from pathlib import Path
import random
import re
import struct
import time


def symbols(path):
    text=path.read_text(errors='replace')
    base=int(re.search(r'Preferred load address is ([0-9a-fA-F]+)',text)[1],16)
    rows={}
    for line in text.splitlines():
        m=re.match(r'\s+[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\s+f\s+(?:i\s+)?(.+)',line)
        if m:rows.setdefault(int(m[2],16)-base,(m[1],m[3].strip()))
    return sorted(rows),rows


def prepare(map_path,exe_path):
    """Resolve the large linker map and identities before a short launch/gate."""
    addresses,names=symbols(map_path)
    text=map_path.read_text(errors='replace')
    preferred=int(re.search(r'Preferred load address is ([0-9a-fA-F]+)',text)[1],16)
    symbol=re.search(r'^\s+[0-9a-fA-F]{4}:[0-9a-fA-F]+\s+\?p_sh4rcb@@3PEAUSh4RCB@@EA\s+([0-9a-fA-F]{16})',text,re.M)
    audio_origin=re.search(r'^\s+[0-9a-fA-F]{4}:[0-9a-fA-F]+\s+\?origin@\?[^@\s]+@f355audio@@3_JA\s+([0-9a-fA-F]{16})',text,re.M)
    return dict(addresses=addresses,names=names,executable=str(exe_path.resolve()),
        executable_sha256=hashlib.sha256(exe_path.read_bytes()).hexdigest(),
        map_sha256=hashlib.sha256(map_path.read_bytes()).hexdigest(),
        rcb_rva=int(symbol[1],16)-preferred if symbol else None,
        audio_origin_rva=int(audio_origin[1],16)-preferred if audio_origin else None)


def await_input_frame(pid,run,frame,timeout=300):
    """Wait for the exact run's applied input marker while holding its process."""
    meta=json.loads((run/'run.json').read_text(encoding='utf-8-sig'))
    if meta['pid']!=pid or meta['static_policy']!='strict' or meta['static_mode']=='off':
        raise ValueError('Frame-gated profiling requires this strict native run')
    if frame<1 or timeout<=0:raise ValueError('Invalid profile start bound')
    k=c.WinDLL('kernel32',use_last_error=True)
    k.OpenProcess.argtypes=[w.DWORD,w.BOOL,w.DWORD];k.OpenProcess.restype=w.HANDLE
    k.WaitForSingleObject.argtypes=[w.HANDLE,w.DWORD];k.WaitForSingleObject.restype=w.DWORD
    k.CloseHandle.argtypes=[w.HANDLE];k.CloseHandle.restype=w.BOOL
    handle=k.OpenProcess(0x100000|0x1000,False,pid)
    if not handle:raise c.WinError(c.get_last_error())
    start=time.monotonic();path=run/'menu-events.jsonl'
    try:
        while time.monotonic()-start<timeout:
            status=k.WaitForSingleObject(handle,0)
            if status==0:raise ValueError('Native process ended before profile start')
            if status!=258:raise c.WinError(c.get_last_error())
            if path.exists():
                # A concurrently written final line is not yet an event.
                complete=path.read_text().rpartition('\n')[0].splitlines()
                rows=[json.loads(line) for line in complete]
                inputs=[row for row in rows if row['type']=='input' and row['frame']>=frame]
                if inputs:return dict(run=str(run),requested_frame=frame,observed_input_frame=inputs[-1]['frame'])
            time.sleep(0.25)
        raise TimeoutError('Native run has not reached the requested profile frame yet')
    finally:k.CloseHandle(handle)


def sample(pid,seconds,output,map_path,guest_state=False,*,prepared=None,refresh_seconds=2,guest_registers=False,audio_clock=False,interval_ms=(3,7)):
    if c.sizeof(c.c_void_p)!=8:raise ValueError('Requires 64-bit Python')
    if seconds<=0 or not .02<=refresh_seconds<=10:raise ValueError('Invalid sampling duration/refresh')
    if guest_registers and not guest_state:raise ValueError('Guest registers require guest-state sampling')
    if audio_clock and not guest_state:raise ValueError('Audio clock binding requires guest-state sampling')
    if len(interval_ms)!=2 or not 1<=interval_ms[0]<=interval_ms[1]<=1000:raise ValueError('Invalid sample interval')
    k=c.WinDLL('kernel32',use_last_error=True)
    def api(name,args,result):
        f=getattr(k,name);f.argtypes=args;f.restype=result;return f
    snapshot=api('CreateToolhelp32Snapshot',[w.DWORD,w.DWORD],w.HANDLE)
    close=api('CloseHandle',[w.HANDLE],w.BOOL)
    open_thread=api('OpenThread',[w.DWORD,w.BOOL,w.DWORD],w.HANDLE)
    suspend=api('SuspendThread',[w.HANDLE],w.DWORD)
    resume=api('ResumeThread',[w.HANDLE],w.DWORD)
    context=api('GetThreadContext',[w.HANDLE,c.c_void_p],w.BOOL)
    times=api('GetThreadTimes',[w.HANDLE]+[c.POINTER(c.c_uint64)]*4,w.BOOL)
    process=api('OpenProcess',[w.DWORD,w.BOOL,w.DWORD],w.HANDLE)(0x100000|0x1000|(0x10 if guest_state else 0),False,pid)
    if not process:raise c.WinError(c.get_last_error())
    wait=api('WaitForSingleObject',[w.HANDLE,w.DWORD],w.DWORD)
    exit_code=api('GetExitCodeProcess',[w.HANDLE,c.POINTER(w.DWORD)],w.BOOL)
    class Thread(c.Structure):
        _fields_=[('size',w.DWORD),('usage',w.DWORD),('tid',w.DWORD),('pid',w.DWORD),('base',w.LONG),('delta',w.LONG),('flags',w.DWORD)]
    class Module(c.Structure):
        _fields_=[('size',w.DWORD),('id',w.DWORD),('pid',w.DWORD),('global_',w.DWORD),('usage',w.DWORD),('base',c.c_void_p),('length',w.DWORD),('handle',w.HMODULE),('name',w.WCHAR*256),('path',w.WCHAR*260)]
    def entries(flag,kind,first,next_):
        h=snapshot(flag,pid);row=kind();row.size=c.sizeof(row)
        if h==c.c_void_p(-1).value:raise c.WinError(c.get_last_error())
        try:
            a=api(first,[w.HANDLE,c.POINTER(kind)],w.BOOL);b=api(next_,[w.HANDLE,c.POINTER(kind)],w.BOOL)
            ok=a(h,c.byref(row))
            while ok:
                yield kind.from_buffer_copy(row)
                ok=b(h,c.byref(row))
        finally:close(h)
    modules=[dict(base=m.base,size=m.length,name=m.name,path=m.path) for m in entries(8,Module,'Module32FirstW','Module32NextW')]
    exe=next(m for m in modules if m['name'].lower()=='flycast.exe')
    prepared=prepared or prepare(map_path,Path(exe['path']))
    if Path(prepared['executable']).resolve()!=Path(exe['path']).resolve():raise ValueError('Prepared executable differs from process')
    addresses,names=prepared['addresses'],prepared['names']
    exe_hash=prepared['executable_sha256'];map_hash=prepared['map_sha256']
    guest_address=None;guest_rows=[]
    audio_origin_ns=None
    if guest_state:
        # Pinned Windows x64 layout: RAM_SIZE_MAX=32 MiB, 8-byte FPCB entries,
        # 64 KiB pad including the 512-byte Sh4Context. Only this game's host
        # process is read; no guest code is instrumented or altered.
        if prepared['rcb_rva'] is None:raise ValueError('Pinned Sh4RCB global missing from map')
        read_memory=api('ReadProcessMemory',[w.HANDLE,c.c_void_p,c.c_void_p,c.c_size_t,c.POINTER(c.c_size_t)],w.BOOL)
        def read_at(address,size):
            data=c.create_string_buffer(size);received=c.c_size_t()
            if not read_memory(process,address,data,size,c.byref(received)) or received.value!=size:
                raise c.WinError(c.get_last_error())
            return data.raw
        ready_deadline=time.perf_counter()+5
        while True:
            rcb=struct.unpack('<Q',read_at(exe['base']+prepared['rcb_rva'],8))[0]
            if rcb:break
            if wait(process,0)!=258 or time.perf_counter()>=ready_deadline:raise ValueError('Guest CPU is not initialized')
            time.sleep(.005)
        guest_address=rcb+0x0800fe00
        initial=read_at(guest_address+0x148,48)
        if struct.unpack_from('<I',initial,16)[0]&~0x003fffff:raise ValueError('Unexpected FPSCR layout')
    handles={};start=time.perf_counter();refresh=0;next_report=0;selected=None;previous={};counts=Counter();buckets={};errors=0;guest_times=[];register_rows=[];guest_read_error=None
    # AMD64 CONTEXT_CONTROL: ContextFlags offset 48, Rip offset 248, 16-byte alignment.
    raw=c.create_string_buffer(1248);ptr=(c.addressof(raw)+15)&~15
    c.c_uint32.from_address(ptr+48).value=0x100001
    def cpu(h):
        values=[c.c_uint64() for _ in range(4)]
        return (values[2].value+values[3].value) if times(h,*map(c.byref,values)) else 0
    def report(complete):
        grouped=Counter();functions=Counter();resolved={}
        for (tid,ip),n in counts.items():
            module=next((m for m in modules if m['base']<=ip<m['base']+m['size']),None)
            name,obj='unknown','unknown'
            if module==exe:
                rva=ip-exe['base'];index=bisect.bisect_right(addresses,rva)-1
                if index>=0:
                    name,obj=names[addresses[index]]
                    resolved[str(ip)]=[name,obj]
            elif module:name=obj=module['name']
            grouped[obj]+=n;functions[(name,obj)]+=n
        result=dict(schema=1,complete=complete,pid=pid,wall_seconds=time.perf_counter()-start,
            executable_sha256=exe_hash,map_sha256=map_hash,samples=sum(counts.values()),errors=errors,
            method=f'randomized {interval_ms[0]}-{interval_ms[1]}ms wall sampling of highest recent CPU thread; leaf PC only',
            thread_refresh_seconds=refresh_seconds,sample_started_perf_counter=start,
            modules=modules,objects=grouped.most_common(),functions=[dict(symbol=n,object=o,samples=v) for (n,o),v in functions.most_common(100)],
            raw=[[tid,ip,n] for (tid,ip),n in counts.items()],buckets=buckets,
            resolved_ips=resolved)
        if guest_state:result.update(guest_samples=guest_rows,guest_context_address=guest_address,
            guest_sample_seconds=guest_times,
            guest_semantics='Rows [host_ip,guest_pc,fpscr,cycle_counter]; guarded next PC or current direct-region entry, not an instruction-retirement trace.',
            guest_layout=dict(rcb_context=0x0800fe00,pc=0x148,fpscr=0x158,cycle_counter=0x174))
        if guest_registers:result.update(guest_registers=register_rows,guest_registers_offset=0xc0,
            guest_registers_semantics='Parallel r0-r15 rows; interpret with the selected host thread, not as instruction boundaries or atomic snapshots of other threads.')
        if audio_clock:result.update(audio_origin_steady_ns=audio_origin_ns,
            audio_clock_semantics='Pinned Windows MSVC steady_clock and Python perf_counter share QPC; subtract origin/1e9 from absolute sample times to align with audio-timing.jsonl.')
        return result
    try:
        while wait(process,0)==258 and time.perf_counter()-start<seconds:
            elapsed=time.perf_counter()-start
            if elapsed>=refresh:
                for t in entries(4,Thread,'Thread32First','Thread32Next'):
                    if t.pid==pid and t.tid not in handles:
                        h=open_thread(0x0002|0x0008|0x0040,False,t.tid)
                        if h:handles[t.tid]=h
                current={tid:cpu(h) for tid,h in handles.items()}
                selected=max(current,key=lambda tid:current[tid]-previous.get(tid,0)) if current else None
                previous=current;refresh=elapsed+refresh_seconds
            if elapsed>=next_report:
                output.write_text(json.dumps(report(False),indent=2)+'\n')
                next_report=elapsed+2
            if selected is not None:
                h=handles[selected]
                if suspend(h)!=0xffffffff:
                    try:
                        if context(h,ptr):
                            ip=c.c_uint64.from_address(ptr+248).value;counts[selected,ip]+=1
                            bucket=buckets.setdefault(str(int(elapsed)//10),Counter());bucket[str(ip)]+=1
                            if guest_state:
                                try:
                                    data=read_at(guest_address+0x148,48)
                                    registers=struct.unpack('<16I',read_at(guest_address+0xc0,64)) if guest_registers else None
                                    guest_rows.append([ip,struct.unpack_from('<I',data)[0],struct.unpack_from('<I',data,16)[0],struct.unpack_from('<i',data,44)[0]])
                                    guest_times.append(elapsed)
                                    if guest_registers:register_rows.append(registers)
                                except OSError as error:
                                    # The host can release guest memory before process exit.
                                    # Retain the partial profile and report the read failure.
                                    errors+=1;guest_read_error=str(error)
                        else:errors+=1
                    finally:resume(h)
                else:errors+=1
            if guest_read_error:break
            time.sleep(random.uniform(*interval_ms)/1000)
        if audio_clock:
            if prepared.get('audio_origin_rva') is None:raise ValueError('Pinned audio origin missing from map')
            # Read once after sampling; no audio or guest hot path is modified.
            # A zero origin means audio diagnostics or the first scanout is absent.
            audio_origin_ns=struct.unpack('<q',read_at(exe['base']+prepared['audio_origin_rva'],8))[0]
            if not 0<audio_origin_ns/1e9<=time.perf_counter():raise ValueError('Audio origin is unavailable or uses a different clock')
    finally:
        ended=w.DWORD(259);exit_code(process,c.byref(ended))
        for h in handles.values():close(h)
        close(process)
    result=report(guest_read_error is None);result['process_exit_code']=ended.value
    if guest_read_error:result['guest_read_error']=guest_read_error
    output.write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps({k:result[k] for k in ('samples','errors','wall_seconds','objects')}))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--pid',type=int,required=True);p.add_argument('--seconds',type=float,default=60)
    p.add_argument('--output',type=Path,required=True);p.add_argument('--map',type=Path,default=Path('build/flycast/Release/flycast.map'))
    p.add_argument('--run',type=Path,help='Exact run directory for an applied-input frame gate')
    p.add_argument('--after-frame',type=int,help='Start sampling only after this run applies input at or beyond this scanout')
    p.add_argument('--guest-state',action='store_true',help='Read the pinned x64 shared CPU PC/FP mode while sampling; PC denotes next guarded instruction or direct-region entry')
    p.add_argument('--refresh-seconds',type=float,default=2,help='Highest-CPU thread reselection interval; use a shorter interval for startup diagnostics')
    p.add_argument('--guest-registers',action='store_true',help='Also sample r0-r15 to investigate memory addresses; requires --guest-state')
    p.add_argument('--audio-clock',action='store_true',help='Bind samples to optional audio diagnostics using the pinned host clock; requires --guest-state')
    p.add_argument('--interval-ms',type=float,nargs=2,default=(3,7),metavar=('MIN','MAX'),help='Randomized wall-sample interval, default 3 7; shorter intervals perturb execution more')
    a=p.parse_args()
    if (a.run is None)!=(a.after_frame is None):p.error('--run and --after-frame must be supplied together')
    prepared=prepare(a.map,a.map.parent/'flycast.exe')
    gate=await_input_frame(a.pid,a.run,a.after_frame) if a.run else None
    a.output.parent.mkdir(parents=True,exist_ok=True);sample(a.pid,a.seconds,a.output,a.map,a.guest_state,prepared=prepared,refresh_seconds=a.refresh_seconds,guest_registers=a.guest_registers,audio_clock=a.audio_clock,interval_ms=a.interval_ms)
    if gate:
        result=json.loads(a.output.read_text());result['frame_gate']=gate
        a.output.write_text(json.dumps(result,indent=2)+'\n')
