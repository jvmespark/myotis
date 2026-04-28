// myotis/opt/PassManager.h
#pragma once

#include "myotis/ir/Module.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace myotis {

class FunctionPass {
public:
  virtual ~FunctionPass() = default;
  virtual std::string name() const = 0;
  // Returns true if the function was modified.
  virtual bool run(IRFunction &f) = 0;
};

class PassManager {
public:
  void addPass(std::unique_ptr<FunctionPass> p) {
    passes_.push_back(std::move(p));
  }

  // Run all registered passes in order on every function in the module.
  // Returns true if any pass modified the IR.
  bool run(IRModule &m, bool verbose = false);

  // Build a default O2 pipeline:
  //   mem2reg -> simplifycfg -> constfold -> dce
  //   gvn -> licm -> loop-unroll -> vectorize
  //   constfold -> dce -> simplifycfg
  static PassManager defaultPipeline(int optLevel,
                                     bool enableUnroll,
                                     bool enableVectorize);

private:
  std::vector<std::unique_ptr<FunctionPass>> passes_;
};

// Pass constructors.
std::unique_ptr<FunctionPass> createMem2RegPass();
std::unique_ptr<FunctionPass> createConstFoldPass();
std::unique_ptr<FunctionPass> createDCEPass();
std::unique_ptr<FunctionPass> createSimplifyCFGPass();
std::unique_ptr<FunctionPass> createGVNPass();
std::unique_ptr<FunctionPass> createLICMPass();
std::unique_ptr<FunctionPass> createLoopUnrollPass(unsigned threshold = 32);
std::unique_ptr<FunctionPass> createVectorizePass();

} // namespace myotis
