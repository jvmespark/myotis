#include "myotis/ir/Module.h"

namespace myotis {

IRFunction *IRModule::createFunction(std::string name, const Type *retTy,
                                     std::vector<const Type *> paramTypes,
                                     std::vector<std::string> paramNames,
                                     bool isExternal) {
  auto f = std::make_unique<IRFunction>(this, name, retTy,
                                        std::move(paramTypes),
                                        std::move(paramNames), isExternal);
  IRFunction *raw = f.get();
  funcByName_[name] = raw;
  funcs_.push_back(std::move(f));
  return raw;
}

IRFunction *IRModule::getFunction(const std::string &name) const {
  auto it = funcByName_.find(name);
  return it == funcByName_.end() ? nullptr : it->second;
}

ConstantInt *IRModule::getConstantInt(const Type *ty, std::int64_t v) {
  // Pack (bits,value) into a single 64-bit key. Bits in {1,8,16,32,64}.
  long long key = (static_cast<long long>(ty->bitWidth()) << 56) ^ v;
  auto it = constInts_.find(key);
  if (it != constInts_.end() && it->second->type() == ty &&
      it->second->value() == v)
    return it->second.get();

  auto c = std::unique_ptr<ConstantInt>(new ConstantInt(ty, v));
  ConstantInt *raw = c.get();
  constInts_[key] = std::move(c);
  return raw;
}

} // namespace myotis
