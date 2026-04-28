// myotis/ir/Module.h
#pragma once

#include "myotis/ir/Function.h"
#include "myotis/ir/Value.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace myotis {

// IRModule owns all functions and constants in a translation unit.
class IRModule {
public:
  explicit IRModule(std::string name) : name_(std::move(name)) {}

  const std::string &name() const { return name_; }

  // Functions
  IRFunction *createFunction(std::string name, const Type *retTy,
                             std::vector<const Type *> paramTypes,
                             std::vector<std::string> paramNames,
                             bool isExternal);

  IRFunction *getFunction(const std::string &name) const;

  const std::vector<std::unique_ptr<IRFunction>> &functions() const {
    return funcs_;
  }
  std::vector<std::unique_ptr<IRFunction>> &functions() { return funcs_; }

  // Constants — uniqued by (type bits, value).
  ConstantInt *getConstantInt(const Type *ty, std::int64_t v);

private:
  std::string name_;
  std::vector<std::unique_ptr<IRFunction>> funcs_;
  std::unordered_map<std::string, IRFunction *> funcByName_;

  // Cache of (bits<<64-ish, value) -> constant. Keyed via composite key.
  std::unordered_map<long long, std::unique_ptr<ConstantInt>> constInts_;
};

} // namespace myotis
