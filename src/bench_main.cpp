// bench_main.cpp - Compares event-driven and levelized (serial / parallel)
// evaluation of a large random combinational netlist.
//
// The netlist is generated as Verilog text and goes through the normal
// parser and elaborator, so the benchmark exercises the whole front end.
// Every engine must produce identical outputs for every input vector;
// the run fails if any checksum differs.
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "elab.h"
#include "levelize.h"
#include "parser.h"
#include "sim.h"

namespace {

// Builds a layered random netlist, like a wide datapath: most gates read from
// the layer directly before them, some from any earlier signal.
std::string generateNetlist(int gates, int inputs, int width, int layers, uint32_t seed) {
  std::mt19937 rng(seed);
  std::ostringstream v;
  v << "module bench;\n";
  for (int i = 0; i < inputs; ++i) v << "  reg [" << width - 1 << ":0] in" << i << ";\n";
  const char* ops[] = {"&", "|", "^", "+", "-"};
  auto name = [&](int k) { return k < inputs ? "in" + std::to_string(k) : "g" + std::to_string(k - inputs); };
  int perLayer = std::max(1, gates / layers);
  for (int g = 0; g < gates; ++g) {
    int layer = g / perLayer;
    // Signal numbering: inputs first, then gates in order.
    int prevBegin = layer == 0 ? 0 : inputs + (layer - 1) * perLayer;
    int prevEnd = layer == 0 ? inputs : inputs + layer * perLayer;
    auto pick = [&]() {
      if (rng() % 4 == 0) return static_cast<int>(rng() % prevEnd);  // any earlier signal
      return prevBegin + static_cast<int>(rng() % (prevEnd - prevBegin));
    };
    std::string a = name(pick()), b = name(pick());
    v << "  wire [" << width - 1 << ":0] g" << g << " = ";
    if (rng() % 8 == 0) v << "~(" << a << " " << ops[rng() % 5] << " " << b << ");\n";
    else v << a << " " << ops[rng() % 5] << " " << b << ";\n";
  }
  v << "endmodule\n";
  return v.str();
}

double seconds(std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b) {
  return std::chrono::duration<double>(b - a).count();
}

}  // namespace

int main(int argc, char** argv) {
  int gates = 50000, inputs = 64, vectors = 200, width = 16, layers = 32;
  int threads = static_cast<int>(std::max(2u, std::thread::hardware_concurrency()));
  uint32_t seed = 1;
  for (int i = 1; i + 1 < argc; i += 2) {
    std::string a = argv[i];
    int v = std::stoi(argv[i + 1]);
    if (a == "--gates") gates = v;
    else if (a == "--inputs") inputs = v;
    else if (a == "--vectors") vectors = v;
    else if (a == "--threads") threads = v;
    else if (a == "--width") width = v;
    else if (a == "--layers") layers = v;
    else if (a == "--seed") seed = static_cast<uint32_t>(v);
    else {
      std::cerr << "usage: vsim-bench [--gates N] [--inputs N] [--vectors N] [--threads N] [--width W] [--layers L] [--seed S]\n";
      return 2;
    }
  }

  auto t0 = std::chrono::steady_clock::now();
  std::string src = generateNetlist(gates, inputs, width, layers, seed);
  vsim::Design design = vsim::elaborate(vsim::parseSource(src));
  auto t1 = std::chrono::steady_clock::now();

  std::vector<int> inputSigs, outputSigs;
  std::vector<char> read(design.signals.size(), 0);
  for (const auto& n : design.comb)
    for (int s : n.inputs) read[s] = 1;
  for (size_t s = 0; s < design.signals.size(); ++s) {
    if (design.signals[s].isReg) inputSigs.push_back(static_cast<int>(s));
    else if (!read[s]) outputSigs.push_back(static_cast<int>(s));  // primary outputs
  }

  // Same random input vectors for every engine.
  std::mt19937_64 rng(seed * 7919u);
  std::vector<std::vector<uint64_t>> stimulus(vectors, std::vector<uint64_t>(inputSigs.size()));
  for (auto& vec : stimulus)
    for (auto& x : vec) x = rng() & vsim::maskFor(width);

  auto checksum = [&](auto valueOf) {
    uint64_t h = 1469598103934665603ULL;
    for (int s : outputSigs) h = (h ^ valueOf(s)) * 1099511628211ULL;
    return h;
  };

  // 1. Event-driven kernel.
  std::vector<uint64_t> eventSums;
  std::ostringstream sink;
  vsim::Simulator sim(design, sink);
  auto e0 = std::chrono::steady_clock::now();
  sim.initialize();
  sim.settle();
  for (const auto& vec : stimulus) {
    for (size_t k = 0; k < inputSigs.size(); ++k) sim.poke(inputSigs[k], vec[k]);
    sim.settle();
    eventSums.push_back(checksum([&](int s) { return sim.value(s); }));
  }
  auto e1 = std::chrono::steady_clock::now();

  // 2. Levelized, single thread and multi-thread.
  auto runLevelized = [&](int nThreads, double& secs) {
    vsim::LevelizedEvaluator lev(design, nThreads);
    std::vector<uint64_t> values(design.signals.size(), 0);
    std::vector<uint64_t> sums;
    auto a = std::chrono::steady_clock::now();
    for (const auto& vec : stimulus) {
      for (size_t k = 0; k < inputSigs.size(); ++k) values[inputSigs[k]] = vec[k];
      lev.evaluate(values);
      sums.push_back(checksum([&](int s) { return values[s]; }));
    }
    secs = seconds(a, std::chrono::steady_clock::now());
    return sums;
  };
  double serialSecs = 0, parallelSecs = 0;
  std::vector<uint64_t> serialSums = runLevelized(1, serialSecs);
  std::vector<uint64_t> parallelSums = runLevelized(threads, parallelSecs);

  vsim::LevelizedEvaluator info(design, 1);
  double eventSecs = seconds(e0, e1);
  bool match = eventSums == serialSums && serialSums == parallelSums;

  std::cout << std::fixed << std::setprecision(3)
            << "netlist:            " << design.comb.size() << " gates, " << inputs << " inputs, " << width
            << "-bit, " << info.levelCount() << " levels (widest " << info.widestLevel() << ")\n"
            << "parse + elaborate:  " << seconds(t0, t1) << " s\n"
            << "input vectors:      " << vectors << "\n"
            << "event-driven:       " << eventSecs << " s  (" << sim.stats().combEvaluations << " node evaluations)\n"
            << "levelized, 1 thread:" << " " << serialSecs << " s\n"
            << "levelized, " << threads << " threads: " << parallelSecs << " s\n"
            << "parallel speedup:   " << std::setprecision(2) << serialSecs / parallelSecs << "x over 1 thread\n"
            << "outputs match:      " << (match ? "yes" : "NO") << " (" << outputSigs.size()
            << " outputs checked per vector)\n";
  return match ? 0 : 1;
}
