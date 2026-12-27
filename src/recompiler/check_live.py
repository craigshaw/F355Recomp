"""Prepare adversarial live-bridge fixtures and check complete hybrid run evidence."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
from prepare import state
from protocol import write_suite, results, FIELDS


def digest(path): return hashlib.sha256(path.read_bytes()).hexdigest()
def read(path): return json.loads(path.read_text(encoding="utf-8-sig"))


def guards(output):
    cases=[]
    def case(name,ops,regs=None,patches=(),candidate="same",steps=None):
        pc=0x8cf00000+len(cases)*0x100
        source=struct.pack("<"+"H"*len(ops),*ops)
        s=state(0,pc)
        for i,v in (regs or {}).items(): s[i]=v
        candidate_hex=source.hex() if candidate=="same" else candidate
        cases.append(dict(name=name,pc=pc,source_hex=source.hex(),candidate_hex=candidate_hex,
                          steps=steps or len(ops),state=s,patches=[(pc&0xffffff,source),*patches]))
    case("unmapped-code",[0xe112],candidate=None)
    case("changed-opcode",[0xe107],candidate=struct.pack("<H",0xe101).hex())
    data=bytes.fromhex("7856341289abcdef")
    case("ram-mirror-read-fallback",[0x6122],{2:0x8d800040},[(0x800040,data)])
    case("unaligned-read-fallback",[0x6121],{2:0x8c800041},[(0x800040,data)])
    case("ram-mirror-predecrement-fallback",[0x2126],{1:0x8d800044,2:0x89abcdef},[(0x800040,data)])
    case("delay-pc-load-fallback",[0xa004,0xd108],patches=[(0xf00524,data)],steps=1)
    pc=0x8cf00600
    case("write-future-opcode",[0x2121,0xe300,0xe400,0xe500,0xe003],{1:pc+8,2:0xe007})
    case("delay-mova-fallback",[0xa004,0xc708],steps=1)
    case("canonical-ram-commit",[0x2122,0x6312],{1:0xac800040,2:0x1234abcd},[(0x800040,data)])
    # CCR stores deliberately fall back. Subsequent OCR accesses must use the
    # newly selected bank/enable state, with byte/word sign extension intact.
    for oix in (0,1):
        for size_code,width in enumerate((1,2,4)):
            a=0x7c000ffc
            b=a+(0x02000000 if oix else 0x2000)
            mirror=a+(0x2000 if oix else 0x01000000)
            case(f"ocr-bank-oix{oix}-width{width}",
                 [0x2342,0x2120+size_code,0x2560+size_code,
                  0x6710+size_code,0x6850+size_code,0x69a0+size_code,0x23b2],
                 {1:a,2:0x89abcdef,3:0xff00001c,4:0x20|(oix<<7),
                  5:b,6:0x76543210,10:mirror,11:0})
            def extend(v):
                v &= (1<<(8*width))-1
                return ((v ^ (1<<(8*width-1)))-(1<<(8*width-1))) & 0xffffffff
            cases[-1]["expected_registers"]={"7":extend(0x89abcdef),"8":extend(0x76543210),"9":extend(0x89abcdef)}
    # OIX changes the bank selected at the same guest address; switch it within
    # a sequence, then read back both banks. ORA=0 must reject writes and read 0.
    case("ocr-live-ccr-switch",[0x2342,0x2122,0x2562,0x2372,0x6852,0x2392,0x25a2,0x6b52,0x2342,0x6c52,0x2392],
         {1:0x7c000040,2:0x11112222,3:0xff00001c,4:0x20,5:0x7c002040,
          6:0x33334444,7:0xa0,9:0,10:0x55556666})
    cases[-1]["expected_registers"]={"8":0x11112222,"11":0,"12":0x33334444}
    case("native-block-step-budget",[0x7101]*16,{1:0},steps=3)
    cases[-1]["expected_registers"]={"1":3}
    case("native-block-long-linear",[0x7101]*80,{1:0})
    cases[-1]["expected_registers"]={"1":80}
    # Native call target/PR latching, target aliases, conditional slots, faults
    # and repeated branches across a scheduler deadline.
    for alias in (0x0c000000,0x8c000000,0xac000000):
        for branch in (0xa004,0xb004,0x412b,0x410b,0x0123,0x0103,0x000b):
            case(f'control-{branch:04x}-{alias:08x}',[branch,0x412a],
                 {1:alias+0x10000,58:alias+0x20000},steps=1)
    for branch in (0x8904,0x8b04,0x8d04,0x8f04):
        for t in (0,1):
            case(f'control-condition-{branch:04x}-t{t}',[branch,0x0008 if t else 0x0018],
                 {57:0x700003f2|t},steps=1)
    case('control-slot-memory-once',[0xb004,0x2126],{1:0x8c800044,2:0x12345678},steps=1)
    cases[-1]['expected_registers']={'1':0x8c800040}
    case('control-short-loop',[0x7101,0x4210,0x8bfc,0x0009],{1:0,2:20},steps=60)
    cases[-1]['expected_registers']={'1':20,'2':0}
    case('control-slot-fpu-disabled',[0xb004,0xf000],{57:0x700083f2},steps=1)
    cases[-1]['expected_exception']=0x820
    case('control-target-address-error',[0x412b,0x0009],{1:0x8c010001},steps=2)
    cases[-1]['expected_exception']=0x0e0
    output.mkdir(parents=True,exist_ok=False)
    write_suite(output/"suite.bin",cases)
    manifest={"schema":1,"suite_sha256":digest(output/"suite.bin"),
              "cases":[{k:v for k,v in c.items() if k!="patches"} for c in cases]}
    (output/"suite.json").write_text(json.dumps(manifest,indent=2)+"\n")
    print(f"Prepared {len(cases)} live guard cases: {output}")


def report(run):
    meta=read(run/"run.json")
    exit=read(run/"process-exit.json")
    a=read(run/"aot-report.json")
    if exit["exit_code"]!=0 or "Flycast has stopped:" in (run/"flycast.log").read_text():
        raise ValueError("Emulator did not complete normally")
    if not a["complete"] or a["failures"] or a["applied"]<=0 or a["mode"]!=meta["aot_mode"]:
        raise ValueError("AOT run failed, was empty or used the wrong mode")
    if a["attempts"]!=a["applied"]+sum(a["fallback"].values()): raise ValueError("Instruction accounting mismatch")
    if a["applied"]!=sum(r[2] for r in a["executed_entries"]): raise ValueError("AOT entry accounting mismatch")
    if sum(a["fallback"].values())!=sum(r[1] for r in a["fallback_opcodes"]): raise ValueError("Fallback accounting mismatch")
    if "memory_fallback_pages" in a and sum(r[1] for r in a["memory_fallback_pages"])!=a["fallback"]["memory_address"]:
        raise ValueError("Memory fallback accounting mismatch")
    if a["mode"]=="shadow" and a["verified"]!=a["applied"]: raise ValueError("Unverified shadow instructions")
    if 'unit_calls' in a:
        if a['unit_calls']+a['direct_links']!=a['block_calls']: raise ValueError('Unit/block accounting mismatch')
        if (not a['units_enabled'] or not a['blocks_enabled']) and a['direct_links']:
            raise ValueError('Disabled native units executed direct links')
    return a


def compare(suite,reference,hybrid,require_guards=False):
    a=report(hybrid)
    manifest=read(suite/"suite.json")
    expected_hash=digest(suite/"suite.bin")
    if manifest["suite_sha256"]!=expected_hash: raise ValueError("Suite changed")
    for run in (reference,hybrid):
        if read(run/"run.json")["oracle_suite_sha256"]!=expected_hash: raise ValueError("Wrong oracle suite")
        if read(run/"process-exit.json")["exit_code"]!=0: raise ValueError("Process failed")
        if "Flycast has stopped:" in (run/"flycast.log").read_text(): raise ValueError("Emulator error")
    expected,actual=results(reference/"oracle-results.bin"),results(hybrid/"oracle-results.bin")
    timing=read(reference/"oracle-timing.json")
    if not timing["complete"] or timing!=read(hybrid/"oracle-timing.json"):
        raise ValueError("Oracle cycle accounting differs")
    exceptions=read(reference/'oracle-exceptions.json')
    if not exceptions['complete'] or exceptions!=read(hybrid/'oracle-exceptions.json'):
        raise ValueError('Oracle exception state differs')
    if len(exceptions['cases'])!=len(manifest['cases']): raise ValueError('Wrong exception result count')
    for case,fault in zip(manifest['cases'],exceptions['cases']):
        expected_fault=case.get('expected_exception')
        if (fault and fault['event'])!=expected_fault: raise ValueError(f"Unexpected exception in {case['name']}: {fault}")
    if len(expected)!=len(actual) or len(expected)!=len(manifest["cases"]): raise ValueError("Wrong result count")
    for i,((s,m),(ss,mm)) in enumerate(zip(expected,actual)):
        if s!=ss:
            field=next(j for j in range(69) if s[j]!=ss[j])
            raise ValueError(f"Case {i} {manifest['cases'][i]['name']} differs in {FIELDS[field]}")
        if m!=mm: raise ValueError(f"Case {i} RAM delta differs")
        for reg,value in manifest["cases"][i].get("expected_registers",{}).items():
            if ss[int(reg)]!=value: raise ValueError(f"Case {i} independent expected r{reg} differs")
    if require_guards:
        if not a['handoffs']: raise ValueError('No AOT/interpreter handoffs in adversarial guard suite')
        for name in ("unmapped_pc","changed_opcode","memory_address","pc_relative_delay_slot"):
            if a["fallback"][name]<=0: raise ValueError(f"Guard {name} was not exercised")
        # The code-write must run as AOT, and the modified instruction must be
        # fetched and handled by fallback (there is no e007 candidate at this PC).
        if [0x0cf00600,0x2121,1] not in a["executed_entries"]:
            raise ValueError("Self-modifying write was not translated")
        if actual[6][0][0]!=7: raise ValueError("Modified instruction did not execute")
        if not a.get("onchip_applied"): raise ValueError("On-chip adapter was not exercised")
        if not a.get('control_applied'): raise ValueError('Native control flow was not exercised')
        if a['mode']=='shadow' and (a.get('control_verified')!=a['control_applied'] or not a.get('control_slot_exceptions')):
            raise ValueError('Native branch/exception shadow coverage incomplete')
        if a.get("blocks_enabled"):
            for key in ("block_instructions","block_budget_exits","block_guard_exits","block_decline_exits"):
                if not a.get(key): raise ValueError(f"Block check was not exercised: {key}")
            if timing["initial_cycles"]==1 and not a.get("block_deadline_exits"):
                raise ValueError("Cycle deadline did not interrupt a native block")
    result={"cases":len(actual),"mode":a["mode"],"applied":a["applied"],"verified":a["verified"],
            "handoffs":a["handoffs"],"guard_checks":require_guards,"suite_sha256":expected_hash,
            "reference":str(reference.resolve()),"hybrid":str(hybrid.resolve()),"passed":True}
    (hybrid/"live-validation.json").write_text(json.dumps(result,indent=2)+"\n")
    print(json.dumps(result,indent=2))


def boots(workflow):
    validation=read(workflow/"validation.json")
    runs={r["mode"]:Path(r["output"]) for r in validation["runs"] if r["kind"]=="boot"}
    if set(runs)!={"off","shadow","commit"}: raise ValueError("Missing boot mode")
    metadata={mode:read(path/"run.json") for mode,path in runs.items()}
    metrics={mode:read(path/"metrics.json") for mode,path in runs.items()}
    base=metadata["off"]
    for mode,path in runs.items():
        if read(path/"process-exit.json")["exit_code"]!=0 or "Flycast has stopped:" in (path/"flycast.log").read_text():
            raise ValueError("Boot failed")
        if metadata[mode]["aot_mode"]!=mode: raise ValueError("Wrong boot mode")
        for key in ("disc_sha256","executable_sha256","initial_vmus","frame_limit"):
            if metadata[mode][key]!=base[key]: raise ValueError(f"Boot input mismatch: {key}")
        if metrics[mode]["frames"]!=base["frame_limit"]: raise ValueError("Incomplete/overshot frame limit")
        for key in ("disc_reads","disc_sectors","disc_request_fingerprint"):
            if metrics[mode][key]!=metrics["off"][key]: raise ValueError(f"Boot activity mismatch: {key}")
        if mode!="off":
            a=report(path)
            if a["identity"]!=validation["identity"]: raise ValueError("Wrong boot generation")
    result={"passed":True,"frames":base["frame_limit"],"same_disc_activity":True,
            "identity":validation["identity"],"runs":{m:str(p) for m,p in runs.items()},"metrics":metrics,
            "limits":["Independent boots are not deterministic full-state replays.",
                      "Disc/frame agreement is a coarse device check; shadow mode separately checks generated instructions.",
                      "Wall time includes startup and instrumentation; these are not steady gameplay FPS measurements."]}
    (workflow/"boot-comparison.json").write_text(json.dumps(result,indent=2)+"\n")
    print(json.dumps(result,indent=2))


def dispatch(workflow,instruction_run):
    validation=read(workflow/"validation.json")
    block_run=Path(next(r["output"] for r in validation["runs"] if r["kind"]=="boot" and r["mode"]=="commit"))
    runs={"blocks":block_run,"instructions":instruction_run}
    meta={k:read(p/"run.json") for k,p in runs.items()}
    stats={k:report(p) for k,p in runs.items()}
    metrics={k:read(p/"metrics.json") for k,p in runs.items()}
    for key in ("disc_sha256","executable_sha256","initial_vmus","frame_limit","aot_mode"):
        if meta["blocks"][key]!=meta["instructions"][key]: raise ValueError(f"Dispatch input mismatch: {key}")
    if stats['blocks']['mode']!='commit' or not stats['blocks']['blocks_enabled'] or stats['instructions']['blocks_enabled']:
        raise ValueError('Wrong dispatch modes')
    if stats['blocks']['identity']!=stats['instructions']['identity']: raise ValueError('Different AOT generations')
    for key in ('frames','disc_reads','disc_sectors','disc_request_fingerprint'):
        if metrics['blocks'][key]!=metrics['instructions'][key]: raise ValueError(f'Dispatch activity mismatch: {key}')
    if metrics['blocks']['frames']!=meta['blocks']['frame_limit']: raise ValueError('Incomplete dispatch run')
    result=dict(passed=True,runs={k:str(v.resolve()) for k,v in runs.items()},metrics=metrics,
                block_wall_reduction_percent=round(100*(1-metrics['blocks']['wall_seconds']/metrics['instructions']['wall_seconds']),3),
                limits=['One independent bounded boot per mode; not a steady-gameplay benchmark or a statistical performance claim.'])
    (workflow/'block-dispatch-comparison.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(result,indent=2))


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__); sub=p.add_subparsers(dest="command",required=True)
    g=sub.add_parser("guards");g.add_argument("output",type=Path)
    c=sub.add_parser("compare");c.add_argument("suite",type=Path);c.add_argument("reference",type=Path);c.add_argument("hybrid",type=Path);c.add_argument("--guards",action="store_true")
    r=sub.add_parser("report");r.add_argument("run",type=Path)
    b=sub.add_parser("boots");b.add_argument("workflow",type=Path)
    d=sub.add_parser("dispatch");d.add_argument("workflow",type=Path);d.add_argument("instruction_run",type=Path)
    a=p.parse_args()
    if a.command=="guards": guards(a.output)
    elif a.command=="compare": compare(a.suite,a.reference,a.hybrid,a.guards)
    elif a.command=="boots": boots(a.workflow)
    elif a.command=="dispatch": dispatch(a.workflow,a.instruction_run)
    else:
        result=report(a.run); print(json.dumps({k:v for k,v in result.items() if k not in ("executed_entries","fallback_opcodes")},indent=2))
