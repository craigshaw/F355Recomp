"""Build explicit CFG blocks and bounded native regions from the admitted map.

Instruction decoding remains in the existing SH-4 adapter. Function candidates
are call targets, not arbitrary observed block entries. Dynamic edges retain
their provenance and never become unconditional runtime transfers.
"""
from collections import defaultdict
from sh4 import decode

REDIRECTS={'ldc_sr','trapa','hle_service'}


def build(nodes, pairs, weights=None, max_instructions=64, max_blocks=16):
    weights=weights or {}
    ops=dict(pairs)
    instructions={pc:decode(pc,op,host=True) for pc,op in pairs}
    edges={}; candidates=defaultdict(set); unresolved=[]; leaders=set()
    for pc,i in instructions.items():
        out=[]
        def edge(kind,target,evidence):
            out.append(dict(kind=kind,target=target,evidence=evidence,admitted=target in ops))
            if target in ops and kind!='fallthrough':leaders.add(target)
        if i.kind in REDIRECTS or i.kind=='rte':
            edge('dynamic',None,'architectural_context_transfer')
            unresolved.append(dict(pc=pc,kind=i.kind))
        elif i.flow=='linear':edge('fallthrough',pc+2,'decoded')
        elif i.kind in ('bra','bsr','bt','bf','bts','bfs'):
            edge('call' if i.kind=='bsr' else 'branch',i.target,'decoded')
            if i.kind=='bsr':
                candidates[i.target].add('direct_call')
                edge('continuation',pc+4,'call_return_candidate')
            elif i.flow=='conditional':
                # Pinned Flycast executes an untaken BT/S or BF/S slot as a
                # normal following instruction; it must have a normal entry.
                edge('fallthrough',pc+2,'decoded')
                if pc+2 in ops:leaders.add(pc+2)
        else:
            for kind,target,evidence in nodes[pc].get('edges',[]):
                if kind=='constant_target' or kind.startswith('observed_'):
                    edge('call' if i.flow=='indirect_call' else 'dynamic_hint',target,kind)
                    if i.flow=='indirect_call' and target is not None:candidates[target].add(kind)
            if i.flow=='indirect_call':edge('continuation',pc+4,'call_return_candidate')
            unresolved.append(dict(pc=pc,kind=i.kind,reason='runtime_target_not_assumed_exhaustive'))
        edges[pc]=out
        if i.flow!='linear' or i.kind in REDIRECTS:
            if pc+2 in ops:leaders.add(pc+2)
            if i.delayed and pc+4 in ops:leaders.add(pc+4)
    leaders.update(pc for pc in ops if pc-2 not in ops)
    blocks=[]; current=[]
    for pc in sorted(ops):
        if current:
            last=current[-1];i=instructions[last]
            if pc in leaders or pc!=last+2 or i.flow!='linear' or i.kind in REDIRECTS or len(current)>=max_instructions:
                blocks.append(current);current=[]
        current.append(pc)
    if current:blocks.append(current)
    owner={pc:j for j,block in enumerate(blocks) for pc in block}
    successors={j:[e for e in edges[block[-1]] if e['admitted']] for j,block in enumerate(blocks)}

    # Reuse the bounded union strategy of units.py, with explicit map edges and
    # host-only context boundaries. Prefer loops, then frequently taken calls.
    parent=list(range(len(blocks)));sizes=list(map(len,blocks));counts=[1]*len(blocks)
    def root(j):
        while parent[j]!=j:parent[j]=parent[parent[j]];j=parent[j]
        return j
    connections=[]
    for j,block in enumerate(blocks):
        pc=block[-1]
        for e in successors[j]:
            target=e['target'];other=owner[target]
            if other==j:continue
            score=(weights.get(pc,0),int(e['kind']=='branch' and target<=pc),int(e['kind']=='fallthrough'))
            connections.append((tuple(-x for x in score),j,other))
    for _,j,k in sorted(connections):
        a,b=root(j),root(k)
        if a==b or sizes[a]+sizes[b]>max_instructions or counts[a]+counts[b]>max_blocks:continue
        a,b=min(a,b),max(a,b);parent[b]=a;sizes[a]+=sizes[b];counts[a]+=counts[b]
    groups=defaultdict(list)
    for j in range(len(blocks)):groups[root(j)].append(j)
    units=list(groups.values());membership={j:u for u,group in enumerate(units) for j in group}

    functions=[]
    admitted_roots=set(candidates)&ops.keys()
    for entry in sorted(admitted_roots):
        pending=[owner[entry]];body=set();exits=[]
        while pending:
            j=pending.pop()
            if j in body:continue
            body.add(j)
            if instructions[blocks[j][-1]].flow=='return':
                exits.append(dict(kind='return',pc=blocks[j][-1]));continue
            for e in edges[blocks[j][-1]]:
                target=e['target']
                if e['kind']=='call':continue
                if not e['admitted'] or (target in admitted_roots and target!=entry):exits.append(e)
                else:pending.append(owner[target])
        functions.append(dict(entry=entry,evidence=sorted(candidates[entry]),blocks=sorted(body),
            exits=exits,status='candidate_body_not_original_symbol_or_call_ABI_proof'))
    return dict(schema=1,locations=len(pairs),blocks=[dict(entry=b[0],locations=b,
        edges=edges[b[-1]],delay_slot=b[-1]+2 if instructions[b[-1]].delayed else None,
        unit=membership[j]) for j,b in enumerate(blocks)],units=units,functions=functions,
        unresolved=unresolved,limits=dict(max_instructions=max_instructions,max_blocks=max_blocks))


