// myotis/analysis/LoopInfo.h
//
// Discovers natural loops by finding back-edges (X -> H where H dominates
// X) and computing the loop body via reverse reachability bounded by H.
//
#pragma once

#include "myotis/analysis/Dominance.h"
#include "myotis/ir/Function.h"

#include <unordered_set>
#include <vector>

namespace myotis {

struct Loop {
  BasicBlock *header = nullptr;
  std::unordered_set<BasicBlock *> blocks;
  std::vector<BasicBlock *> latches;
  std::vector<BasicBlock *> exits;          // blocks outside the loop
  std::vector<BasicBlock *> exitingBlocks;  // blocks inside that branch out

  bool contains(BasicBlock *bb) const { return blocks.count(bb) != 0; }
};

class LoopInfo {
public:
  void compute(IRFunction &f, const DominatorTree &dt);

  const std::vector<Loop> &loops() const { return loops_; }

  // Returns the innermost loop containing `bb`, or nullptr.
  const Loop *getLoopFor(BasicBlock *bb) const;

private:
  std::vector<Loop> loops_;
};

} // namespace myotis
