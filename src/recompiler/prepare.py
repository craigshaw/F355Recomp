"""Generate a deterministic test suite and ahead-of-time C++ from SH-4 blocks."""
import argparse
import hashlib
import json
from pathlib import Path
import random
import struct

from protocol import write_suite
from sh4 import block, emit_function

ROOT=Path(__file__).resolve().parents[2]


def state(seed,pc):
    rng=random.Random(seed)
    s=[rng.getrandbits(32) for _ in range(69)]
    s[56]=pc; s[57]=0x700003f2 | (seed&1); s[66]=0x40001
    return s


def make_case(name,ops,seed=0,pc=0x8c010000,registers=None,patches=(),origin=None):
    source=struct.pack("<"+"H"*len(ops),*ops)
    decoded=block(pc,source)
    s=state(seed,pc)
    for index,value in (registers or {}).items(): s[index]=value&0xffffffff
    steps=len(decoded)-int(any(i.delayed for i in decoded))
    for index,inst in enumerate(decoded):
        if inst.kind in ("bts","bfs"):
            if index!=0: raise ValueError("Pilot delayed-conditional fixture must put branch first; use live regions for longer prefixes")
            taken=bool(s[57]&1) == (inst.kind=="bts")
            # Flycast executes a not-taken delayed slot on the following outer Step.
            steps+=int(not taken)
    code_offset=(pc&0x1fffffff)-0x0c000000
    return dict(name=name,pc=pc,source_hex=source.hex(),steps=steps,state=s,
                patches=[(code_offset,source),*patches],origin=origin or {"kind":"synthetic"})


def synthetic():
    cases=[]
    # Distinct instruction encodings, including SHAL's alias of SHLL.
    ops=[0x0009,0x0008,0x0018,0xe180,0xe17f,0x7180,0x717f,
         0x6123,0x312c,0x3128,0x312e,0x312a,0x2129,0x212a,0x212b,0x2128,
         0x3120,0x3122,0x3123,0x3126,0x3127,0x6127,0x612b,
         0x612c,0x612d,0x612e,0x612f,0x0129,0x4110,0x4111,0x4115,
         0x4100,0x4120,0x4101,0x4121,0x4108,0x4118,0x4128,0x4109,0x4119,0x4129,
         0x012a,0x412a,0xc8ff,0xc9ff,0xcaff,0xcbff,0x8880,0x887f,0x0127,0x011a]
    values=[0,1,0xffffffff,0x7fffffff,0x80000000,0x80000001,0x000080ff,0xffff7f80]
    for op in ops:
        for v,a in enumerate(values):
            for t in (0,1):
                b=values[(len(values)-1-v)]
                cases.append(make_case(f"op-{op:04x}-{v}-t{t}",[op],seed=2*v+t,
                                       registers={0:a,1:a,2:b}))
    # Carry/borrow and extension must also work when source/destination are identical.
    for op in (0x311e,0x311a,0x611e,0x611f,0x6117,0x611b,0x0117):
        for v,a in enumerate(values):
            cases.append(make_case(f"same-register-{op:04x}-{v}",[op],seed=v,registers={1:a}))
    data=bytes((i*37+128)&255 for i in range(256))
    for alias in (0x0c800000,0x8c800000,0xac800000):
        for width_code,width in enumerate((1,2,4)):
            for base in (0x6120,0x6124,0x2120,0x2124):
                op=base+width_code
                regs={1:alias+64,2:alias+128} if base>>12==6 else {1:alias+64,2:0x89abcdef}
                cases.append(make_case(f"memory-{op:04x}-{alias:08x}",[op],registers=regs,patches=[(0x800000,data)]))
            for base in (0x6114,0x2114):
                op=base+width_code
                cases.append(make_case(f"memory-same-register-{op:04x}-{alias:08x}",[op],registers={1:alias+64},patches=[(0x800000,data)]))
        for op in (0x112f,0x512f):
            regs={1:alias+64,2:0x89abcdef} if op>>12==1 else {2:alias+64}
            cases.append(make_case(f"displacement-{op:04x}-{alias:08x}",[op],registers=regs,patches=[(0x800000,data)]))
        for width_code,width in enumerate((1,2,4)):
            for base in (0x012c,0x0124,0x002c,0x0214,0x0104,0x011c,0x0114):
                op=base+width_code
                # R0 can be both index and destination/source. Read it before
                # modifying any destination or computing a store's final value.
                regs={0:64,1:alias,2:alias+64}
                cases.append(make_case(f"indexed-{op:04x}-{alias:08x}",[op],registers=regs,patches=[(0x800000,data)]))
        for op in (0x801f,0x811f,0x841f,0x851f,0x8000,0x8100,0x8400,0x8500):
            regs={0:alias+64,1:alias+64}
            cases.append(make_case(f"small-displacement-{op:04x}-{alias:08x}",[op],registers=regs,patches=[(0x800000,data)]))
    for pc in (0x8c010000,0x8c010002,0xac010002):
        for op in (0x9108,0xd108,0xc708):
            literal_pc=(pc+4+16) if op>>12==9 else ((pc+4)&~3)+32
            patch=((literal_pc&0x1fffffff)-0x0c000000,bytes.fromhex("80ffab89"))
            cases.append(make_case(f"pc-relative-{op:04x}-{pc:08x}",[op],pc=pc,patches=[patch]))
    for op in (0x8904,0x8b04,0x89fc,0x8bfc):
        for t in (0,1): cases.append(make_case(f"conditional-{op:04x}-t{t}",[op],seed=t))
    branches=[([0xa004,0x7101],{}),([0xaffe,0x7101],{}),
              ([0x412b,0xe100],{1:0x8c090000}),
              ([0x0123,0xe100],{1:0xfffffff8}),
              ([0x000b,0x412a],{1:0x8c090000,58:0x8c080000})]
    for i,(ops,regs) in enumerate(branches): cases.append(make_case(f"delayed-target-latch-{i}",ops,registers=regs))
    for op in (0xb004,0x410b,0x0103):
        for slot in (0x7104,0x012a,0x412a):
            cases.append(make_case(f"call-{op:04x}-slot-{slot:04x}",[op,slot],registers={1:0x8c090000,58:0x12345678}))
    for op in (0x8d04,0x8f04,0x8dfc,0x8ffc):
        for t in (0,1):
            for slot in (0x0008,0x0018):
                cases.append(make_case(f"delayed-condition-{op:04x}-t{t}-slot{slot:04x}",[op,slot],seed=t))
    for alias in (0x0c800040,0x8c800040,0xac800040):
        for op in (0x4122,0x4126):
            cases.append(make_case(f"pr-stack-{op:04x}-{alias:08x}",[op],registers={1:alias,58:0x89abcdef},patches=[(0x800000,data)]))
    # A store followed by a load checks ordering and the full memory delta output.
    cases.append(make_case("store-load-chain",[0x2122,0x6312,0x3320,0x0429],
                           registers={1:0xac800040,2:0xdeadbeef},patches=[(0x800000,data)]))
    return cases