def emit(graph,pairs,unit_indices=None,lookup=True,dispatch=True,*,portable=False):
    """Direct CFG links; only entry/resume and unresolved transfers dispatch."""
    ops=dict(pairs);blocks=graph['blocks'];end_edges={b['locations'][-1]:b['edges'] for b in blocks}
    if portable and dispatch:
        raise ValueError('Portable units require an explicit entry point')
    count_dispatch='' if portable else '++dispatches; '
    count_link='' if portable else '++directLinks; '
    executor=',typename Execution' if portable else ''
    step='b.template step' if portable else 'b.step'
    owner={pc:u for u,group in enumerate(graph['units']) for j in group for pc in blocks[j]['locations']}
    pages=defaultdict(dict)
    for pc,unit in owner.items():pages[pc>>12][(pc&4095)//2]=unit+1
    lines=['// Sparse physical-page lookup avoids a 72k-case eligibility switch.'] if lookup else []
    for page,entries in sorted(pages.items()) if lookup else []:
        values=[entries.get(j,0) for j in range(2048)]
        lines.append(f'static const u16 page_{page:x}[2048]={{'+','.join(map(str,values))+'};')
    if lookup:
        lines+=['u16 graphUnit(u32 pc) { switch(pc>>12) {']
        lines += [f'case 0x{page:x}: return page_{page:x}[(pc&4095)>>1];' for page in sorted(pages)]
        lines+=['default:return 0; }}','bool contains(u32 pc) { return graphUnit(pc)!=0; }']
    for u in range(len(graph['units'])) if unit_indices is None else unit_indices:
        group=graph['units'][u]
        pcs=[pc for j in group for pc in blocks[j]['locations']]
        lines += [f'template<bool Direct,bool Linked{executor}> u32 unit_{u}(Execution& b) {{',
            'next: if(!canonical(b.ctx.pc) || (b.ctx.pc&1)) return b.done;',
            count_dispatch+'switch(b.ctx.pc&0x1fffffffu) {']
        lines += [f'case 0x{pc:x}:goto L{pc:x};' for pc in pcs]
        lines += ['default:return b.done;}']
        for pc in pcs:
            op=ops[pc];i=decode(pc,op,host=True)
            call='b.rte()' if i.kind=='rte' else f'b.branch(0x{op:04x}u,control_{op:04x})' if i.flow!='linear' else f'{step}<Direct>(0x{op:04x}u,op_{op:04x}<Direct>)'
            lines.append(f'L{pc:x}: if(!{call}) return b.done;')
            lines.append('if constexpr(!Linked) goto next;')
            if i.flow=='linear' and i.kind not in REDIRECTS:
                target=pc+2
                lines.append(f'{count_link}goto L{target:x};' if owner.get(target)==u else 'return b.done;')
            else:
                edges=end_edges.get(pc,[])
                targets=sorted({e['target'] for e in edges if e['kind']!='continuation' and owner.get(e['target'])==u})
                for target in targets:
                    lines.append(f'if(canonical(b.ctx.pc) && (b.ctx.pc&0x1fffffffu)==0x{target:x}u) {{ {count_link}goto L{target:x}; }}')
                lines.append('goto next;')
        lines.append('}')
    if dispatch:
        lines+=['template<bool Direct,bool Linked> u32 graphGenerated(Execution& b) { switch(graphUnit(b.ctx.pc&0x1fffffffu)) {']
        lines += [f'case {u+1}:return unit_{u}<Direct,Linked>(b);' for u in range(len(graph['units']))]
        lines+=['default:return b.done;}}','template<bool Direct> u32 generated(Execution& b) { return graphLinks?graphGenerated<Direct,true>(b):graphGenerated<Direct,false>(b); }']
    return lines
