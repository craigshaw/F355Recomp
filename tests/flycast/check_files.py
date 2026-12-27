"""Exact Motegi file-service parity against retained captures and optional CHD shadow."""
import argparse
import hashlib
import json
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools/recomp"), str(ROOT / "tools/disc")]
from hybrid_check import PRIVATE, REFERENCE, check_route, load, require, rows
from native_files import CHD_HASH, INDEX_HASH, digest

WIDE = PRIVATE / "traces/20261222T200452660Z-baseline-wide-Check"


# Recorded GD calls, replies and DMA traffic from the original CHD shadow,
# excluding only its 802 boot-track reads and the variable shutdown tail.
MOTEGI_GD = {
    False: "df45c317798a5cb2b0a216988f6750839d96f97fa88ad122f40d5ca237886667",
    True: "2e046521347f0b51ff6bb71d2a8ae050684c7445a92a89b409ed7801b69da09c",
}


def same_file_events(left, right):
    # Preserve the full boot-track comparison when both runs have one.
    key = "game_event_sha256" if "native_boot" in left or "native_boot" in right else "event_sha256"
    return left[key] == right[key]


def check_boot(report, cpu):
    if "native_boot" not in report:
        require(report["track_sectors"] == 802, "Missing legacy boot reads")
        return
    boot = report["native_boot"]
    require(report["mode"] == "native" and report["track_sectors"] == 0
            and boot["boots"] == 1 and boot["ram_xxh64"] == "0ffc7193535c5f62",
            "Unexpected native boot or initial RAM")
    # Cold Motegi with the pinned flash and RTC seed. Reset precedes the
    # compiled dispatcher, so the BIOS counter excludes the handoff itself.
    expected = dict(system_init=2, system_id=3, flash_info=8, flash_read=468, flash_write=2, misc=1)
    require(all(boot[k] == n for k, n in expected.items())
            and cpu["bios_services"] == report["native_calls"] + sum(expected.values()),
            "Changed native BIOS services")


def audit(trace, report, last_clock):
    events = trace / "file-events.csv"
    counts = Counter()
    requests = Counter()
    active = None
    metadata = []
    recorded = hashlib.sha256()
    game = hashlib.sha256()
    with events.open(newline="", encoding="ascii") as stream:
        for line, raw in enumerate(stream, 1):
            row = raw.rstrip("\r\n").split(",")
            kind = row[0] if row else None
            require(kind in ("G", "T", "R", "M") and len(row) == (10 if kind == "G" else 6),
                    f"Malformed file event at {line}")
            if int(row[1]) > last_clock:
                # The host may stop during the following empty server/presence pair.
                require(kind == "G" and active is None and row[2] in ("2", "4"),
                        f"Transfer beyond recorded route at {line}")
                counts["shutdown"] += 1
            else:
                require(not counts["shutdown"], "Unordered shutdown events")
                recorded.update(raw.encode("ascii"))
                if kind != "T":
                    game.update(raw.encode("ascii"))
            counts[kind] += 1
            if kind == "T":
                require(row[3] == "1", f"Invalid track read at {line}")
            elif kind == "M":
                metadata.append((int(row[2]), int(row[3])))
            elif kind == "R":
                fad, count, address = map(int, row[2:5])
                require(active is not None and command == 17 and (fad, count, address) ==
                        (sector, min(5, remaining), dest), f"Unexpected DMA transfer at {line}")
                sector += count
                remaining -= count
                dest += count * 2048
                progress += count * 2048
                counts["sectors"] += count
            else:
                operation, arg, _, result, a, b, c, d = map(int, row[2:])
                if operation == 0:
                    require(active is None and result and arg in (17, 24, 30, 31, 40),
                            f"Unexpected submission at {line}")
                    active, command = result, arg
                    requests[command] += 1
                    progress = remaining = 0
                    if command == 17:
                        sector, remaining, dest = a & 0xffffff, b, c & 0xffffff
                        require(remaining > 0, f"Empty DMA at {line}")
                elif operation == 1:
                    require(active == arg and result in (1, 2) and (a, b, c, d) == (0, 0, progress, 0),
                            f"Incorrect progress at {line}")
                    counts["polls"] += 1
                    if result == 2:
                        require(remaining == 0, f"Premature completion at {line}")
                        counts["completed"] += 1
                        active = None
                elif operation == 2:
                    if active is not None and command in (30, 31):
                        progress = 10
                elif operation == 4:
                    require((result, a, b) == (0, 1, 128), f"Drive status changed at {line}")
                    if not counts["shutdown"]:
                        counts["presence"] += 1
                else:
                    require(operation == 3 and active is None, f"Unexpected operation at {line}")
    require(active is None and report["idle"] and metadata == [(30, 16), (40, 28)], "Incomplete command audit")
    require(counts["T"] == report["track_sectors"] and counts["R"] == report["gd_requests"]
            and counts["sectors"] == report["gd_sectors"] and counts["G"] == report["audited_services"]
            and counts["G"] == report["native_calls"] + report["host_calls"]
            and counts["completed"] == sum(requests.values()) and requests[17] > 0, "Incomplete file audit")
    return dict(event_sha256=recorded.hexdigest(), game_event_sha256=game.hexdigest(),
                full_log_sha256=digest(events),
                recorded_services=counts["G"] - counts["shutdown"], shutdown_services=counts["shutdown"],
                dma_commands=requests[17], polls=counts["polls"],
                presence_checks=counts["presence"], completed=counts["completed"], commands=dict(requests))


