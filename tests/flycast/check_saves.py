"""Validate the full accepted Motegi route with F355-owned memory cards."""
import argparse
import json
import sys
from pathlib import Path

from check_controller import check as check_controller
from check_files import ROOT, same_file_events
from hybrid_check import load, require
from native_files import digest

sys.path.insert(0, str(ROOT / "tools/flycast"))
import save_profile as profile

# The save-menu expansion adds locations without replacing the original dispatcher.
SAVE_SOURCE = "3e50811aa1e08a48e95f65b805c36e03a404a8e44e2827237cf22fb25499c9fd"
TRACK_SOURCE = "111d96f0ea10eb4aa39a9722e2b1094ee8b41e4b6bcb028ec1095154fb74e43f"
SUZUKA_SOURCE = "ce8364c71e395829aab9662f8b7986f04a83807627f76ef9ea267355b6b6dda5"
PROACTIVE_SOURCE = "4e19618cd78da64f219ebefa65432ce6095e68045fd9ddadb6e4044a4e7a3d67"
SERIES_SOURCE = "90303cb43f2eed85bef1b7e695e76f595871a222c180b872588337e41ffa00d5"
PAUSE_SOURCE = "8224f5da17de0f8a8868a72b63db33e842e22173856102da495f110cf0d6455c"
SETUP_SOURCE = "eb2033fb450a8e4db15013403cf55d88212a678e2f035bf8264cd6d6db0a0693"
EDGE_SOURCE = "73392889dabbb8c40217ece918c1f5c6f89c3011e8581234de4975b3ee30cc7c"
OPTIONS_SOURCE = "00d453420d5758b4b2c201c621cf8ff2d3c82a791f90175bcfe0ebafaf2702c9"
DATA_SOURCE = "8774eefe3eeb3b7a3e7dc6189a139fba5bf6ccf36ab66997cf03b9dfb197a87c"
LAP_SOURCE = "887391ec5fb7584c49b2984a946e04e63c8b5a3e6ffdd53200f76e663202de21"
DISC_SOURCE = "69fac8e1e846929255d4cdedda2ee509c22af1a7dba931a65da4f66e500a6806"
INTRO_SOURCE = "a69aa769995218bce7a83731c7faa453bf2c942c6abce77ca9508ac4745b9c11"
INTRO_DISC_SOURCE = "91b6d8afbf26638dc87ec414360eee69cb9435d81dc4248fbb0e0ee0f58399f4"
SERIES_SOURCES = (SERIES_SOURCE, PAUSE_SOURCE, SETUP_SOURCE, EDGE_SOURCE, OPTIONS_SOURCE, DATA_SOURCE,
                  LAP_SOURCE, DISC_SOURCE, INTRO_SOURCE, INTRO_DISC_SOURCE)
MODE_SOURCES = (PROACTIVE_SOURCE, *SERIES_SOURCES)
FINISH_SOURCES = (SUZUKA_SOURCE, *MODE_SOURCES)
COURSE_SOURCES = (TRACK_SOURCE, *FINISH_SOURCES)
SOURCES = (SAVE_SOURCE, *COURSE_SOURCES)
# Both cameras issue the same 60 packets as the 4:3 Flycast VMU shadow.
REPLAY_TRAFFIC = "f14483d165cd77fe8d3826c47b9107f689c58bda70f2b0c9c05c5994cb83a8b2"

# Full cold-start callback streams from the instrumented Flycast scheduler.
MOTEGI_EVENTS = {
    False: (18873563, "1431357dfc1b3ce9"),
    True: (18873571, "3ee6ab4b1886bb1d"),
}


# Instrumented Flycast vector entries, including the game's software trap.
# Columns are level 4, level 6 and the ordered CPU entry fingerprint.
MOTEGI_INTERRUPTS = {
    False: (63827, 130125, "61a9adbbbb7e76d5"),
    True: (63804, 130164, "12ea8e05554a4cd5"),
}


