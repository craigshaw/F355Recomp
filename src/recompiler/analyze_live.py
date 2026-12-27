"""Summarize live AOT coverage, interpreter fallbacks and bounded-run timing."""
import argparse
from collections import Counter
import json
from pathlib import Path
from check_live import report
from inventory import opcode_table, ROOT


def analyze(run):
    a=report(run)
    table=opcode_table(ROOT/"third_party/flycast/core/hw/sh4/sh4_opcode_list.cpp")
    forms=Counter()
    for op,count in a["fallback_opcodes"]:
        forms[(table[op] or ("unknown",))[0]]+=count
    metrics=json.loads((run/"metrics.json").read_text())
    result={"run":str(run.resolve()),"mode":a["mode"],"identity":a["identity"],
            "instructions":a["attempts"],"aot_instructions":a["applied"],
            "aot_percent":round(a["applied"]*100/a["attempts"],3),
            "shadow_verified":a["verified"],"unique_executed_entries":len(a["executed_entries"]),
            "handoffs":a["handoffs"],"delay_slot_aot":a["delay_slot_applied"],
            "blocks":{k:a.get(k,0) for k in ("blocks_enabled","block_calls","block_instructions","block_deadline_exits","block_budget_exits","block_guard_exits","block_decline_exits")},
            "onchip_aot":a.get("onchip_applied",0),
            "control_flow":{k:a.get(k,0) for k in ('control_applied','control_verified','control_slot_exceptions','chained_blocks')},
            "external_fp":{k:a.get(k,0) for k in ('external_fp_applied','external_fp_verified')},
            "units":{k:a.get(k,0) for k in ('units_enabled','unit_calls','direct_links')},
            "fallback_reasons":a["fallback"],"top_fallback_forms":dict(forms.most_common(25)),
            "memory_fallback_regions":[{"start":f"0x{p:08x}","count":c,"example_pc":f"0x{pc:08x}","example_address":f"0x{addr:08x}"}
                                       for p,c,pc,addr in sorted(a.get("memory_fallback_pages",[]),key=lambda r:-r[1])],
            "metrics":metrics}
    (run/"aot-summary.json").write_text(json.dumps(result,indent=2)+"\n")
    return result


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("run",type=Path)
    print(json.dumps(analyze(p.parse_args().run),indent=2))
