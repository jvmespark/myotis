#include "myotis/analysis/Dominance.h"

#include <algorithm>
#include <stack>

namespace myotis {

// ---------------------------------------------------------------------------
// Dominator tree (Cooper-Harvey-Kennedy iterative algorithm)
// ---------------------------------------------------------------------------
void DominatorTree::compute(IRFunction &f) {
  fn_ = &f;
  idom_.clear();
  rpo_.clear();
  rpoIndex_.clear();

  // Build reverse postorder via iterative DFS.
  std::unordered_set<BasicBlock *> visited;
  std::vector<BasicBlock *> postorder;

  struct Frame {
    BasicBlock *bb;
    std::vector<BasicBlock *> succ;
    std::size_t idx;
  };
  std::vector<Frame> stack;
  if (!f.entry()) return;
  stack.push_back({f.entry(), f.entry()->successors(), 0});
  visited.insert(f.entry());
  while (!stack.empty()) {
    Frame &top = stack.back();
    if (top.idx < top.succ.size()) {
      BasicBlock *next = top.succ[top.idx++];
      if (visited.insert(next).second)
        stack.push_back({next, next->successors(), 0});
    } else {
      postorder.push_back(top.bb);
      stack.pop_back();
    }
  }
  rpo_.assign(postorder.rbegin(), postorder.rend());
  for (unsigned i = 0; i < rpo_.size(); ++i) rpoIndex_[rpo_[i]] = i;

  BasicBlock *entry = f.entry();
  idom_[entry] = entry;

  bool changed = true;
  while (changed) {
    changed = false;
    for (BasicBlock *b : rpo_) {
      if (b == entry) continue;
      auto preds = b->predecessors();
      if (preds.empty()) continue;

      // Pick the first processed predecessor as initial.
      BasicBlock *newIdom = nullptr;
      for (BasicBlock *p : preds) {
        if (idom_.count(p)) { newIdom = p; break; }
      }
      if (!newIdom) continue;

      for (BasicBlock *p : preds) {
        if (p == newIdom) continue;
        if (idom_.count(p)) newIdom = intersect(p, newIdom);
      }
      auto it = idom_.find(b);
      if (it == idom_.end() || it->second != newIdom) {
        idom_[b] = newIdom;
        changed = true;
      }
    }
  }
}

BasicBlock *DominatorTree::intersect(BasicBlock *a, BasicBlock *b) const {
  // Walk up via idom pointers, comparing RPO indices (higher = deeper).
  while (a != b) {
    while (rpoIndex_.at(a) > rpoIndex_.at(b)) a = idom_.at(a);
    while (rpoIndex_.at(b) > rpoIndex_.at(a)) b = idom_.at(b);
  }
  return a;
}

bool DominatorTree::dominates(BasicBlock *a, BasicBlock *b) const {
  while (b) {
    if (a == b) return true;
    auto it = idom_.find(b);
    if (it == idom_.end() || it->second == b) return false;
    b = it->second;
  }
  return false;
}

std::vector<BasicBlock *>
DominatorTree::domChildren(BasicBlock *bb) const {
  std::vector<BasicBlock *> out;
  for (auto &kv : idom_) {
    if (kv.second == bb && kv.first != bb) out.push_back(kv.first);
  }
  return out;
}

// ---------------------------------------------------------------------------
// Dominance frontier
// ---------------------------------------------------------------------------
void DominanceFrontier::compute(IRFunction &f, const DominatorTree &dt) {
  df_.clear();
  for (auto &bbu : f.blocks()) {
    BasicBlock *b = bbu.get();
    auto preds = b->predecessors();
    if (preds.size() < 2) continue;
    BasicBlock *idomB = dt.immediateDominator(b);
    for (BasicBlock *p : preds) {
      BasicBlock *runner = p;
      while (runner && runner != idomB) {
        df_[runner].insert(b);
        BasicBlock *ridom = dt.immediateDominator(runner);
        if (!ridom || ridom == runner) break;
        runner = ridom;
      }
    }
  }
}

} // namespace myotis