def verify_interrupts(events, wide):
    level4, level6, fingerprint = MOTEGI_INTERRUPTS[wide]
    require(events.get("name") == "f355", "Missing native F355 interrupt controller")
    require(events.get("delivered") == level4 + level6 and events.get("exceptions") == 1
            and events.get("level2") == events.get("timers") == 0
            and events.get("level4") == level4 and events.get("level6") == level6
            and events.get("last_cycle") == 84446781440 and events.get("fingerprint") == fingerprint,
            "Motegi interrupt source, timing or CPU state differs from Flycast")


def verify_events(events, wide):
    require(events.get("name") == "f355", "Missing native F355 scheduler")
    require((events.get("callbacks"), events.get("fingerprint")) == MOTEGI_EVENTS[wide],
            "Motegi callback count, order or timing differs from Flycast")


def audit(trace, expected_source=None):
    run, report = load(trace / "run.json"), load(trace / "save-report.json")
    mode = report["mode"]
    source = run["static_source_sha256"]
    require(run["save_audit"] and run["save_mode"] == mode and mode in ("native", "shadow")
            and run["input_mode"] == run["file_mode"] == "native"
            and source in SOURCES
            and (expected_source is None or source == expected_source), "Unexpected save configuration")
    require(report["host_calls"] == (0 if mode == "native" else report["calls"]),
            "Wrong VMU handler")
    images = profile.cards(trace / "cards")
    profile.check(images)
    profile.audit(trace, report, images)
    seeds = {item["name"]: item["sha256"] for item in run["initial_vmus"]}
    return dict(**report, initial=[seeds[n] for n in profile.NAMES],
                final=[profile.digest(b) for b in images], event_sha256=digest(trace / "save-events.csv"))


def check(trace, input_shadow=None, shadow=None, save_shadow=None, *, require_executor=False,
          require_scheduler=False, require_interrupts=False):
    run = load(trace / "run.json")
    source = run["static_source_sha256"]
    require(source in SOURCES, "Unknown static source")
    result = check_controller(trace, input_shadow, shadow, expected_static_source=source)
    if require_interrupts:
        verify_interrupts(result.get("interrupts", {}), run["game_widescreen"])
        require_scheduler = True
    if require_executor or require_scheduler:
        require("executor" in result, "Missing native F355 executor report")
    if require_scheduler:
        verify_events(result.get("scheduler", {}), run["game_widescreen"])
    saves = audit(trace, source)
    require(saves["event_sha256"] == REPLAY_TRAFFIC, "Changed VMU timing, request or reply")
    require(saves["initial"] == saves["final"] and saves["blocks"] == [0, 0],
            "Accepted replay must leave both cards unchanged")
    if save_shadow:
        other = check(save_shadow)
        require(saves["mode"] == "native" and other["saves"]["mode"] == "shadow"
                and other["reference"] == result["reference"], "Wrong VMU shadow")
        require(saves["event_sha256"] == other["saves"]["event_sha256"]
                and result["controller"]["event_sha256"] == other["controller"]["event_sha256"]
                and same_file_events(result, other), "Service traffic differs")
        saves["shadow"] = save_shadow.name
    result["saves"] = saves
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--input-shadow", type=Path)
    parser.add_argument("--shadow", type=Path)
    parser.add_argument("--save-shadow", type=Path)
    parser.add_argument("--require-executor", action="store_true",
                        help="Require the standalone CPU loop for this replay")
    parser.add_argument("--require-scheduler", action="store_true",
                        help="Require the native CPU loop and F355 event scheduler")
    parser.add_argument("--require-interrupts", action="store_true",
                        help="Require native CPU, scheduler and interrupt delivery matching Flycast")
    args = parser.parse_args()
    print(json.dumps(check(args.trace, args.input_shadow, args.shadow, args.save_shadow,
                           require_executor=args.require_executor,
                           require_scheduler=args.require_scheduler,
                           require_interrupts=args.require_interrupts), indent=2))
