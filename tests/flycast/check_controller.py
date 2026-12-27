"""Check a native controller replay and optionally its Flycast controller shadow."""
import argparse
import hashlib
import json
from pathlib import Path

from check_files import check as check_files, same_file_events
from hybrid_check import load, require, rows
from native_files import digest


def packet(buttons, steer, throttle, brake):
    # Standard port A with the two reference VMUs attached. Compute the
    # wire bytes independently of the host adapter.
    keys = buttons & 0x6fe
    for pair in (0x30, 0xc0):
        if keys & pair == pair:
            keys ^= pair
    return (0x01002009, 0x01000000, 0x03230008, 0x01000000,
            (65535 - keys) + (throttle // 256 << 16) + (brake // 256 << 24),
            0x80808000 + (steer + 32768) // 256)


# Last standalone Motegi runs with Flycast Maple DMA, up to the final scanout.
MOTEGI_INPUT = {
    False: "176fe7e3d835fc53c26151e40910d795cfce7fd48e3956f1f8c76b89290ff986",
    True: "344703a0ed702ea51a64ffd6471403b898c3b56e5a6cda01a34b02682f3c530d",
}


def check_maple(trace, report, ticks):
    # Cold controller plans only. A quick resume can replace the queue
    # between submission and completion, or start with a transfer in flight.
    bus = report["native_maple"]
    count = len(ticks)
    require(report["mode"] == "native" and report["metadata"] == 1 and
            bus["lists"] == bus["pad"] == count and bus["empty"] == 3 * count and
            bus["aborted"] == 0 and count - 1 <= bus["delivered"] <= count,
            "Incomplete Maple transfer or unexpected port")
    # Reconstruct each duration independently from controller and VMU logs.
    # One device query precedes the 8-byte requests and 16-byte replies.
    packets = {tick: [11, 19] for tick in ticks}
    require(count > 0 and len(packets) == count, "Invalid Maple poll times")
    packets[ticks[0]] = [7, 119]
    cards = 0
    with (trace / "save-events.csv").open(encoding="ascii") as stream:
        for line in stream:
            tick, _, _, _, _, request, reply, _, _ = line.split(",")
            require(int(tick) in packets, "Card transfer outside Maple poll")
            sizes = packets[int(tick)]
            sizes[0] += int(request) + 3
            sizes[1] += int(reply) + 3
            cards += 1
    cycles = sum(a * 800 + b * 200000000 // 92500 for a, b in packets.values())
    require(bus["cards"] == cards and bus["cycles"] == cycles,
            "Maple card count or transfer timing differs")


def audit(trace, clocks):
    last_clock = clocks[max(clocks)]
    history = [r for r in rows(trace / "menu-events.jsonl") if r["type"] == "action"]
    events = trace / "input-events.csv"
    fingerprint = hashlib.sha256()
    polls = replies = action = recorded_polls = recorded_replies = 0
    sample = (0, 0, 0, 0)
    last_frame = last_tick = 0
    ticks = []
    with events.open("rb") as stream:
        for i, line in enumerate(stream, 1):
            row = line.rstrip().split(b",")
            require(row[0] in (b"P", b"C"), f"Unknown input event at {i}")
            if row[0] == b"P":
                number, frame, tick, buttons, steer, throttle, brake = map(int, row[1:])
                require(number == polls + 1 and frame >= last_frame and tick >= last_tick,
                        f"Controller poll sequence at {i}")
                require(frame in clocks and clocks[frame] <= tick < clocks.get(frame + 1, tick + 1),
                        f"Controller poll outside frame {frame}")
                while action < len(history) and history[action]["frame"] <= frame:
                    change = history[action]
                    require(change["polls"] == polls, f"Changed input deadline at {i}")
                    sample = tuple(change[key] for key in ("buttons", "steering", "throttle", "brake"))
                    action += 1
                require((buttons, steer, throttle, brake) == sample, f"Input differs at poll {number}")
                polls = number
                last_frame, last_tick = frame, tick
                ticks.append(tick)
                recorded_polls += tick <= last_clock
            else:
                number, tick, *words = map(int, row[1:])
                require(number == polls == replies + 2 and tick == last_tick,
                        f"Missing or unexpected port A packet at {i}")
                require(tuple(words) == packet(*sample), f"Controller packet differs at poll {number}")
                replies += 1
                recorded_replies += tick <= last_clock
            if tick <= last_clock:
                fingerprint.update(line)

    report = load(trace / "input-report.json")
    mode = load(trace / "run.json")["input_mode"]
    require(mode in ("shadow", "native") and report["mode"] == mode, "Invalid input mode")
    require(action == len(history) and polls == report["polls"] and replies == polls - 1
            and not report["live_polls"] and not report["first_live_frame"]
            and recorded_replies == recorded_polls - 1 and report["metadata"] > 0,
            "Incomplete controller replay")
    shadow = mode == "shadow"
    require(report["host_polls"] == (polls if shadow else 0)
            and report["compared_replies"] == (replies if shadow else 0)
            and report["native_replies"] == (0 if shadow else replies), "Unexpected controller path")
    if "native_maple" in report:
        check_maple(trace, report, ticks)
    return dict(**report, recorded_polls=recorded_polls, recorded_replies=recorded_replies,
                event_sha256=fingerprint.hexdigest(), full_log_sha256=digest(events))


def check(trace, input_shadow=None, shadow=None, *, expected_static_source=None):
    run = load(trace / "run.json")
    require(run["input_audit"] and run["file_mode"] == "native", "Expected a controller audit")
    result = check_files(trace, shadow, expected_static_source=expected_static_source)
    clocks = {r["frame"]: r["cycles"] for r in rows(trace / "frame-timing.jsonl") if "cycles" in r}
    current = audit(trace, clocks)
    if "native_maple" in current:
        require(current["event_sha256"] == MOTEGI_INPUT[run["game_widescreen"]],
                "Motegi controller timing or bytes differ from the previous transport")
    end = next(r for r in rows(trace / "menu-events.jsonl") if r["type"] == "end")
    require(current["polls"] == end["polls"], "Controller log and replay poll counts differ")
    if input_shadow:
        other = check(input_shadow)
        require(current["mode"] == "native" and other["controller"]["mode"] == "shadow"
                and result["reference"] == other["reference"], "Mismatched controller comparison")
        require(same_file_events(result, other), "File traffic changed")
        require(current["event_sha256"] == other["controller"]["event_sha256"],
                "Controller polling, timing or reply mismatch")
        current["shadow"] = input_shadow.name
    result["controller"] = current
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--input-shadow", type=Path)
    parser.add_argument("--shadow", type=Path, help="Optional CHD file-service reference")
    args = parser.parse_args()
    print(json.dumps(check(args.trace, args.input_shadow, args.shadow), indent=2))
