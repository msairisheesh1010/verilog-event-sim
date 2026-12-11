// sim.cpp - Event-driven simulation kernel (see sim.h for the region model).
#include "sim.h"

#include <algorithm>
#include <cctype>
#include <sstream>

#include "eval.h"

namespace vsim {

// --------------------------------------------------------------- timing wheel

void TimingWheel::schedule(uint64_t now, uint64_t when, int process) {
  if (when - now < kSlots) {
    slots_[when % kSlots].push_back(process);
    ++nearCount_;
  } else {
    far_[when].push_back(process);
  }
}

bool TimingWheel::popNext(uint64_t now, uint64_t& when, std::vector<int>& due) {
  due.clear();
  uint64_t nearTime = ~0ULL;
  if (nearCount_) {
    for (uint64_t k = 1; k < kSlots; ++k) {
      if (!slots_[(now + k) % kSlots].empty()) {
        nearTime = now + k;
        break;
      }
    }
  }
  uint64_t farTime = far_.empty() ? ~0ULL : far_.begin()->first;
  if (nearTime == ~0ULL && farTime == ~0ULL) return false;

  if (nearTime <= farTime) {
    when = nearTime;
    due.swap(slots_[nearTime % kSlots]);
    nearCount_ -= due.size();
    if (farTime == nearTime) {
      auto& extra = far_.begin()->second;
      due.insert(due.end(), extra.begin(), extra.end());
      far_.erase(far_.begin());
    }
  } else {
    when = farTime;
    due.swap(far_.begin()->second);
    far_.erase(far_.begin());
  }
  // Pull far events that now fall inside the wheel's window.
  while (!far_.empty() && far_.begin()->first - when < kSlots) {
    for (int p : far_.begin()->second) {
      slots_[far_.begin()->first % kSlots].push_back(p);
      ++nearCount_;
    }
    far_.erase(far_.begin());
  }
  return true;
}

// ------------------------------------------------------------------ simulator

Simulator::Simulator(const Design& design, std::ostream& out)
    : design_(design), out_(out) {
  const size_t n = design.signals.size();
  values_.resize(n);
  for (size_t i = 0; i < n; ++i) values_[i] = design.signals[i].value;
  procs_.resize(design.processes.size());
  waiters_.resize(n);
  fanout_.resize(n);
  combQueued_.assign(design.comb.size(), 0);
  for (size_t c = 0; c < design.comb.size(); ++c)
    for (int sig : design.comb[c].inputs) fanout_[sig].push_back(static_cast<int>(c));
}

Simulator::~Simulator() = default;

void Simulator::enableVcd(const std::string& path) {
  vcd_ = std::make_unique<VcdWriter>(design_, path);
  if (!vcd_->ok()) throw SimError("cannot open VCD file '" + path + "'");
  vcd_->begin(values_, now_);
}

bool Simulator::resolveTarget(const LValue& lv, int& lsb) {
  lsb = lv.lsb;
  if (!lv.dynamicIndex) return true;
  uint64_t i = evaluate(lv.index, values_.data(), now_);
  if (i >= static_cast<uint64_t>(design_.signals[lv.signal].width)) return false;  // out of range: no effect
  lsb = static_cast<int>(i);
  return true;
}

void Simulator::write(int signal, int lsb, int width, uint64_t v) {
  uint64_t old = values_[signal];
  uint64_t m = maskFor(width) << lsb;
  uint64_t updated = ((old & ~m) | ((v << lsb) & m)) & maskFor(design_.signals[signal].width);
  if (updated == old) return;
  values_[signal] = updated;
  ++stats_.valueChanges;
  if (vcd_) vcd_->change(signal, updated, now_);

  // Continuous assigns that read this signal are re-evaluated in the active region.
  for (int c : fanout_[signal]) {
    if (!combQueued_[c]) {
      combQueued_[c] = 1;
      active_.push_back({false, c});
    }
  }

  // Wake processes waiting on this signal; drop waits that are no longer current.
  auto& list = waiters_[signal];
  if (list.empty()) return;
  bool rose = !(old & 1) && (updated & 1);
  bool fell = (old & 1) && !(updated & 1);
  std::vector<Waiter> keep;
  keep.reserve(list.size());
  for (const Waiter& w : list) {
    ProcState& p = procs_[w.process];
    if (p.waitGeneration != w.generation) continue;  // already woken by another signal
    bool hit = w.edge == 0 || (w.edge > 0 && rose) || (w.edge < 0 && fell);
    if (hit) {
      ++p.waitGeneration;
      active_.push_back({true, w.process});
    } else {
      keep.push_back(w);
    }
  }
  list.swap(keep);
}

void Simulator::evaluateComb(int id) {
  combQueued_[id] = 0;
  ++stats_.combEvaluations;
  const CombNode& n = design_.comb[id];
  int lsb;
  if (!resolveTarget(n.lhs, lsb)) return;
  write(n.lhs.signal, lsb, n.lhs.width, evaluate(n.rhs, values_.data(), now_));
}

namespace {

std::string toBase(uint64_t v, int width, int bitsPerDigit, bool pad) {
  static const char* digits = "0123456789abcdef";
  int nDigits = (width + bitsPerDigit - 1) / bitsPerDigit;
  std::string s;
  for (int d = nDigits - 1; d >= 0; --d) s += digits[(v >> (d * bitsPerDigit)) & ((1u << bitsPerDigit) - 1)];
  if (!pad) {
    size_t first = s.find_first_not_of('0');
    s = first == std::string::npos ? "0" : s.substr(first);
  }
  return s;
}

std::string toDecimal(uint64_t v, int width, bool pad) {
  std::string s = std::to_string(v);
  if (pad) {
    size_t maxDigits = std::to_string(maskFor(width)).size();
    if (s.size() < maxDigits) s = std::string(maxDigits - s.size(), ' ') + s;
  }
  return s;
}

}  // namespace

std::string Simulator::format(const Instr& in) {
  std::ostringstream os;
  size_t arg = 0;
  auto next = [&](uint64_t& v, int& w) {
    if (arg >= in.args.size()) throw SimError("$display: not enough arguments for format \"" + in.text + "\"");
    const RExpr& e = in.args[arg++];
    v = evaluate(e, values_.data(), now_) & maskFor(e.width);
    w = e.width;
  };
  if (!in.hasText) {
    for (size_t k = 0; k < in.args.size(); ++k) {
      uint64_t v;
      int w;
      next(v, w);
      os << toDecimal(v, w, true);
    }
    return os.str();
  }
  const std::string& f = in.text;
  for (size_t i = 0; i < f.size(); ++i) {
    if (f[i] != '%') {
      os << f[i];
      continue;
    }
    if (++i >= f.size()) break;
    bool minimal = false;
    while (i < f.size() && std::isdigit(static_cast<unsigned char>(f[i]))) {
      minimal = true;  // %0d, %0b ... (field widths other than 0 are treated the same)
      ++i;
    }
    char c = static_cast<char>(std::tolower(static_cast<unsigned char>(f[i])));
    uint64_t v;
    int w;
    switch (c) {
      case '%': os << '%'; break;
      case 'd': next(v, w); os << toDecimal(v, w, !minimal); break;
      case 'b': next(v, w); os << toBase(v, w, 1, !minimal); break;
      case 'o': next(v, w); os << toBase(v, w, 3, !minimal); break;
      case 'h':
      case 'x': next(v, w); os << toBase(v, w, 4, !minimal); break;
      case 'c': next(v, w); os << static_cast<char>(v & 0xff); break;
      case 't': {
        next(v, w);
        std::string s = std::to_string(v);
        if (!minimal && s.size() < 20) s = std::string(20 - s.size(), ' ') + s;
        os << s;
        break;
      }
      default:
        throw SimError(std::string("$display: unsupported format %") + f[i]);
    }
  }
  return os.str();
}

void Simulator::executeProcess(int id) {
  ProcState& p = procs_[id];
  if (p.done) return;
  ++stats_.processResumes;
  const auto& code = design_.processes[id].code;
  uint64_t steps = 0;
  while (true) {
    if (++steps > 50'000'000)
      throw SimError(design_.processes[id].name + ": stuck in a loop with no delay or event control");
    const Instr& in = code[p.pc];
    switch (in.op) {
      case OpCode::BlockingAssign: {
        int lsb;
        uint64_t v = evaluate(in.expr, values_.data(), now_);
        if (resolveTarget(in.lhs, lsb)) write(in.lhs.signal, lsb, in.lhs.width, v);
        ++p.pc;
        break;
      }
      case OpCode::NonBlockingAssign: {
        // The right-hand side and the target bit are sampled now; the update
        // happens later, in the NBA region.
        int lsb;
        uint64_t v = evaluate(in.expr, values_.data(), now_);
        if (resolveTarget(in.lhs, lsb)) nba_.push_back({in.lhs.signal, lsb, in.lhs.width, v});
        ++p.pc;
        break;
      }
      case OpCode::JumpIfZero:
        p.pc = evaluate(in.expr, values_.data(), now_) ? p.pc + 1 : static_cast<size_t>(in.target);
        break;
      case OpCode::Jump:
        p.pc = static_cast<size_t>(in.target);
        break;
      case OpCode::Delay: {
        uint64_t d = evaluate(in.expr, values_.data(), now_);
        ++p.pc;
        if (d == 0) inactive_.push_back({true, id});
        else wheel_.schedule(now_, now_ + d, id);
        return;
      }
      case OpCode::Wait:
        ++p.pc;
        for (const SensItem& s : in.sens) waiters_[s.signal].push_back({id, p.waitGeneration, s.edge});
        if (in.sens.empty()) p.done = true;  // @* with nothing to wait on never wakes
        return;
      case OpCode::Display:
        out_ << format(in) << "\n";
        ++p.pc;
        break;
      case OpCode::Write:
        out_ << format(in);
        ++p.pc;
        break;
      case OpCode::Finish:
        finished_ = true;
        p.done = true;
        return;
      case OpCode::DumpFile:
        pendingDumpFile_ = in.text;
        ++p.pc;
        break;
      case OpCode::DumpVars:
        if (!vcd_) enableVcd(pendingDumpFile_.empty() ? "dump.vcd" : pendingDumpFile_);
        ++p.pc;
        break;
      case OpCode::Halt:
        p.done = true;
        return;
    }
  }
}

void Simulator::initialize() {
  if (initialized_) return;
  initialized_ = true;
  // Time 0: every continuous assign is evaluated once and every process starts.
  for (size_t c = 0; c < design_.comb.size(); ++c) {
    combQueued_[c] = 1;
    active_.push_back({false, static_cast<int>(c)});
  }
  for (size_t p = 0; p < design_.processes.size(); ++p) active_.push_back({true, static_cast<int>(p)});
}

void Simulator::settle() {
  // Settle the current time step: active, then inactive, then NBA.
  while (!finished_) {
    if (!active_.empty()) {
      Event e = active_.front();
      active_.pop_front();
      if (e.isProcess) executeProcess(e.id);
      else evaluateComb(e.id);
    } else if (!inactive_.empty()) {
      active_.swap(inactive_);
    } else if (!nba_.empty()) {
      ++stats_.deltaCycles;
      std::vector<NbaUpdate> batch;
      batch.swap(nba_);
      for (const NbaUpdate& u : batch) write(u.signal, u.lsb, u.width, u.value);
    } else {
      break;
    }
  }
}

void Simulator::poke(int signal, uint64_t v) {
  write(signal, 0, design_.signals[signal].width, v);
}

uint64_t Simulator::run(uint64_t maxTime) {
  initialize();
  std::vector<int> due;
  while (true) {
    ++stats_.timeSteps;
    settle();
    if (finished_) break;
    uint64_t next;
    if (!wheel_.popNext(now_, next, due)) break;
    if (next > maxTime) break;
    now_ = next;
    for (int p : due) active_.push_back({true, p});
  }
  if (vcd_) vcd_->finish(now_);
  return now_;
}

}  // namespace vsim
