#include "myotis/analysis/LoopInfo.h"

#include <stack>

namespace myotis {

void LoopInfo::compute(IRFunction &f, const DominatorTree &dt) {
  loops_.clear();

  // Find back edges: X -> H such that H dominates X.
  for (auto &bbu : f.blocks()) {
    BasicBlock *X = bbu.get();
    for (BasicBlock *H : X->successors()) {
      if (!dt.dominates(H, X)) continue;

      // Find or create a loop with header H.
      Loop *L = nullptr;
      for (auto &lp : loops_) {
        if (lp.header == H) { L = &lp; break; }
      }
      if (!L) {
        loops_.push_back(Loop{});
        L = &loops_.back();
        L->header = H;
        L->blocks.insert(H);
      }
      L->latches.push_back(X);

      // Reverse reachability from X back to H via predecessors, stopping
      // at H. Everything we traverse is in the loop.
      std::stack<BasicBlock *> stk;
      if (L->blocks.insert(X).second) stk.push(X);
      while (!stk.empty()) {
        BasicBlock *B = stk.top(); stk.pop();
        for (BasicBlock *p : B->predecessors()) {
          if (L->blocks.insert(p).second) stk.push(p);
        }
      }
    }
  }

  // Compute exit / exiting block lists.
  for (auto &L : loops_) {
    for (BasicBlock *B : L.blocks) {
      bool isExiting = false;
      for (BasicBlock *S : B->successors()) {
        if (!L.blocks.count(S)) {
          isExiting = true;
          // Avoid duplicates.
          bool found = false;
          for (auto *e : L.exits) if (e == S) { found = true; break; }
          if (!found) L.exits.push_back(S);
        }
      }
      if (isExiting) L.exitingBlocks.push_back(B);
    }
  }
}

const Loop *LoopInfo::getLoopFor(BasicBlock *bb) const {
  // Innermost = smallest by block count among containing loops.
  const Loop *best = nullptr;
  for (auto &L : loops_) {
    if (!L.contains(bb)) continue;
    if (!best || L.blocks.size() < best->blocks.size()) best = &L;
  }
  return best;
}

} // namespace myotis
