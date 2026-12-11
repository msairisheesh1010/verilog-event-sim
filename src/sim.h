// sim.h - Event-driven simulation kernel.
//
// Implements the IEEE 1364 stratified event queue for one time step:
//   active region    - process resumptions and continuous-assign updates
//   inactive region  - processes that executed #0
//   NBA region       - updates from non-blocking assignments (<=)
// When all three are empty, time advances to the next scheduled event, taken
// from a timing wheel (near future) backed by an ordered map (far future).
#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "design.h"
#include "vcd.h"

namespace vsim {

struct SimError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct SimStats {
  uint64_t timeSteps = 0;        // distinct simulation times visited
  uint64_t deltaCycles = 0;      // NBA-region passes (each is one delta cycle)
  uint64_t processResumes = 0;   // times a process was woken up
  uint64_t combEvaluations = 0;  // continuous-assign evaluations
  uint64_t valueChanges = 0;     // signal updates that changed a value
};

// Timing wheel: O(1) scheduling for events less than kSlots ahead; events
// further out wait in an ordered map and move into the wheel as time advances.
class TimingWheel {
 public:
  static constexpr uint64_t kSlots = 1024;
  TimingWheel() : slots_(kSlots) {}
  void schedule(uint64_t now, uint64_t when, int process);
  // Pops every process due at the next time after 'now'. Returns false if empty.
  bool popNext(uint64_t now, uint64_t& when, std::vector<int>& due);
  bool empty() const { return nearCount_ == 0 && far_.empty(); }

 private:
  std::vector<std::vector<int>> slots_;
  std::map<uint64_t, std::vector<int>> far_;
  size_t nearCount_ = 0;
};

class Simulator {
 public:
  Simulator(const Design& design, std::ostream& out);
  ~Simulator();

  void enableVcd(const std::string& path);  // dump from time 0
  // Runs until $finish, until nothing is scheduled, or until maxTime.
  uint64_t run(uint64_t maxTime = ~0ULL);

  // Lower-level control, used by the benchmark to drive inputs directly:
  void initialize();                     // queue the time-0 events (once)
  void poke(int signal, uint64_t value); // change a signal now
  void settle();                         // run the current time step to quiescence

  const SimStats& stats() const { return stats_; }
  uint64_t value(int signal) const { return values_[signal]; }
  bool finished() const { return finished_; }

 private:
  struct ProcState {
    size_t pc = 0;
    uint64_t waitGeneration = 0;  // bumps when the process wakes; stale waits are ignored
    bool done = false;
  };
  struct Waiter {
    int process;
    uint64_t generation;
    int edge;
  };
  struct Event {
    bool isProcess;
    int id;
  };
  struct NbaUpdate {
    int signal, lsb, width;
    uint64_t value;
  };

  const Design& design_;
  std::ostream& out_;
  std::vector<uint64_t> values_;
  std::vector<ProcState> procs_;
  std::vector<std::vector<Waiter>> waiters_;  // per signal
  std::vector<std::vector<int>> fanout_;      // per signal: comb nodes that read it
  std::vector<char> combQueued_;
  std::deque<Event> active_, inactive_;
  std::vector<NbaUpdate> nba_;
  TimingWheel wheel_;
  uint64_t now_ = 0;
  bool finished_ = false;
  bool initialized_ = false;
  SimStats stats_;
  std::unique_ptr<VcdWriter> vcd_;
  std::string pendingDumpFile_;

  void write(int signal, int lsb, int width, uint64_t v);
  void executeProcess(int id);
  void evaluateComb(int id);
  bool resolveTarget(const LValue& lv, int& lsb);
  std::string format(const Instr& in);
};

}  // namespace vsim
