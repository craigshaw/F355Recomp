"""Scoped loop-call evidence using the existing map and integer decoder.

This does not change global discovery or assume a calling convention. It proves
a register value only for execution entering the selected function, with the
recorded image literal and instruction bytes unchanged. Live loads/guards remain.
"""
from collections import deque
from roots import physical
from pilot import function_graph
from sh4 import decode

CALL_ROOT = 0x0c021a20
CALL_SITE = 0x0c021a32
DEFINITION = 0x0c021a2e


def writes(i):
    """Conservative GPR effects of our existing, supported integer subset."""
    if i.kind == 'unsupported': raise ValueError('Unknown register effects')
    if i.flow != 'linear' or i.kind in {
        'nop','clrt','sett','tst','eq','hs','ge','hi','gt','pz','pl','tsti','eqi',
        'store','dispstore','indexstore','mull','lds_pr'}: return set()
    if i.kind in {'andi','xori','ori','mova'}: return {0}
    if i.kind == 'postload': return {i.n, i.m}
    if i.kind in {'mov','movi','addi','add','sub','addc','subc','and','or','xor','not','neg',
                  'extub','extuw','extsb','extsw','movt','dt','sts_pr','sts_macl','push_pr','pop_pr',
                  'shll','shlr','shar','shll2','shll8','shll16','shlr2','shlr8','shlr16',
                  'load','dispload','indexload','pcload','prestore'}: return {i.n}
    raise ValueError('Unmodelled register effects: '+i.kind)


def prove(nodes, image, base=0x0c010000):
    definition = decode(DEFINITION, nodes[DEFINITION]['opcode'])
    call = decode(CALL_SITE, nodes[CALL_SITE]['opcode'])
    if definition.kind != 'pcload' or definition.width != 4 or call.kind != 'jsr' or definition.n != call.n:
        raise ValueError('Selected callback definition/call changed')
    literal = definition.target
    if not base <= literal <= base+len(image)-4: raise ValueError('Literal outside image')
    value = int.from_bytes(image[literal-base:literal-base+4], 'little')
    target = physical(value)
    if target is None: raise ValueError('Callback outside canonical RAM')
    callee = function_graph(nodes, target)
    if callee['calls']: raise ValueError('Nested calls require their own preservation proof')
    clobbers = set()
    for pc in callee['locations']: clobbers.update(writes(decode(pc, nodes[pc]['opcode'])))
    # Add the literal-derived candidate locally; recorded targets do not supply
    # the proof and the global graph/gap report remains unchanged.
    local = dict(nodes)
    local[CALL_SITE] = dict(nodes[CALL_SITE], edges=[e for e in nodes[CALL_SITE]['edges']
        if e[0] not in ('constant_target','observed_indirect_call')]+[['constant_target',target,'scoped_image_literal']])
    caller = function_graph(local, CALL_ROOT)
    if caller['calls'] != [target]: raise ValueError('Unexpected call target set')
    inputs = {CALL_ROOT:None}; pending = deque([CALL_ROOT]); iterations=0
    def effect(pc, known):
        if pc == DEFINITION: return value
        return None if call.n in writes(decode(pc,nodes[pc]['opcode'])) else known
    while pending:
        pc=pending.popleft(); iterations+=1
        if iterations>4096: raise ValueError('Scoped dataflow limit')
        n=nodes[pc]; known=effect(pc,inputs[pc])
        slot = [target for kind,target,_ in n['edges'] if kind=='delay_slot']
        if slot:
            changed=effect(slot[0],known)
            # Conservative join also covers the host's not-taken delayed branch.
            known=changed if n['flow']!='conditional' or changed==known else None
        if n['flow'] in ('call','indirect_call'):
            if pc != CALL_SITE: raise ValueError('Unanalysed caller call')
            if call.n in clobbers: known=None
        for kind,destination,_ in n['edges']:
            if kind not in ('fallthrough','branch','conditional','call_continuation'): continue
            if destination not in caller['locations']: raise ValueError('Caller leaves analysed graph')
            merged=known if destination not in inputs else inputs[destination] if inputs[destination]==known else None
            if destination not in inputs or merged!=inputs[destination]:
                inputs[destination]=merged; pending.append(destination)
    if inputs.get(CALL_SITE)!=value: raise ValueError('Callback is not constant across all function-entry paths')
    return dict(schema=1,scope_entry=CALL_ROOT,call_site=CALL_SITE,register=call.n,definition=DEFINITION,
                literal=literal,literal_value=value,target=target,callee_written_gprs=sorted(clobbers),
                iterations=iterations,caller=caller,callee=callee,
                evidence='Literal definition reaches the call and survives the caller backedge plus every callee instruction.',
                assumptions=['Entered at scope_entry; this does not resolve arbitrary interior-entry contexts.',
                             'Analysed instruction bytes and literal match this executable version.',
                             'Live literal reads and indirect target checks must remain; modified RAM can change the target.'])


def boot_prefix(nodes, root=0x0c010000, checkpoint=None, observed_targets=False):
    """Small reachable entry prefix; unsupported operations remain explicit gaps."""
    pending=[root]; selected=set(); gaps={}
    while pending:
        pc=pending.pop()
        if pc in selected or pc in gaps: continue
        n=nodes.get(pc)
        if n is None or n.get('classification'):
            gaps[pc]='unmapped_or_conflicting_code'; continue
        i=decode(pc,n['opcode'],host=True)
        if i.kind=='unsupported': gaps[pc]='unsupported_operation'; continue
        if i.delayed:
            slot=nodes.get(pc+2)
            si=decode(pc+2,slot['opcode'],host=True) if slot else None
            if not si or si.kind in ('pcload','mova') or decode(pc+2,slot['opcode']).kind=='unsupported' or si.flow!='linear':
                gaps[pc]='unsupported_delay_slot'; continue
            selected.add(pc+2)
        selected.add(pc)
        # Include the marker's guarded fetch so the region recorder can stop
        # before execution. Do not discover further work past this milestone.
        if pc==checkpoint: continue
        if len(selected)>2048: raise ValueError('Boot prefix analysis limit')
        kinds=('fallthrough','branch','conditional','call','call_continuation','constant_target')
        # Byte-checked recorded targets are candidates for strict execution,
        # never a proof that an indirect target set is exhaustive.
        if observed_targets: kinds+=('observed_indirect_call','observed_indirect')
        pending.extend(target for kind,target,_ in n['edges'] if kind in kinds and target is not None)
        if i.flow in ('indirect','indirect_call') and not any(e[0]=='constant_target' for e in n['edges']):
            gaps[pc]='unresolved_indirect'
    return dict(entry=root,checkpoint=checkpoint,observed_target_candidates=observed_targets,
                locations=sorted(selected),gaps=[dict(pc=p,reason=r) for p,r in sorted(gaps.items())])
