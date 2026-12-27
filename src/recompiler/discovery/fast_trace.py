"""Recognize and lower a bounded polling trace through an empty frame callback.

Discovery uses existing CFG call evidence and decoded bytes. The callback must
be exactly push-frame/move/move/return/pop-frame; it has one visible stack store.
All ordinary caller operations reuse the existing emitter. No game PC is built
into this module, and dynamic callback changes remain explicit side exits.
"""
from sh4 import decode
from live import emit


def counted_stack_loop(region,ops):
    """Recognize one load/increment/store loop with an invariant signed bound.

    Reuse decoded operations and the region's established timing plan. This is
    deliberately a small structural family, with no embedded game address.
    """
    pc=region['entry']
    if (region['linear']!=list(range(pc,pc+12,2)) or region['branch']!=pc+12
        or region['slot'] is not None):return None
    a,b,c,d,e,f,g=[decode(pc+2*j,ops[pc+2*j],host=True) for j in range(7)]
    if [i.kind for i in (a,b,c,d,e,f,g)]!=['dispload','addi','dispstore','pcload','dispload','ge','bf']:
        return None
    if (a.width!=4 or (c.n,c.m,c.imm,c.width)!=(a.m,a.n,a.imm,4)
        or (e.m,e.imm,e.width)!=(a.m,a.imm,4) or (b.n,b.imm)!=(a.n,1)
        or d.width!=2 or (f.n,f.m)!=(e.n,d.n) or g.target!=pc
        or len({a.m,a.n,d.n,e.n})!=4):return None
    return dict(base=a.m,counter=a.n,observed=e.n,bound=d.n,offset=a.imm,literal=d.target)


def emit_counter_batch(loop, *, native=False):
    """Batch only completed back edges, bounded by the pinned cycle contract."""
    initial='ctx.pipeline' if native else 'cycles.aotPipeline()'
    ratio='ctx.ratio' if native else 'cycles.aotRatio()'
    advance=[
        '    ctx.pipeline.memoryOps+=int(repeat*transition.memoryOps);',
        '    ctx.cycle_counter-=int(repeat*charge); ctx.retired+=u32(repeat*7); return 7+u32(repeat*7);'
    ] if native else [
        '    cycles.aotPipeline({initial.unit,int(s64(initial.memoryOps)+s64(repeat)*transition.memoryOps)});',
        '    cycles.addCycles(int(repeat*charge)); return 7+u32(repeat*7);'
    ]
    return ['if(flow.taken) {',
        f'const u32 address=s.r[{loop["base"]}]+{loop["offset"]}u,physical=address&0x1fffffffu;',
        '// The stack store must not change the bound loaded in later iterations.',
        f'if(physical+4u<=0x{loop["literal"]:x}u || physical>=0x{loop["literal"]+2:x}u) {{',
        f'const auto initial={initial}; const auto transition=plan.row(initial)[7]{".next" if native else ""};',
        f'const int charge={"plan.row(initial)[7]" if native else "transition"}.cycles*{ratio};',
        '// Same stable pipeline/threshold bounds as the retained polling trace.',
        'const s64 room=initial.memoryOps<=-7 ? -7-s64(initial.memoryOps) :',
        '    initial.memoryOps>=3 ? s64(std::numeric_limits<int>::max())-32-initial.memoryOps : 0;',
        f'const s64 untilExit=s64(signed32(s.r[{loop["bound"]}]))-signed32(s.r[{loop["counter"]}]);',
        'if(transition.unit==initial.unit && transition.memoryOps>0 && charge>0 && room>0 && untilExit>1 && ctx.cycle_counter>charge) {',
        'const u64 repeat=std::min({u64((budget-7)/7),(remaining-7)/7,u64(untilExit-1),',
        '    u64((ctx.cycle_counter-1)/charge),u64(room/transition.memoryOps)});',
        'if(repeat) {',
        f'    s.r[{loop["counter"]}]+=u32(repeat); s.r[{loop["observed"]}]=s.r[{loop["counter"]}];',
        f'    memory.write(address,s.r[{loop["counter"]}],4);',
        *advance,
        '}',
        '}',
        '}',
        '}']


