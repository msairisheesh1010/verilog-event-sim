// levelize.cpp - Levelized (cycle-based) evaluation with a thread pool.
#include "levelize.h"

#include <algorithm>

#include "eval.h"

namespace vsim {

LevelizedEvaluator::LevelizedEvaluator(const Design& design, int threads)
    : design_(design), threads_(std::max(1, threads)) {
  const size_t nNodes = design.comb.size();
  std::vector<int> driver(design.signals.size(), -1);
  for (size_t c = 0; c < nNodes; ++c) {
    int sig = design.comb[c].lhs.signal;
    if (driver[sig] != -1)
      throw LevelizeError("signal '" + design.signals[sig].name + "' has more than one continuous driver");
    driver[sig] = static_cast<int>(c);
  }

  // Kahn's algorithm over the node graph; a node's level is one more than the
  // deepest node that drives any of its inputs.
  std::vector<std::vector<int>> consumers(nNodes);
  std::vector<int> pending(nNodes, 0), level(nNodes, 0);
  for (size_t c = 0; c < nNodes; ++c) {
    for (int sig : design.comb[c].inputs) {
      int d = driver[sig];
      if (d >= 0) {
        consumers[d].push_back(static_cast<int>(c));
        ++pending[c];
      }
    }
  }
  std::vector<int> ready;
  for (size_t c = 0; c < nNodes; ++c)
    if (pending[c] == 0) ready.push_back(static_cast<int>(c));
  size_t visited = 0;
  while (!ready.empty()) {
    int c = ready.back();
    ready.pop_back();
    ++visited;
    if (static_cast<size_t>(level[c]) >= levels_.size()) levels_.resize(level[c] + 1);
    levels_[level[c]].push_back(c);
    for (int next : consumers[c]) {
      level[next] = std::max(level[next], level[c] + 1);
      if (--pending[next] == 0) ready.push_back(next);
    }
  }
  if (visited != nNodes) throw LevelizeError("combinational loop detected; cannot levelize");

  for (int w = 1; w < threads_; ++w) workers_.emplace_back(&LevelizedEvaluator::workerLoop, this, w);
}

LevelizedEvaluator::~LevelizedEvaluator() {
  stop_.store(true);
  jobGeneration_.fetch_add(1);
  for (auto& t : workers_) t.join();
}

size_t LevelizedEvaluator::widestLevel() const {
  size_t w = 0;
  for (const auto& l : levels_) w = std::max(w, l.size());
  return w;
}

void LevelizedEvaluator::evalNode(int node, uint64_t* values) const {
  const CombNode& n = design_.comb[node];
  uint64_t v = vsim::evaluate(n.rhs, values, 0);
  int sigWidth = design_.signals[n.lhs.signal].width;
  if (!n.lhs.dynamicIndex && n.lhs.lsb == 0 && n.lhs.width == sigWidth) {
    values[n.lhs.signal] = v & maskFor(sigWidth);
    return;
  }
  int lsb = n.lhs.lsb;
  if (n.lhs.dynamicIndex) {
    uint64_t i = vsim::evaluate(n.lhs.index, values, 0);
    if (i >= static_cast<uint64_t>(sigWidth)) return;
    lsb = static_cast<int>(i);
  }
  uint64_t m = maskFor(n.lhs.width) << lsb;
  values[n.lhs.signal] = (values[n.lhs.signal] & ~m) | ((v << lsb) & m);
}

void LevelizedEvaluator::barrier() {
  unsigned myPhase = phase_.load(std::memory_order_acquire);
  if (arrived_.fetch_add(1, std::memory_order_acq_rel) + 1 == threads_) {
    arrived_.store(0, std::memory_order_relaxed);
    phase_.store(myPhase + 1, std::memory_order_release);
  } else {
    int spins = 0;
    while (phase_.load(std::memory_order_acquire) == myPhase) {
      if (++spins > 1000) std::this_thread::yield();
    }
  }
}

void LevelizedEvaluator::runLevels(int worker, uint64_t* values) {
  for (const auto& lvl : levels_) {
    // Static partition: worker k evaluates the k-th contiguous slice.
    size_t n = lvl.size();
    size_t begin = n * worker / threads_;
    size_t end = n * (worker + 1) / threads_;
    for (size_t i = begin; i < end; ++i) evalNode(lvl[i], values);
    if (threads_ > 1) barrier();
  }
}

void LevelizedEvaluator::workerLoop(int worker) {
  unsigned seen = 0;
  while (true) {
    unsigned gen;
    int spins = 0;
    while ((gen = jobGeneration_.load(std::memory_order_acquire)) == seen) {
      if (++spins > 1000) std::this_thread::yield();
    }
    seen = gen;
    if (stop_.load()) return;
    runLevels(worker, jobValues_);
    barrier();  // tell the caller this worker is done
  }
}

void LevelizedEvaluator::evaluate(std::vector<uint64_t>& values) {
  if (threads_ == 1) {
    for (const auto& lvl : levels_)
      for (int node : lvl) evalNode(node, values.data());
    return;
  }
  jobValues_ = values.data();
  jobGeneration_.fetch_add(1, std::memory_order_release);
  runLevels(0, values.data());
  barrier();
}

}  // namespace vsim
