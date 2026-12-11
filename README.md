# vsim: an event-driven Verilog simulator in C++17

`vsim` reads a synthesizable subset of Verilog-2001, elaborates the module
hierarchy into a flat netlist, and runs it on an IEEE 1364-style
stratified event scheduler. It writes waveforms in VCD format, which you
can open in GTKWave. A separate levelized engine evaluates large
combinational netlists across several threads.

```
$ ./build/vsim tests/fsm.v
found at bit 12, t=46
found at bit 9, t=76
found at bit 6, t=106
found at bit 3, t=136
PASS fsm
```

## Features

- **Front end:** a hand-written lexer and a recursive-descent parser build an
  AST. They handle modules, ANSI and non-ANSI ports, parameters and
  localparams, `wire`, `reg` and `integer`, `signed`, continuous `assign`,
  `always` and `initial` blocks, and module instances with named or
  positional ports and parameter overrides.
- **Statements:** `begin/end`, `if/else`, `case`, `for`, `while`, `repeat`,
  `forever`, blocking (`=`) and non-blocking (`<=`) assignments, `#delay`,
  `@(posedge/negedge/any)`, `@*`, and the system tasks `$display`, `$write`,
  `$finish`, `$dumpfile` and `$dumpvars`.
- **Expressions:** arithmetic, bitwise, logical, relational (signed when both
  operands are signed), shifts, reductions, ternary, bit-selects,
  part-selects, concatenation `{}`, replication `{n{}}` and `$time`.
- **Elaboration:** flattens the hierarchy into hierarchical signal names like
  `tb.dut.state`, folds parameters and constant expressions, and turns port
  connections into continuous assignments.
- **Process compiler:** each `always` or `initial` block compiles into a
  small bytecode program (assign, jump, delay, wait, display...). A process
  can therefore suspend in the middle of a loop and resume later.
- **Scheduler:** active, inactive (`#0`) and NBA regions within each time
  step, with delta cycles. A 1024-slot timing wheel handles near-future
  events, and an ordered map holds far-future ones.
- **VCD output:** use `--vcd file` or `$dumpfile/$dumpvars`.
- **Levelized parallel engine:** a topological sort of continuous assigns
  produces levels. Each level is split across a thread pool that meets at a
  spin barrier before the next level starts.

## Build and run

```
cmake -S . -B build
cmake --build build -j
./build/vsim [--top NAME] [--vcd out.vcd] [--max-time N] [--stats] design.v tb.v
ctest --test-dir build --output-on-failure    # regression suite
```

`--stats` prints scheduler counters: time steps, delta cycles, process
wake-ups, combinational evaluations and value changes.

## Architecture

```
source ──► lexer ──► parser ──► AST ──► elaborator ──► Design ──► Simulator ──► stdout / VCD
                                           │                         ▲
                                           │                         └── timing wheel + regions
                                           └──► LevelizedEvaluator (thread pool, per-level barrier)
```

| File | Role |
|---|---|
| `src/lexer.*` | Tokens, sized literals (`8'hFF`, `4'b1010`), comments, directives |
| `src/parser.*` | Recursive-descent parser with precedence climbing for expressions |
| `src/elab.*` | Parameters, hierarchy flattening, constant folding, process bytecode |
| `src/eval.*` | Two-state expression evaluation on 64-bit words |
| `src/sim.*` | Stratified event queue, timing wheel, wait lists, `$display` formatting |
| `src/vcd.*` | VCD writer |
| `src/levelize.*` | Kahn levelization and parallel evaluation |
| `src/bench_main.cpp` | Benchmark comparing the engines on random netlists |

The main data structures:

- **Wait lists:** each process records a *wait generation*. When any
  signal in its sensitivity list wakes it, the generation increases, so its
  entries on the other signals' wait lists become stale and are dropped
  without any searching.
- **Non-blocking assignments:** these evaluate the right-hand side and the
  target bit when the statement executes. The update itself is queued until
  the NBA region, which is why `a <= b; b <= a;` swaps the two values
  (see `tests/nba_swap.v`).

## Tests

`scripts/run_tests.sh` runs every `tests/*.v` file and compares its output
with the matching `tests/*.expected` file. It also checks that every
`tests/errors/*.v` file fails with the expected message. The suite covers:

- a 4-bit ripple-carry adder built from full-adder instances, checked on all 512 input combinations
- a counter with reset and enable, a 1011 sequence-detector FSM, and an 8-bit LFSR whose period must be 255
- non-blocking vs. blocking assignment semantics, and the ordering between the active, `#0` and NBA regions
- parameter overrides (named and positional), operators, selects and loops
- error cases: undeclared names, bad ports, syntax errors, an `always` block with no timing control, and a zero-delay infinite loop

## Benchmark

`vsim-bench` generates a layered random netlist as Verilog text and pushes
it through the normal parser and elaborator. It then applies the same
random input vectors to three engines: the event-driven kernel, the
levelized engine on 1 thread, and the levelized engine on N threads. The
run fails if any output differs between engines.

```
./build/vsim-bench --gates 50000 --vectors 300 --threads 4
```

Sample run on a 2-vCPU cloud VM:

```
netlist:            50000 gates, 64 inputs, 16-bit, 33 levels (widest 1691)
parse + elaborate:  0.266 s
event-driven:       6.594 s  (48024394 node evaluations, 100 vectors)
levelized, 1 thread: 0.197 s
outputs match:      yes (8661 outputs checked per vector)
```

On that shared VM the 2-thread speedup varied between runs, from 0.8x to
1.7x, because of noisy neighbours. Run it on a quiet multi-core machine
for representative numbers. The event-driven kernel does much more work
than the levelized engine on this kind of workload. It re-evaluates gates
whenever an input glitches inside a time step, while the levelized engine
evaluates each gate exactly once per vector.

## Limitations

- Two-state logic (0/1 only). `x` and `z` digits in literals read as 0, and
  registers start at 0 rather than `x`.
- Signals are at most 64 bits wide. Memories (arrays), functions, tasks,
  `generate` and intra-assignment delays (`a = #5 b`) are not supported.
- Expression widths follow Verilog's self-determined rules for `~`, `-`,
  reductions and concatenation. Arithmetic runs on 64-bit words and is
  truncated when assigned.
- `$display` supports `%d %b %h %x %o %c %t` and their `%0` forms.
