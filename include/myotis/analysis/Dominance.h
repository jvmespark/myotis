// myotis/analysis/Dominance.h
//
// Dominator tree and dominance frontier computation. 
// Cooper-Harvery-Kennedy iterative implementation
// Used by Mem2Reg to determine where to insert phi nodes,
// and by LICM/loop analysis to find natural loops.
//
#pragma once

#include "myotis/ir/Function.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace myotis {

class DominatorTree {
public:
  // Build the dominator tree for `f`. Pre-condition: every block is
  // reachable from `f.entry()`.
  void compute(IRFunction &f);

  BasicBlock *immediateDominator(BasicBlock *bb) const {
    auto it = idom_.find(bb);
    return it == idom_.end() ? nullptr : it->second;
  }

  // Returns true if A dominates B (A == B counts as dominating).
  bool dominates(BasicBlock *a, BasicBlock *b) const;

  // Reverse postorder (used by many passes).
  const std::vector<BasicBlock *> &rpo() const { return rpo_; }

  // For convenience — block-children iteration of the dominator tree.
  std::vector<BasicBlock *> domChildren(BasicBlock *bb) const;

private:
  std::unordered_map<BasicBlock *, BasicBlock *> idom_;
  std::unordered_map<BasicBlock *, unsigned> rpoIndex_;
  std::vector<BasicBlock *> rpo_;
  IRFunction *fn_ = nullptr;

  BasicBlock *intersect(BasicBlock *a, BasicBlock *b) const;
};

// Dominance frontier — DF(X) = blocks Y such that X dominates a predecessor
// of Y but does not strictly dominate Y itself.
class DominanceFrontier {
public:
  void compute(IRFunction &f, const DominatorTree &dt);

  const std::unordered_set<BasicBlock *> &df(BasicBlock *bb) const {
    static const std::unordered_set<BasicBlock *> empty;
    auto it = df_.find(bb);
    return it == df_.end() ? empty : it->second;
  }

private:
  std::unordered_map<BasicBlock *, std::unordered_set<BasicBlock *>> df_;
};

} // namespace myotis
