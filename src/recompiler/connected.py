"""Capture-plan writer, connected-region AOT generator and live-state validator."""
import argparse
import hashlib
import json
from pathlib import Path
import struct

from protocol import FIELDS
from sh4 import block, emit_function

ROOT=Path(__file__).resolve().parents[2]


def digest(path): return hashlib.sha256(path.read_bytes()).hexdigest()
def write_json(path,value): path.write_text(json.dumps(value,indent=2)+"\n",encoding="utf-8")


def read_plan(path):
    p=json.loads(path.read_text())
    if p["schema"]!=1 or not 1<=len(p["regions"])<=16: raise ValueError("Invalid region plan")
    for r in p["regions"]:
        for key in ("entry","exit"): r[key]=int(r[key],0) if isinstance(r[key],str) else r[key]
        r["blocks"]=[[int(x,0) if isinstance(x,str) else x for x in pair] for pair in r["blocks"]]
        starts=[p[0] for p in r["blocks"]]
        if len(set(starts))!=len(starts) or r["entry"] not in starts or r["exit"] in starts:
            raise ValueError("Invalid/duplicate leaders or entry/exit")
        if not 1<=r["max_fetches"]<=1000000 or not 1<=r["max_dispatches"]<=1000000: raise ValueError("Invalid limits")
        for start,end in r["blocks"]:
            if start&1 or end&1 or not start<end<=start+512: raise ValueError("Invalid block span")
    return p


def plan_bytes(p):
    framed=p.get('schema')==3
    compact=p.get('schema') in (2,3)
    result=bytearray((b"F355RG03" if framed else b"F355RG02" if compact else b"F355RG01")+struct.pack("<I",len(p["regions"])))
    for r in p["regions"]:
        result.extend(struct.pack("<IIQI" if framed else "<4I",r["entry"],r["exit"],r["max_fetches"],len(r["blocks"])))
        if compact: result.extend(struct.pack('<II',r.get('exit_predecessor',0),r['rtc_seed']))
        if framed: result.extend(struct.pack('<I',r['exit_frame']))
        result.extend(struct.pack("<"+"I"*len(r["blocks"]),*[b[0] for b in r["blocks"]]))
    return bytes(result)


def plan(source,destination):
    p=read_plan(source)
    with destination.open("xb") as out:
        out.write(plan_bytes(p))
    print(destination)


def cpu_words(path):
    c=json.loads(path.read_text())
    result=c["r"]+c["r_bank"]+c["fr_bits"]+c["xf_bits"]+[c[k] for k in FIELDS[56:]]
    if len(result)!=69: raise ValueError("Invalid snapshot CPU shape")
    return result


def capture_events(capture,p):
    run=json.loads((capture/"run.json").read_text(encoding="utf-8-sig"))
    if run.get("region_plan_sha256")!=hashlib.sha256(plan_bytes(p)).hexdigest(): raise ValueError("Capture used a different region plan")
    events=[json.loads(line) for line in (capture/"region-events.jsonl").read_text().splitlines()]
    if not events or events[0].get("schema")!=1 or events[0].get("type")!="header": raise ValueError("Invalid capture header")
    if events[-1]!={"type":"end","complete":True,"completed_regions":len(p["regions"])}: raise ValueError("Incomplete region capture")
    if sum(e["type"]=="end" for e in events)!=1: raise ValueError("Duplicate end record")
    if any(e["type"]=="disturbance" for e in events): raise ValueError("Region crossed an interrupt/exception")
    if "Flycast has stopped:" in (capture/"flycast.log").read_text(): raise ValueError("Emulator reported an error")
    result=[]
    for index,r in enumerate(p["regions"]):
        subset=[e for e in events if e.get("region")==index]
        begins=[e for e in subset if e["type"]=="begin"]
        ends=[e for e in subset if e["type"]=="region_end"]
        fetches=[e for e in subset if e["type"]=="fetch"]
        boundaries=[e for e in subset if e["type"]=="boundary"]
        if any(len(e["state"])!=69 or any(not isinstance(v,int) or not 0<=v<=0xffffffff for v in e["state"]) for e in boundaries):
            raise ValueError("Invalid boundary CPU state")
        if len(begins)!=1 or begins[0]["pc"]!=r["entry"] or begins[0]["mmu"] or len(ends)!=1:
            raise ValueError("Invalid region begin/end")
        if ends[0]["disturbances"] or ends[0]["fetches"]!=len(fetches) or ends[0]["boundaries"]!=len(boundaries) or len(fetches)>r["max_fetches"]:
            raise ValueError("Region count disagreement")
        if [e["index"] for e in fetches]!=list(range(len(fetches))) or [e["index"] for e in boundaries]!=list(range(len(boundaries))):
            raise ValueError("Region record sequence mismatch")
        if not boundaries or boundaries[0]["fetches"]!=0 or boundaries[-1]["fetches"]!=len(fetches): raise ValueError("Missing region endpoint")
        entry=cpu_words(capture/f"region-{index}-entry.cpu.json")
        exit=cpu_words(capture/f"region-{index}-exit.cpu.json")
        if boundaries[0]["state"]!=entry or boundaries[-1]["state"]!=exit or exit[56]!=r["exit"]:
            raise ValueError("Snapshot/boundary state mismatch")
        result.append((fetches,boundaries))
    return result


