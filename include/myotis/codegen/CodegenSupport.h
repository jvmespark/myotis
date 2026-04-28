// myotis/codegen/CodegenSupport.h
//
// Shared codegen scaffolding used by the x86 and ARM backends:
//
//   - Linearization — pick a block order and assign each Instruction an
//     index in the resulting linear IR stream.
//   - Liveness intervals — for each SSA value, compute [firstDef, lastUse]
//     over the linearized stream.
//   - Linear-scan register allocator — assign each value to either a
//     physical register from a target-supplied set, or to a spill slot.
//   - List scheduler — within each basic block, reorder independent
//     instructions to improve register pressure / latency.
//
// PTX uses none of this (it has unbounded virtual registers), so this
// header is shared by the x86 and ARM backends only.
#pragma once

#include "myotis/ir/Function.h"
#include "myotis/ir/Module.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace myotis {

// ---------------------------------------------------------------------------
// Linearized order
// ---------------------------------------------------------------------------
struct LinearOrder {
  // Reverse-postorder block sequence.
  std::vector<BasicBlock *> blocks;
  // Per-instruction linear index.
  std::unordered_map<const Value *, unsigned> index;
  // Total count = number of instructions across all blocks.
  unsigned total = 0;
};

LinearOrder linearize(IRFunction &f);

// ---------------------------------------------------------------------------
// Liveness intervals
// ---------------------------------------------------------------------------
struct Interval {
  Value *value;
  unsigned begin; // first def (linear index)
  unsigned end;   // last use (linear index)
};

std::vector<Interval> computeLiveness(IRFunction &f, const LinearOrder &lo);

// ---------------------------------------------------------------------------
// Register allocator (linear scan)
// ---------------------------------------------------------------------------
struct Allocation {
  // Either a physical register name (e.g. "rax", "x4") or empty if spilled.
  std::string reg;
  // -1 if not spilled. Otherwise an index into a per-function spill area.
  int spillSlot = -1;
};

class LinearScanAllocator {
public:
  // The target supplies a set of allocatable physical-register names.
  explicit LinearScanAllocator(std::vector<std::string> physRegs)
      : physRegs_(std::move(physRegs)) {}

  std::unordered_map<Value *, Allocation>
  allocate(IRFunction &f, const LinearOrder &lo,
           std::vector<Interval> intervals);

  unsigned numSpillSlots() const { return numSpillSlots_; }

private:
  std::vector<std::string> physRegs_;
  unsigned numSpillSlots_ = 0;
};

// ---------------------------------------------------------------------------
// List scheduler
// ---------------------------------------------------------------------------
//
// Reorders instructions within each basic block. Computes a dependency
// graph (data deps + memory ordering) and iteratively picks a ready node
// with the lowest "register pressure" heuristic to issue.
//
struct LatencyModel {
  unsigned (*latencyFor)(Opcode op) = nullptr;
};

void listSchedule(IRFunction &f, const LatencyModel &model);

} // namespace myotis
