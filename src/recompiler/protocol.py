"""Bounded-step/return-boundary oracle fixtures; all words little endian, RAM private."""
import struct

FIELDS = ([f"r{i}" for i in range(16)] + [f"bank{i}" for i in range(8)] +
          [f"fr{i}_bits" for i in range(16)] + [f"xf{i}_bits" for i in range(16)] +
          "pc sr pr gbr vbr ssr spc sgr dbr fpul fpscr mach macl".split())


def write_suite(path,cases):
    interrupts=any('pending_interrupt' in c for c in cases)
    returns=interrupts or any(c.get('stop_pc') or c['steps']>256 for c in cases)
    with path.open("wb") as f:
        f.write((b"F355OR03" if interrupts else b"F355OR02" if returns else b"F355OR01")+struct.pack("<I",len(cases)))
        for case in cases:
            f.write(struct.pack('<I',case['steps']))
            if returns: f.write(struct.pack('<I',case.get('stop_pc',0)))
            if interrupts: f.write(struct.pack('<I',int(case.get('pending_interrupt',False))))
            f.write(struct.pack("<69II",*case["state"],len(case["patches"])))
            for offset,data in case["patches"]:
                f.write(struct.pack("<II",offset,len(data))+data)


def results(path):
    data=path.read_bytes()
    cursor=0
    def take(n):
        nonlocal cursor
        if cursor+n>len(data): raise ValueError(f"Incomplete result: {path}")
        value=data[cursor:cursor+n]; cursor+=n
        return value
    def word(): return struct.unpack("<I",take(4))[0]
    if take(8)!=b"F355RS01": raise ValueError("Wrong result schema")
    output=[]
    for i in range(word()):
        if word()!=i: raise ValueError("Result case IDs out of order")
        state=struct.unpack("<69I",take(69*4))
        changes={}
        for _ in range(word()):
            offset,value=word(),take(1)[0]
            if offset in changes or offset>=16*1024*1024: raise ValueError("Invalid RAM delta")
            changes[offset]=value
        output.append((state,changes))
    if take(8)!=b"COMPLETE" or cursor!=len(data): raise ValueError("Missing footer/extra result data")
    return output