def prepare(plan_path,capture,output):
    p=read_plan(plan_path)
    if digest(ROOT/"private/files/1ST_READ.BIN")!=p["main_image_sha256"]: raise ValueError("Wrong game binary")
    observed=capture_events(capture,p)
    output.mkdir(parents=True,exist_ok=False)
    cpp=['// Generated private F355 code; do not distribute.', '#include "runtime.h"']
    descriptions=[]
    for index,(r,(fetches,boundaries)) in enumerate(zip(p["regions"],observed)):
        ram=(capture/f"region-{index}-entry.ram.bin").read_bytes()
        endram=(capture/f"region-{index}-exit.ram.bin").read_bytes()
        if len(ram)!=16*1024*1024 or len(endram)!=len(ram): raise ValueError("Incomplete RAM snapshot")
        instructions={}; names={}; described=[]
        for ordinal,(start,end) in enumerate(r["blocks"]):
            physical=start&0x1fffffff; offset=physical-0x0c000000
            if not 0<=offset<=len(ram)-(end-start): raise ValueError("Code outside canonical RAM")
            source=ram[offset:offset+end-start]
            decoded=block(start,source)
            instructions[start]=[(i.pc,i.op) for i in decoded]
            name=f"r{index}_b{ordinal}"; names[start]=name
            cpp.append(emit_function(name,start,source))
            described.append({"pc":start,"end":end,"source_sha256":hashlib.sha256(source).hexdigest(),
                              "instructions":[i.json() for i in decoded]})
        # Every executed instruction must belong to the selected blocks in the exact observed order.
        for current,following in zip(boundaries,boundaries[1:]):
            pc=current["state"][56]
            expected=instructions.get(pc)
            segment=fetches[current["fetches"]:following["fetches"]]
            if expected is None or [(e["pc"],e["op"]) for e in segment]!=expected:
                raise ValueError(f"Unmodeled/changed instruction sequence at region {index} PC {pc:08x}")
        cpp.append(f"bool step_{index}(State& s, Memory& mem) {{ switch(s.pc) {{")
        cpp.extend(f"case 0x{pc:08x}u: {name}(s,mem); return true;" for pc,name in names.items())
        cpp.append("default: return false; }}")
        descriptions.append({"name":r["name"],"entry":r["entry"],"exit":r["exit"],
                             "fetches":len(fetches),"dispatches":len(boundaries)-1,"blocks":described,
                             "entry_ram_sha256":hashlib.sha256(ram).hexdigest(),"exit_ram_sha256":hashlib.sha256(endram).hexdigest()})
        (output/f"region-{index}-entry.state.bin").write_bytes(struct.pack("<69I",*boundaries[0]["state"]))
        # Only copy the starting RAM; live reference files remain in their original isolated run.
        (output/f"region-{index}-entry.ram.bin").write_bytes(ram)
    count=len(p["regions"])
    cpp.append(f"uint32_t region_count() {{ return {count}u; }}")
    for key in ("entry","exit","max_dispatches"):
        cpp.append(f"uint32_t region_{key}(uint32_t id) {{ static constexpr uint32_t values[]={{"+",".join(f"{r[key]}u" for r in p["regions"])+"}; return values[id]; }")
    cpp.append("bool region_step(uint32_t id, State& s, Memory& mem) { switch(id) {")
    cpp.extend(f"case {i}: return step_{i}(s,mem);" for i in range(count))
    cpp.append("default: return false; }}")
    cpp.append("void region_protect(uint32_t id, Memory& mem) { switch(id) {")
    for i,r in enumerate(p["regions"]):
        cpp.append(f"case {i}:")
        cpp.extend(f"mem.protect_region(0x{start:08x}u,{end-start}u);" for start,end in r["blocks"])
        cpp.append("return;")
    cpp.append('default: throw std::runtime_error("unknown region"); }}')
    (output/"connected.cpp").write_text("\n\n".join(cpp)+"\n",encoding="utf-8")
    write_json(output/"connected.json",{"schema":1,"plan":p,"capture":str(capture.resolve()),"regions":descriptions,
               "capture_sha256":digest(capture/"region-events.jsonl"),"source_sha256":digest(output/"connected.cpp"),
               "entry_state_sha256":[digest(output/f"region-{i}-entry.state.bin") for i in range(count)]})
    print(f"Generated {sum(len(r['blocks']) for r in descriptions)} blocks in {count} live-state regions")


