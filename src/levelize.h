// levelize.h - Static levelization and parallel evaluation of combinational logic.
//
// Continuous assigns are sorted into levels so that every node only reads
// signals produced by earlier levels (or by primary inputs). All nodes inside
// one level are independent, so a level can be split across worker threads;
// threads meet at a barrier before the next level starts.
#pragma once

#include <atomic>
#include <cstdint>
#include <stdexcept>
#include <thread>
#include <vector>

#include "design.h"

namespace vsim {

struct LevelizeError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

class LevelizedEvaluator {
 public:
  // Throws LevelizeError if the logic has a combinational loop or if a signal
  // is driven by more than one continuous assign.
  LevelizedEvaluator(const Design& design, int threads);
  ~LevelizedEvaluator();
  LevelizedEvaluator(const LevelizedEvaluator&) = delete;
  LevelizedEvaluator& operator=(const LevelizedEvaluator&) = delete;

  // Evaluates every continuous assign once, in level order, updating 'values'.
  void evaluate(std::vector<uint64_t>& values);

  size_t levelCount() const { return levels_.size(); }
  size_t widestLevel() const;
  int threads() const { return threads_; }

 private:
  const Design& design_;
  int threads_;
  std::vector<std::vector<int>> levels_;  // comb node indices per level

  // Worker pool synchronised with a sense-reversing spin barrier.
  std::vector<std::thread> workers_;
  std::atomic<int> arrived_{0};
  std::atomic<unsigned> phase_{0};
  std::atomic<bool> stop_{false};
  std::atomic<unsigned> jobGeneration_{0};
  uint64_t* jobValues_ = nullptr;

  void barrier();
  void runLevels(int worker, uint64_t* values);
  void workerLoop(int worker);
  void evalNode(int node, uint64_t* values) const;
};

}  // namespace vsim
