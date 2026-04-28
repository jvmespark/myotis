// myotis/ir/Type.h
#pragma once

#include <string>

namespace myotis {

enum class TypeKind { Void, Int, Pointer, Vector };

class Type {
public:
  // Singleton-style accessors. The IR module owns nothing here; types are
  // value-equal up to (kind, bitWidth, lanes) tuples.
  static const Type *getVoidTy();
  static const Type *getInt1Ty();
  static const Type *getInt8Ty();
  static const Type *getInt16Ty();
  static const Type *getInt32Ty();
  static const Type *getInt64Ty();
  static const Type *getIntTy(unsigned bits);
  static const Type *getPtrTy();
  // Fixed-width vector of `lanes` x i`bits` ints. Lanes must be one of
  // 4, 8, 16 (matches AVX-512 register widths at i32/i64/i16).
  static const Type *getVectorTy(unsigned bits, unsigned lanes);

  TypeKind kind() const { return kind_; }
  unsigned bitWidth() const { return bits_; }
  unsigned lanes() const { return lanes_; }
  bool isVoid() const { return kind_ == TypeKind::Void; }
  bool isInt() const { return kind_ == TypeKind::Int; }
  bool isPtr() const { return kind_ == TypeKind::Pointer; }
  bool isVector() const { return kind_ == TypeKind::Vector; }
  bool isInt(unsigned w) const { return isInt() && bits_ == w; }

  std::string str() const;

  Type(TypeKind k, unsigned bits, unsigned lanes = 1)
      : kind_(k), bits_(bits), lanes_(lanes) {}

private:
  TypeKind kind_;
  unsigned bits_;
  unsigned lanes_;
};

} // namespace myotis
