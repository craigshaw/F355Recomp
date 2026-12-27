// SPDX-License-Identifier: GPL-2.0-or-later
// Link the existing release objects. No machine startup or interpreter.
#include "debug/f355_static_impl.h"
#include "debug/f355_fast_impl.h"
#include "host_state.h"
#include "entries.h"

namespace f355static::detail {
extern const char* stopReason;
extern bool halted;
}

namespace {
using namespace cases;
namespace host = f355static::detail;

Output execute(Run test, Input& input) {
    Sh4Context c{};
    load(c, input.cpu);
    c.cycle_counter = input.cycles;
    mem_b.setRegion(input.ram.data(), input.ram.size());
    Sh4Cycles clock;
    clock.init(&c);
    host::mode = 2;
    host::strict = true;
    host::halted = false;
    host::stale = host::declined = host::native = host::slots = 0;
    f355fast::rejected = 0;
    Output result{};
    result.reason = "complete";
    if (test.fast) {
        result.steps = referenceFast(c, clock, test.budget, test.remaining);
        // Direct region returns outer steps. The production dispatcher adds
        // those to native, while accountDelayedRegion counts the slot itself.
        host::native += result.steps;
        if (f355fast::rejected) throw std::runtime_error("Fast memory rejection");
        if (!result.steps) result.reason = "code-guard";
        else if (!host::slots) result.reason = c.cycle_counter <= 0 ? "deadline" :
            result.steps == test.budget ? "budget" : "instruction-limit";
    }
    if (!test.fast || test.chain) {
        if (c.pc != guardedEntry) throw std::runtime_error("Wrong guarded entry");
        const Word budget = test.chain ? 7 : test.budget;
        host::Execution b{c, clock, budget};
        try {
#ifdef F355_GRAPH
            host::generatedDispatch(b, true);
#else
            referenceGuarded(b);
#endif
        } catch (const FlycastException&) {
            if (!host::halted || host::stale != 1 || std::strcmp(host::stopReason, "changed_opcode"))
                throw;
            result.reason = "changed-opcode";
        }
        result.steps += b.done;
        if (!host::halted && b.done < 7)
            result.reason = c.cycle_counter <= 0 ? "deadline" : "budget";
    }
    if (host::declined) throw std::runtime_error("Guarded operation declined");
    save(c, result.cpu);
    result.retired = Word(host::native);
    result.slots = Word(host::slots);
    result.cycles = c.cycle_counter;
    result.unit = clock.aotPipeline().unit;
    result.memory = clock.aotPipeline().memoryOps;
    return result;
}
}

#ifdef F355_GRAPH
void checkGraph();
void checkFastDispatch(const char* image);
#endif
int main(int argc, char** argv) {
    // Checkpoints do not include the pipeline. Use the same reset seed in
    // both processes and export isolated opcode costs, never expected totals.
    cases::saveCosts(regionOpcodes);
    int status = cases::check(argc, argv, execute);
#ifdef F355_GRAPH
    if (!status) {
        checkFastDispatch(argv[1]);
        checkGraph();
    }
#endif
    return status;
}
