#include "myotis/ir/Type.h"

#include <array>
#include <cassert>
#include <memory>
#include <mutex>
#include <vector>

namespace myotis {

namespace {
const Type voidTy(TypeKind::Void, 0);
const Type i1Ty (TypeKind::Int,    1);
const Type i8Ty (TypeKind::Int,    8);
const Type i16Ty(TypeKind::Int,   16);
const Type i32Ty(TypeKind::Int,   32);
const Type i64Ty(TypeKind::Int,   64);
const Type ptrTy(TypeKind::Pointer, 64);
} // namespace

const Type *Type::getVoidTy()  { return &voidTy; }
const Type *Type::getInt1Ty()  { return &i1Ty; }
const Type *Type::getInt8Ty()  { return &i8Ty; }
const Type *Type::getInt16Ty() { return &i16Ty; }
const Type *Type::getInt32Ty() { return &i32Ty; }
const Type *Type::getInt64Ty() { return &i64Ty; }
const Type *Type::getPtrTy()   { return &ptrTy; }

const Type *Type::getIntTy(unsigned bits) {
  switch (bits) {
  case 1:  return &i1Ty;
  case 8:  return &i8Ty;
  case 16: return &i16Ty;
  case 32: return &i32Ty;
  case 64: return &i64Ty;
  }
  assert(false && "unsupported integer width");
  return &i32Ty;
}

const Type *Type::getVectorTy(unsigned bits, unsigned lanes) {
  // Cache vector types in a small static table keyed on (bits, lanes).
  // only ever need a handful of combinations (i8/i16/i32/i64 x 4/8/16).
  static std::vector<std::unique_ptr<Type>> cache;
  static std::mutex mu;
  std::lock_guard<std::mutex> g(mu);
  for (auto &t : cache)
    if (t->bitWidth() == bits && t->lanes() == lanes) return t.get();
  cache.push_back(std::make_unique<Type>(TypeKind::Vector, bits, lanes));
  return cache.back().get();
}

std::string Type::str() const {
  switch (kind_) {
  case TypeKind::Void:    return "void";
  case TypeKind::Pointer: return "ptr";
  case TypeKind::Int:     return "i" + std::to_string(bits_);
  case TypeKind::Vector:
    return "<" + std::to_string(lanes_) + " x i" +
           std::to_string(bits_) + ">";
  }
  return "?";
}

} // namespace myotis