def boundary_results(path,count):
    data=path.read_bytes()
    record=struct.Struct("<II69I")
    if data[:8]!=b"F355BN01" or data[-8:]!=b"COMPLETE" or (len(data)-20)%record.size:
        raise ValueError("Incomplete/invalid AOT boundary trace")
    if struct.unpack_from("<I",data,8)[0]!=count: raise ValueError("Wrong region count")
    output=[[] for _ in range(count)]
    previous=0
    for offset in range(12,len(data)-8,record.size):
        region,index,*state=record.unpack_from(data,offset)
        if region>=count or not previous<=region<=previous+1 or index!=len(output[region]): raise ValueError("Out-of-order boundary record")
        previous=region; output[region].append(state)
    return output


def compare(output):
    m=json.loads((output/"connected.json").read_text());p=m["plan"];capture=Path(m["capture"])
    if digest(capture/"region-events.jsonl")!=m["capture_sha256"] or digest(output/"connected.cpp")!=m["source_sha256"]:
        raise ValueError("Inputs changed since generation")
    actual=boundary_results(output/"aot-boundaries.bin",len(p["regions"]))
    reference=capture_events(capture,p)
    summary=[];passed=True
    for i,(description,states,(_,expected)) in enumerate(zip(m["regions"],actual,reference)):
        if digest(output/f"region-{i}-entry.state.bin")!=m["entry_state_sha256"][i] or digest(output/f"region-{i}-entry.ram.bin")!=description["entry_ram_sha256"]:
            raise ValueError("Starting state changed since generation")
        errors=[]
        if len(states)!=len(expected): errors.append({"boundary_count":{"expected":len(expected),"actual":len(states)}})
        for index,(a,e) in enumerate(zip(states,expected)):
            diffs={name:{"expected":f"0x{x:08x}","actual":f"0x{y:08x}"} for name,x,y in zip(FIELDS,e["state"],a) if x!=y}
            if diffs:
                errors.append({"first_bad_boundary":index,"fields":diffs});break
        ram_expected=(capture/f"region-{i}-exit.ram.bin").read_bytes()
        ram_actual=(output/f"region-{i}-aot.ram.bin").read_bytes()
        if hashlib.sha256(ram_expected).hexdigest()!=description["exit_ram_sha256"]: raise ValueError("Reference RAM changed")
        if len(ram_actual)!=len(ram_expected): raise ValueError("AOT RAM size mismatch")
        ram_diffs=[j for j,(a,b) in enumerate(zip(ram_expected,ram_actual)) if a!=b]
        if ram_diffs: errors.append({"ram_differences":len(ram_diffs),"first_offsets":ram_diffs[:16]})
        passed &= not errors
        summary.append({"name":description["name"],"passed":not errors,"blocks":len(description["blocks"]),
                        "dispatches":description["dispatches"],"instruction_fetches":description["fetches"],
                        "cpu_boundaries_compared":len(states),"ram_bytes_compared":len(ram_actual),
                        "ram_sha256":hashlib.sha256(ram_actual).hexdigest(),"errors":errors})
    capture_run=json.loads((capture/"run.json").read_text(encoding="utf-8-sig"))
    capture_mode=capture_run.get("aot_mode","off")
    report={"passed":passed,"regions":summary,"capture":str(capture),"capture_sha256":m["capture_sha256"],
            "capture_aot_mode":capture_mode,
            "aot_source_sha256":m["source_sha256"],"boundary_result_sha256":digest(output/"aot-boundaries.bin"),
            "limits":["Whole selected regions with captured live CPU/RAM state; not whole-game execution.",
                      f"Capture uses the interpreter host with live AOT mode {capture_mode}, including normal scheduler calls; any recorded interrupt/exception is rejected.",
                      "AOT checks all 69 CPU words at every configured block boundary and all 16 MiB RAM at the final exit.",
                      "No device, MMU/cache or timing equivalence is established; the standalone region runner uses no interpreter fallback."]}
    write_json(output/"connected-validation.json",report)
    print(json.dumps(report,indent=2))
    if not passed: raise SystemExit(1)


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__);s=p.add_subparsers(dest="command",required=True)
    a=s.add_parser("plan");a.add_argument("source",type=Path);a.add_argument("destination",type=Path)
    a=s.add_parser("prepare");a.add_argument("plan",type=Path);a.add_argument("capture",type=Path);a.add_argument("output",type=Path)
    a=s.add_parser("compare");a.add_argument("output",type=Path)
    a=p.parse_args()
    if a.command=="plan": plan(a.source,a.destination)
    elif a.command=="prepare": prepare(a.plan,a.capture,a.output)
    else: compare(a.output)
