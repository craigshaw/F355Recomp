"""Form bounded native units; edge hints only select guarded direct C++ jumps."""
from collections import defaultdict
from sh4 import decode


def observed_edges(records,transitions):
    """Only normal recorded exits from a final control instruction are hints."""
    exits={}
    for row in records:
        if row['mmu']: continue
        source=bytes.fromhex(row['source_hex'])
        instructions=[decode(row['pc']+off,int.from_bytes(source[off:off+2],'little'))
                      for off in range(0,len(source),2)]
        controls=[(j,i) for j,i in enumerate(instructions) if i.flow!='linear']
        if not controls: continue
        j,i=controls[-1]
        if j!=len(instructions)-(2 if i.delayed else 1): continue
        exits[row['id']]=(i.pc&0x1fffffff,i.op)
    edges=defaultdict(set)
    for edge in transitions:
        key=exits.get(edge['from_id'])
        if key and edge['kind']==0: edges[key].add(edge['to_pc']&0x1fffffff)
    return edges


def plan(pairs,runs,is_control,hints=None,weights=None,max_instructions=256,max_blocks=32):
    """Merge the hottest connected runs first, without cloning any instruction.

    Static edges and recorded indirect destinations may target any suffix entry.
    Hints never admit code, infer a constant register or replace a branch result.
    Every generated edge checks the actual resulting PC before jumping.
    """
    hints=hints or {}; weights=weights or {}
    location={pairs[index][0]:(number,index) for number,run in enumerate(runs) for index in run}
    successors={}
    for number,run in enumerate(runs):
        pc,op=pairs[run[-1]]; instruction=decode(pc,op)
        targets=[]
        if not is_control(op): targets=[pc+2]
        elif instruction.kind in ('bra','bsr'): targets=[instruction.target]
        elif instruction.flow=='conditional':
            # Match pinned Flycast: an untaken delayed conditional skips no slot.
            targets=[instruction.target,pc+2]
        else:
            targets=sorted(hints.get((pc,op),()),key=lambda target:(-weights.get((target,pairs[location[target][1]][1]),0)
                            if target in location else 0,target))[:4]
        successors[number]=list(dict.fromkeys(target for target in targets if target in location))
    parent=list(range(len(runs))); size=[len(run) for run in runs]; blocks=[1]*len(runs)
    def root(i):
        while parent[i]!=i:
            parent[i]=parent[parent[i]]; i=parent[i]
        return i
    edges=[]
    for source,targets in successors.items():
        for target in targets:
            destination=location[target][0]
            score=weights.get(pairs[runs[source][-1]],0)
            edges.append((-score,source,destination,target))
    for _,source,destination,_ in sorted(edges):
        a,b=root(source),root(destination)
        if a==b or size[a]+size[b]>max_instructions or blocks[a]+blocks[b]>max_blocks: continue
        a,b=min(a,b),max(a,b)
        parent[b]=a; size[a]+=size[b]; blocks[a]+=blocks[b]
    groups=defaultdict(list)
    for number in range(len(runs)): groups[root(number)].append(number)
    units=list(groups.values()); membership={block:unit for unit,group in enumerate(units) for block in group}
    links={source:[target for target in targets if membership[source]==membership[location[target][0]]]
           for source,targets in successors.items()}
    return units,links