def game_cases(inventory,binary,limit=32):
    candidates=[]
    # Use full observed blocks. Avoid unconstrained register-based memory access.
    excluded={"load","postload","store","prestore","dispload","dispstore","indexload","indexstore","push_pr","pop_pr","bts","bfs"}
    for line in (inventory/"blocks.jsonl").read_text().splitlines():
        row=json.loads(line)
        if not row["aot_block_eligible"] or row["origin"]!="main_image_match" or row["mmu"]: continue
        instructions=block(row["pc"],bytes.fromhex(row["source_hex"]))
        if not 3<=len(instructions)<=24 or any(i.kind in excluded for i in instructions): continue
        patches=[]
        for inst in instructions:
            if inst.kind=="pcload":
                physical=inst.target&0x1fffffff
                offset=physical-0x0c010000
                if not 0<=offset<=len(binary)-inst.width: break
                patches.append((physical-0x0c000000,binary[offset:offset+inst.width]))
        else:
            candidates.append((row,instructions,patches))
    # Spread samples across different instruction sequences instead of adjacent addresses.
    chosen=[]; shapes=set()
    for row,instructions,patches in sorted(candidates,key=lambda c:(-len(c[1]),c[0]["pc"])):
        shape=tuple(i.kind for i in instructions)
        if shape in shapes: continue
        shapes.add(shape)
        chosen.append((row,instructions,patches))
        if len(chosen)==limit: break
    if len(chosen)<8: raise ValueError("Too few distinct real-game blocks for a useful test")
    cases=[]
    for row,instructions,patches in chosen:
        source=bytes.fromhex(row["source_hex"])
        ops=[i.op for i in instructions]
        origin={"kind":"f355", "inventory_id":row["id"],"physical":row["physical"],
                "source_sha256":hashlib.sha256(source).hexdigest(),"observations":row["observations"],
                "note":"Captured code bytes with controlled synthetic input state, not replayed gameplay state."}
        for seed in (0,1,0x355,0xf355):
            cases.append(make_case(f"f355-{row['pc']:08x}-seed{seed}",ops,seed=seed,pc=row["pc"],patches=patches,origin=origin))
    return cases


def prepare(inventory,output,binary_path):
    output.mkdir(parents=True,exist_ok=False)
    cases=synthetic()+game_cases(inventory,binary_path.read_bytes())
    write_suite(output/"suite.bin",cases)
    functions={}; mapping=[]; text=['// Generated from private guest code. Do not distribute game-derived output.', '#include "runtime.h"']
    for case in cases:
        key=(case["pc"],case["source_hex"])
        if key not in functions:
            name=f"block_{len(functions)}"
            functions[key]=name
            text.append(emit_function(name,case["pc"],bytes.fromhex(case["source_hex"])))
        mapping.append(functions[key])
    text.append(f"uint32_t case_count() {{ return {len(cases)}u; }}")
    text.append("uint32_t case_steps(uint32_t id) { static constexpr uint32_t steps[]={"+",".join(str(c["steps"]) for c in cases)+"}; return steps[id]; }")
    text.append("void run_case(uint32_t id, State& s, Memory& mem) { switch(id) {")
    text.extend(f"case {i}: {name}(s,mem); return;" for i,name in enumerate(mapping))
    text.append('default: throw std::runtime_error("unknown generated case"); }}')
    (output/"generated.cpp").write_text("\n\n".join(text)+"\n",encoding="utf-8")
    manifest={"schema":1,"cases":[{k:v for k,v in c.items() if k!="patches"} for c in cases],
              "suite_sha256":hashlib.sha256((output/"suite.bin").read_bytes()).hexdigest(),
              "generated_cpp_sha256":hashlib.sha256((output/"generated.cpp").read_bytes()).hexdigest(),
              "functions":len(functions),"game_blocks":len({c["origin"]["inventory_id"] for c in cases if c["origin"]["kind"]=="f355"})}
    (output/"suite.json").write_text(json.dumps(manifest,indent=2)+"\n",encoding="utf-8")
    print(f"Generated {len(cases)} cases, {len(functions)} C++ functions, {manifest['game_blocks']} unchanged F355 blocks")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inventory",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("--binary",type=Path,default=ROOT/"private/files/1ST_READ.BIN")
    args=parser.parse_args()
    prepare(args.inventory,args.output,args.binary)
