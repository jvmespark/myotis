#include "myotis/codegen/CodegenSupport.h"

#include "myotis/ir/Module.h"
#include "myotis/ir/Value.h"

#include <algorithm>
#include <functional>
#include <queue>
#include <set>
#include <stack>
#include <unordered_set>

namespace myotis {

// ---------------------------------------------------------------------------
// Linearization
// ---------------------------------------------------------------------------
LinearOrder linearize(IRFunction &f) {
  LinearOrder lo;
  if (!f.entry()) return lo;

  // Reverse-postorder over the CFG.
  std::vector<BasicBlock *> postorder;
  std::unordered_set<BasicBlock *> visited;
  struct Frame {
    BasicBlock *bb;
    std::vector<BasicBlock *> succ;
    std::size_t idx;
  };
  std::stack<Frame> st;
  st.push({f.entry(), f.entry()->successors(), 0});
  visited.insert(f.entry());
  while (!st.empty()) {
    Frame &top = st.top();
    if (top.idx < top.succ.size()) {
      BasicBlock *next = top.succ[top.idx++];
      if (visited.insert(next).second)
        st.push({next, next->successors(), 0});
    } else {
      postorder.push_back(top.bb);
      st.pop();
    }
  }
  lo.blocks.assign(postorder.rbegin(), postorder.rend());

  // Assign linear indices.
  unsigned k = 0;
  for (BasicBlock *bb : lo.blocks) {
    for (auto &Iu : bb->instructions()) {
      lo.index[Iu.get()] = k++;
    }
  }
  lo.total = k;

  // Assign indices for arguments at linear index 0 conceptually.
  for (unsigned i = 0; i < f.numParams(); ++i) lo.index[f.arg(i)] = 0;

  return lo;
}

// ---------------------------------------------------------------------------
// Liveness intervals
// ---------------------------------------------------------------------------
std::vector<Interval> computeLiveness(IRFunction &f, const LinearOrder &lo) {
  std::vector<Interval> out;
  std::unordered_map<Value *, Interval *> map;

  auto bumpUse = [&](Value *v, unsigned at) {
    if (!v) return;
    auto it = map.find(v);
    if (it == map.end()) return;
    if (it->second->end < at) it->second->end = at;
  };

  // Seed: arguments are live from 0; initial `end` is the same.
  out.reserve(lo.total + f.numParams());
  for (unsigned i = 0; i < f.numParams(); ++i) {
    out.push_back({f.arg(i), 0, 0});
  }
  for (BasicBlock *bb : lo.blocks) {
    for (auto &Iu : bb->instructions()) {
      Instruction *I = Iu.get();
      if (!I->type()->isVoid())
        out.push_back({I, lo.index.at(I), lo.index.at(I)});
    }
  }
  for (auto &iv : out) map[iv.value] = &iv;

  // Walk all instructions and bump end on each operand use.
  for (BasicBlock *bb : lo.blocks) {
    for (auto &Iu : bb->instructions()) {
      Instruction *I = Iu.get();
      unsigned idx = lo.index.at(I);
      for (unsigned k = 0; k < I->numOperands(); ++k) {
        Value *op = I->operand(k);
        if (!op) continue;
        if (op->kind() == ValueKind::BasicBlock) continue;
        if (op->kind() == ValueKind::ConstantInt) continue;
        if (op->kind() == ValueKind::GlobalFunction) continue;
        bumpUse(op, idx);
      }
    }
  }

  // For values that are used by a phi in a successor block, extend the
  // interval to the start of that successor (so they remain live through
  // the back-edge / branch).
  for (BasicBlock *bb : lo.blocks) {
    for (auto &Iu : bb->instructions()) {
      if (Iu->opcode() != Opcode::Phi) continue;
      auto *P = static_cast<PhiInst *>(Iu.get());
      for (unsigned i = 0; i < P->numIncoming(); ++i) {
        Value *v = P->incomingValue(i);
        BasicBlock *src = P->incomingBlock(i);
        if (!src || !src->terminator()) continue;
        bumpUse(v, lo.index.at(src->terminator()));
      }
    }
  }

  return out;
}

// ---------------------------------------------------------------------------
// Linear-scan register allocator
// ---------------------------------------------------------------------------
std::unordered_map<Value *, Allocation>
LinearScanAllocator::allocate(IRFunction &f, const LinearOrder &lo,
                              std::vector<Interval> intervals) {
  std::unordered_map<Value *, Allocation> result;
  numSpillSlots_ = 0;

  // Sort by interval start.
  std::sort(intervals.begin(), intervals.end(),
            [](const Interval &a, const Interval &b) {
              return a.begin < b.begin;
            });

  // Active list, sorted by end ascending.
  struct Active {
    Interval interval;
    std::string reg;
  };
  auto cmpEnd = [](const Active &a, const Active &b) {
    return a.interval.end < b.interval.end ||
           (a.interval.end == b.interval.end &&
            a.interval.value < b.interval.value);
  };
  std::set<Active, decltype(cmpEnd)> active(cmpEnd);

  std::vector<std::string> freeRegs = physRegs_;

  for (auto &iv : intervals) {
    // Expire old intervals.
    for (auto it = active.begin(); it != active.end();) {
      if (it->interval.end < iv.begin) {
        freeRegs.push_back(it->reg);
        it = active.erase(it);
      } else {
        ++it;
      }
    }

    if (!freeRegs.empty()) {
      std::string reg = freeRegs.back();
      freeRegs.pop_back();
      result[iv.value] = Allocation{reg, -1};
      active.insert({iv, reg});
    } else {
      // Spill the longest-lived currently-active interval if it ends
      // later than this one; otherwise spill `iv`.
      auto last = std::prev(active.end());
      if (last->interval.end > iv.end) {
        result[iv.value] = Allocation{last->reg, -1};
        result[last->interval.value] = Allocation{"", static_cast<int>(numSpillSlots_++)};
        Active replacement{iv, last->reg};
        active.erase(last);
        active.insert(replacement);
      } else {
        result[iv.value] = Allocation{"", static_cast<int>(numSpillSlots_++)};
      }
    }
  }

  return result;
}

// ---------------------------------------------------------------------------
// List scheduler
// ---------------------------------------------------------------------------
void listSchedule(IRFunction &f, const LatencyModel &model) {
  // Per-block: build a DAG, topologically order honoring data deps. To
  // avoid breaking SSA invariants we keep phis at the top and the
  // terminator at the bottom; scheduling reorders only "middle"
  // instructions and only when each move is legal (no data-dep cycle).
  for (auto &bbu : f.blocks()) {
    BasicBlock *bb = bbu.get();
    auto &insts = bb->instructions();
    if (insts.size() < 3) continue;

    std::vector<Instruction *> middle;
    auto first = insts.begin();
    while (first != insts.end() && (*first)->opcode() == Opcode::Phi) ++first;
    if (first == insts.end()) continue;
    auto last = std::prev(insts.end());
    if (!(*last)->isTerminator()) ++last;

    for (auto it = first; it != last; ++it) middle.push_back(it->get());
    if (middle.size() < 2) continue;

    // Compute predecessors within `middle`.
    std::unordered_map<Instruction *, unsigned> indeg;
    std::unordered_map<Instruction *, std::vector<Instruction *>> succs;
    std::unordered_set<Instruction *> set(middle.begin(), middle.end());
    for (Instruction *I : middle) indeg[I] = 0;
    for (Instruction *I : middle) {
      for (unsigned k = 0; k < I->numOperands(); ++k) {
        Value *o = I->operand(k);
        if (!o || o->kind() != ValueKind::Instruction) continue;
        auto *In = static_cast<Instruction *>(o);
        if (set.count(In)) {
          succs[In].push_back(I);
          indeg[I]++;
        }
      }
      // Memory ordering: keep stores/loads/calls in original program order
      // by adding edges from the previous side-effecting op to this one.
    }
    Instruction *prevSE = nullptr;
    for (Instruction *I : middle) {
      if (opcodeHasSideEffects(I->opcode()) || I->opcode() == Opcode::Load) {
        if (prevSE) {
          succs[prevSE].push_back(I);
          indeg[I]++;
        }
        prevSE = I;
      }
    }

    // Priority: longer remaining chain (height) first.
    std::unordered_map<Instruction *, unsigned> height;
    std::function<unsigned(Instruction *)> calcHeight = [&](Instruction *I) {
      auto it = height.find(I);
      if (it != height.end()) return it->second;
      unsigned h = (model.latencyFor ? model.latencyFor(I->opcode()) : 1u);
      unsigned best = 0;
      for (Instruction *S : succs[I])
        best = std::max(best, calcHeight(S));
      height[I] = h + best;
      return height[I];
    };
    for (Instruction *I : middle) calcHeight(I);

    auto cmp = [&](Instruction *a, Instruction *b) {
      if (height[a] != height[b]) return height[a] < height[b];
      return a > b;
    };
    std::priority_queue<Instruction *, std::vector<Instruction *>, decltype(cmp)>
        ready(cmp);
    for (Instruction *I : middle) if (indeg[I] == 0) ready.push(I);

    std::vector<Instruction *> sched;
    while (!ready.empty()) {
      Instruction *I = ready.top(); ready.pop();
      sched.push_back(I);
      for (Instruction *S : succs[I]) {
        if (--indeg[S] == 0) ready.push(S);
      }
    }
    if (sched.size() != middle.size()) continue; // cycle: bail

    // Remove all middle instructions, then re-insert in scheduled order
    // before the terminator.
    std::vector<std::unique_ptr<Instruction>> owned;
    owned.reserve(middle.size());
    for (Instruction *I : middle) {
      auto u = bb->removeInstruction(I);
      if (u) owned.push_back(std::move(u));
    }
    std::unordered_map<Instruction *, std::size_t> idxOfOwned;
    for (std::size_t i = 0; i < owned.size(); ++i)
      idxOfOwned[owned[i].get()] = i;

    auto insertIt = bb->instructions().end();
    if (bb->terminator()) insertIt = std::prev(insertIt);
    for (Instruction *I : sched) {
      auto it = idxOfOwned.find(I);
      if (it == idxOfOwned.end()) continue;
      bb->insertBefore(insertIt, std::move(owned[it->second]));
    }
  }
}

} // namespace myotis