def discover(graph,pairs,units):
    ops=dict(pairs);traces=[]
    for b in graph['blocks']:
        if b['unit'] not in units or len(b['locations'])!=3:continue
        pc=b['entry'];head=[decode(p,ops[p]) for p in b['locations']]
        if [i.kind for i in head]!=['dispload','dispload','jsr'] or head[1].n!=head[2].n or ops.get(pc+6)!=9:continue
        for edge in b['edges']:
            target=edge['target']
            if edge['kind']!='call' or target is None:continue
            body=[decode(target+2*j,ops.get(target+2*j,0xffff)) for j in range(5)]
            if [i.kind for i in body]!=['prestore','mov','mov','rts','postload']:continue
            saved=body[0].m
            if not (saved!=15 and body[0].n==15 and body[0].width==4
                and (body[1].n,body[1].m)==(saved,15) and (body[2].n,body[2].m)==(15,saved)
                and (body[4].n,body[4].m,body[4].width)==(saved,15,4)):continue
            tail=[decode(pc+8+2*j,ops.get(pc+8+2*j,0xffff)) for j in range(10)]
            if tail[6].kind!='bt' or tail[9].kind!='bf' or tail[9].target!=pc:continue
            linear=tail[:6]+tail[7:9]
            if any(i.flow!='linear' or i.kind=='unsupported' for i in linear):continue
            try:
                for i in linear:emit(i.op)
            except ValueError:continue
            traces.append(dict(entry=pc,target=target,saved=saved,call_register=head[2].n,
                main=[ops[pc+2*j] for j in range(14)],callee=[i.op for i in body],exit=tail[6].target))
    # Constant and observed evidence can name the same edge. Choose one guarded
    # candidate per entry; another runtime target takes the ordinary native exit.
    unique={}
    for trace in traces:unique.setdefault(trace['entry'],trace)
    return list(unique.values())


def operations(trace):
    main=trace['main']
    return [main[j] for j in (0,1,4,5,6,7,8,9,11,12)]


def stable_reads(trace):
    """Prove the loop's register outputs are recomputed from invariant RAM.

    This deliberately accepts one structural family, not arbitrary loops. The
    only store is the proven empty callback's saved register. Runtime checks
    exclude its aliasing any load, so a completed looping iteration is a fixed
    point until the next scheduler boundary.
    """
    ins=[decode(trace['entry']+2*j,op) for j,op in enumerate(trace['main'])]
    if [i.kind for i in ins]!=['dispload','dispload','jsr','nop','dispload','dispload',
        'add','addi','dispload','hi','bt','dispload','tst','bf']:return None
    reads=[ins[j] for j in (0,1,4,5,8,11)]
    if any(i.width!=4 for i in reads):return None
    outputs={ins[j].n for j in (0,1,4,5,6,7,8,11)}
    if outputs&{15,trace['saved']} or any(i.m in outputs for i in reads):return None
    defined=set()
    for j in (0,1,4,5,6,7,8,9,11,12):
        i=ins[j]
        used=() if i.kind=='dispload' else (i.n,) if i.kind=='addi' else (i.n,i.m)
        if any(reg in outputs and reg not in defined for reg in used):return None
        if i.kind in ('dispload','add','addi'):defined.add(i.n)
    return [(i.m,i.imm) for i in reads]


