"""Require exact CPU-state and complete RAM-delta agreement with the Flycast oracle."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path

from protocol import FIELDS, results


def compare(suite,oracle_directory,aot_result):
    manifest=json.loads((suite/"suite.json").read_text())
    digest=lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
    if digest(suite/"suite.bin")!=manifest["suite_sha256"]:
        raise ValueError("Suite changed since generation")
    if digest(suite/"generated.cpp")!=manifest["generated_cpp_sha256"]:
        raise ValueError("Generated source changed since generation")
    run=json.loads((oracle_directory/"run.json").read_text(encoding="utf-8-sig"))
    if run.get("oracle_suite_sha256")!=manifest["suite_sha256"]:
        raise ValueError("Oracle ran a different suite")
    if "Flycast has stopped:" in (oracle_directory/"flycast.log").read_text():
        raise ValueError("Flycast reported an error")
    expected=results(oracle_directory/"oracle-results.bin")
    actual=results(aot_result)
    if len(expected)!=len(actual) or len(actual)!=len(manifest["cases"]):
        raise ValueError("Result count differs from fixture count")
    mismatches=[]
    for i,((cpu_expected,ram_expected),(cpu_actual,ram_actual)) in enumerate(zip(expected,actual)):
        fields={name:{"expected":f"0x{e:08x}","actual":f"0x{a:08x}"} for name,e,a in zip(FIELDS,cpu_expected,cpu_actual) if e!=a}
        addresses=[off for off in sorted(ram_expected.keys()|ram_actual.keys()) if ram_expected.get(off)!=ram_actual.get(off)]
        if fields or addresses:
            mismatches.append({"id":i,"name":manifest["cases"][i]["name"],"cpu":fields,
                               "ram_difference_count":len(addresses),
                               "first_ram_differences":[{"offset":f"0x{off:06x}","expected_delta":ram_expected.get(off),"actual_delta":ram_actual.get(off)} for off in addresses[:32]]})
    report={"schema":1,"passed":not mismatches,"cases":len(actual),"case_origins":dict(Counter(c["origin"]["kind"] for c in manifest["cases"])),
            "distinct_game_blocks":manifest["game_blocks"],"cpu_words_per_case":len(FIELDS),
            "ram_bytes_checked_per_case":16*1024*1024,"suite_sha256":manifest["suite_sha256"],
            "generated_cpp_sha256":manifest["generated_cpp_sha256"],"oracle_run":str(oracle_directory.resolve()),
            "oracle_executable_sha256":run["executable_sha256"],
            "oracle_results_sha256":digest(oracle_directory/"oracle-results.bin"),"aot_results_sha256":digest(aot_result),
            "mismatches":mismatches,
            "limits":["F355 cases use observed code bytes and controlled test states, not a gameplay replay.",
                      "The oracle executes the pinned interpreter without scheduling devices between steps.",
                      "CPU equality includes untouched banked and floating-point bits; floating-point instruction translation is not implemented.",
                      "Timing, MMU, exceptions, device behavior and whole-game execution are outside this pilot."]}
    (suite/"validation.json").write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")
    print(json.dumps({k:report[k] for k in ("passed","cases","case_origins","distinct_game_blocks")},indent=2))
    if mismatches:
        print(json.dumps(mismatches[:5],indent=2))
        raise SystemExit(1)
    return report


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("suite",type=Path); p.add_argument("oracle_directory",type=Path); p.add_argument("aot_result",type=Path)
    a=p.parse_args(); compare(a.suite,a.oracle_directory,a.aot_result)