def check_executor(cpu, last_clock):
    executor = cpu.get("executor", {})
    require(executor.get("name") == "f355" and executor.get("boots") == 1
            and executor.get("starts", 0) >= 1, "Expected the native F355 executor from reset")
    # The final frame can request a stop while the CPU is finishing a slice.
    require(executor.get("slices", 0) * 448 >= last_clock,
            "Native executor stopped before the final frame")
    require(0 < executor.get("rte_slots", 0) <= executor.get("delay_slots", 0) <= cpu["slots"],
            "Invalid native delay slot counts")
    return executor


def check_scheduler(cpu, last_clock):
    events = cpu.get("scheduler", {})
    require(events.get("name") in ("f355", "flycast") and events.get("callbacks", 0) > 0,
            "Missing scheduler events")
    # Cold-start Motegi only. Loading a snapshot can change the guest clock.
    require(last_clock <= events.get("last_cycle", 0) <= cpu["executor"]["slices"] * 448,
            "Scheduler clock outside the recorded CPU run")
    require(0 <= events.get("max_late", -1) <= 448, "Callback missed its CPU slice")
    signature = events.get("fingerprint", "")
    require(len(signature) == 16 and all(c in "0123456789abcdef" for c in signature),
            "Invalid scheduler fingerprint")
    return events


def check(trace, shadow=None, *, expected_static_source=None):
    run, cpu, clocks, inputs, images = check_route(trace)
    reference = WIDE if run["game_widescreen"] else REFERENCE
    config, original, timing, markers, captures = check_route(reference)
    mode = run["file_mode"]
    report = load(trace / "file-report.json")
    require(mode == report["mode"] and mode in ("shadow", "native") and run["file_audit"],
            "Expected a file audit run")
    require(run["file_index_sha256"] == INDEX_HASH and run["source_disc_sha256"] == CHD_HASH
            and run["disc_sha256"] == (INDEX_HASH if mode == "native" else CHD_HASH)
            and config["disc_sha256"] == CHD_HASH, "File source identity differs")
    require(run["static_source_sha256"] == (expected_static_source or config["static_source_sha256"]),
            "Mismatched replay generation")
    for key in ("initial_vmus", "rtc_seed", "flash_seed_sha256", "menu_plan_sha256"):
        require(run[key] == config[key], f"Mismatched replay input {key}")
    # The host can retire a few more blocks between the last frame and shutdown.
    # Compare state and events at fixed guest points and report both exit totals.
    require(cpu["identity"] == original["identity"], "Native generation differs")
    require(clocks == timing and inputs == markers and images == captures, "Timing, controls or dimensions differ")
    # Include the PC in this comparison as the presentation mode is unchanged.
    def actions(folder):
        return [e for e in rows(folder / "menu-events.jsonl") if e["type"] in ("action", "input")]
    require(actions(trace) == actions(reference), "CPU or controller markers differ")
    snapshots = list(reference.glob("menu-*.ram.bin"))
    require(len(snapshots) == 14, "Missing reference snapshots")
    for path in snapshots:
        cpu_name = path.name.replace(".ram.bin", ".cpu.json")
        require(load(trace / cpu_name) == load(reference / cpu_name)
                and digest(trace / path.name) == digest(path), f"State mismatch at {path.name}")
    for frame in images:
        name = f"menu-{frame}.png"
        require(digest(trace / name) == digest(reference / name), f"Image mismatch at {frame}")

    details = audit(trace, report, clocks[-1][1])
    check_boot(report, cpu)
    if "executor" in cpu:
        details["executor"] = check_executor(cpu, clocks[-1][1])
        if "scheduler" in cpu:
            details["scheduler"] = check_scheduler(cpu, clocks[-1][1])
        if "interrupts" in cpu:
            details["interrupts"] = cpu["interrupts"]
    require(details["game_event_sha256"] == MOTEGI_GD[run["game_widescreen"]],
            "Motegi GD events differ from the CHD shadow")
    require(report["gd_sectors"] == 39097
            and details["commands"] == {30: 1, 31: 1, 24: 1, 40: 1, 17: 433},
            "The Motegi file workload changed")
    if mode == "shadow":
        require(report["native_calls"] == 0 and report["native_dma_requests"] == 0
                and report["compared_sectors"] == report["track_sectors"] + report["gd_sectors"],
                "Some file reads were not checked")
    else:
        require(report["compared_sectors"] == 0 and report["host_calls"] == 0
                and report["native_dma_requests"] == details["dma_commands"], "Incomplete native handoff")
    if shadow:
        require(mode == "native" and load(shadow / "run.json")["file_mode"] == "shadow",
                "Expected a native run and a shadow comparator")
        oracle = check(shadow)
        require(oracle["reference"] == reference.name and same_file_events(oracle, {**report, **details}),
                "Transfer data, address, timing, service result or request sequence changed")
    return dict(trace=trace.name, reference=reference.name, shadow=shadow.name if shadow else None,
                executable=run["executable_sha256"], matching_clocks=len(clocks), matching_markers=len(inputs),
                matching_snapshots=len(snapshots), matching_images=len(images), native_instructions=cpu["native"],
                reference_native_instructions=original["native"],
                game_instruction_interpreter_fallback=0, **report, **details)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--shadow", type=Path)
    args = parser.parse_args()
    print(json.dumps(check(args.trace, args.shadow), indent=2))