def emit_trace(t,batch=False):
    pc=t['entry'];target=t['target'];main=t['main'];callee=t['callee']
    # Delay-slot cycles precede branch cycles in the pinned host.
    timing=main[:2]+[main[3],main[2]]+callee[:3]+[callee[4],callee[3]]+main[4:]
    assert len(timing)==19
    constants=lambda values:','.join(f'0x{o:04x}' for o in values)
    lines=[f'static u32 trace_{pc:x}(Sh4Context& ctx,Sh4Cycles& cycles,u32 budget,u64 remaining) {{',
        f'static const u16 timingOps[]={{{constants(timing)}}};',
        f'static const u16 mainOps[]={{{constants(main)}}},calleeOps[]={{{constants(callee)}}};',
        'if(budget<14 || remaining<19) return 0;',
        'static const CyclePlan<19> plan(timingOps);Block<19> block(ctx,cycles,plan);',
        'if(ctx.cycle_counter<=block.timing[19].cycles*cycles.aotRatio()) return 0;',
        '++codeChecks;',
        f'if(memcmp(&mem_b[0x{pc&0xffffff:x}],mainOps,sizeof(mainOps)) || memcmp(&mem_b[0x{target&0xffffff:x}],calleeOps,sizeof(calleeOps))) return 0;',
        f'State state(ctx);Memory memory{{0x{min(pc,target):x},0x{max(pc+28,target+10):x}}};',
        'auto commit=[&](u32 count,u32 next,u32 slots) { block.commit(count);ctx.pc=next;accountTrace(count,slots);return count-slots; };']
    def ordinary(index,prefix,slots):
        op=main[index]
        lines.extend([f'state.pc=block.pc+{2*index+2};',
            f'if(op_{op:04x}(state,memory,false)!=Result::Applied) {{ ++rejected;return commit({prefix},block.pc+{index*2},{slots}); }}'])
    ordinary(0,0,0);ordinary(1,1,0)
    lines += [f'const u32 callback=state.r[{t["call_register"]}];',
        f'if((callback&0x1fffffffu)!=0x{target:x} || (callback>>29!=0 && callback>>29!=4 && callback>>29!=5)) {{ ++rejected;return commit(2,block.pc+4,0); }}',
        'state.pr=block.pc+8;',
        'const u32 stack=state.r[15]-4;',
        'if(!memory.allowed(stack,4)) { ++rejected;return commit(4,callback,1); }',
        f'memory.write(stack,state.r[{t["saved"]}],4);',
        '// Proven empty frame: the matching pop restores both registers. No',
        '// scheduler/exception boundary occurs inside the admitted trace.']
    for index in range(4,10):ordinary(index,index+5,2)
    lines += [f'if(state.t()) return commit(16,(block.pc+24)+0x{(t["exit"]-(pc+24))&0xffffffff:x}u,2);']
    lines += ['if(budget<17) return commit(16,block.pc+22,2);']
    ordinary(11,16,2);ordinary(12,17,2)
    reads=stable_reads(t) if batch else None
    if reads is None:lines += ['return commit(19,state.t()?block.pc+28:block.pc,2);']
    else:
        lines += ['const bool looping=!state.t();',
            'const u32 done=commit(19,looping?block.pc:block.pc+28,2);',
            'if(!looping) return done;',
            '// Every read base is invariant; the only store must not alias one.',
            'const u32 stackPhysical=stack&0x1fffffffu;']
        lines += [f'if(((state.r[{reg}]+{offset}u)&0x1fffffffu)==stackPhysical) return done;' for reg,offset in sorted(set(reads))]
        lines += ['const auto initial=cycles.aotPipeline();',
            'const auto transition=plan.row(initial)[19];',
            'const int charge=transition.cycles*cycles.aotRatio();',
            'if(transition.unit!=initial.unit || transition.memoryOps<=0 || charge<=0) return done;',
            '// Do not batch across the signed-memory threshold or overflow edge.',
            'const s64 room=initial.memoryOps<=-19 ? -19-s64(initial.memoryOps) :',
            '    initial.memoryOps>=3 ? s64(std::numeric_limits<int>::max())-32-initial.memoryOps : 0;',
            'if(room<=0 || ctx.cycle_counter<=charge) return done;',
            'const u64 repeat=std::min({u64((budget-17)/17),(remaining-19)/19,',
            '    u64((ctx.cycle_counter-1)/charge),u64(room/transition.memoryOps)});',
            'if(repeat) {',
            '    cycles.aotPipeline({initial.unit,int(s64(initial.memoryOps)+s64(repeat)*transition.memoryOps)});',
            '    cycles.addCycles(int(repeat*charge));accountTrace(u32(repeat*19),u32(repeat*2));',
            '}',
            'return done+u32(repeat*17);']
    lines+=['}']
    return lines
