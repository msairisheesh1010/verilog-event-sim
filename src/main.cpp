// main.cpp - Command-line driver: vsim [options] file.v ...
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "elab.h"
#include "parser.h"
#include "sim.h"

namespace {

void usage() {
  std::cerr << "usage: vsim [--top NAME] [--vcd FILE] [--max-time N] [--stats] FILE.v...\n"
               "  --top NAME      top-level module (default: the only uninstantiated module)\n"
               "  --vcd FILE      dump every signal to a VCD waveform file\n"
               "  --max-time N    stop at simulation time N\n"
               "  --stats         print scheduler statistics to stderr\n";
}

}  // namespace

int main(int argc, char** argv) {
  std::string top, vcd;
  uint64_t maxTime = ~0ULL;
  bool stats = false;
  std::vector<std::string> files;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto value = [&]() -> std::string {
      if (i + 1 >= argc) {
        usage();
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--top") top = value();
    else if (a == "--vcd") vcd = value();
    else if (a == "--max-time") maxTime = std::stoull(value());
    else if (a == "--stats") stats = true;
    else if (a == "-h" || a == "--help") { usage(); return 0; }
    else if (!a.empty() && a[0] == '-') { usage(); return 2; }
    else files.push_back(a);
  }
  if (files.empty()) {
    usage();
    return 2;
  }

  std::string source;
  for (const std::string& f : files) {
    std::ifstream in(f);
    if (!in) {
      std::cerr << "vsim: cannot open " << f << "\n";
      return 1;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    source += ss.str() + "\n";
  }

  try {
    vsim::Design design = vsim::elaborate(vsim::parseSource(source), top);
    vsim::Simulator sim(design, std::cout);
    if (!vcd.empty()) sim.enableVcd(vcd);
    uint64_t end = sim.run(maxTime);
    if (stats) {
      const vsim::SimStats& s = sim.stats();
      std::cerr << "end time:         " << end << "\n"
                << "signals:          " << design.signals.size() << "\n"
                << "continuous nodes: " << design.comb.size() << "\n"
                << "processes:        " << design.processes.size() << "\n"
                << "time steps:       " << s.timeSteps << "\n"
                << "delta cycles:     " << s.deltaCycles << "\n"
                << "process resumes:  " << s.processResumes << "\n"
                << "comb evaluations: " << s.combEvaluations << "\n"
                << "value changes:    " << s.valueChanges << "\n";
    }
  } catch (const std::exception& e) {
    std::cerr << "vsim: error: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
