// myotis/ast/AST.h
#pragma once

#include "myotis/support/SourceLocation.h"

#include <memory>
#include <string>
#include <vector>

namespace myotis {

// ---------------------------------------------------------------------------
// Type expressions
// ---------------------------------------------------------------------------
enum class AstTypeKind { Void, I1, I8, I16, I32, I64 };

struct AstType {
  AstTypeKind kind;
  SourceLocation loc;

  static AstType make(AstTypeKind k, SourceLocation l = {}) { return {k, l}; }
  bool isInt() const { return kind != AstTypeKind::Void; }
  unsigned bitWidth() const {
    switch (kind) {
    case AstTypeKind::I1:  return 1;
    case AstTypeKind::I8:  return 8;
    case AstTypeKind::I16: return 16;
    case AstTypeKind::I32: return 32;
    case AstTypeKind::I64: return 64;
    case AstTypeKind::Void: return 0;
    }
    return 0;
  }
};

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------
enum class ExprKind {
  IntLit, BoolLit, VarRef, Binary, Unary, Call, Assign,
};

enum class BinOp {
  Add, Sub, Mul, SDiv, SRem,
  And, Or, Xor, Shl, AShr,
  Eq, Ne, Lt, Le, Gt, Ge,
  LogAnd, LogOr,
};

enum class UnOp { Neg, Not, LogNot };

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

struct Expr {
  ExprKind kind;
  SourceLocation loc;
  AstType type{AstTypeKind::I32};   // filled in by sema/irgen

  // IntLit / BoolLit
  long long intValue = 0;

  // VarRef / Call / Assign
  std::string name;

  // Binary
  BinOp binOp = BinOp::Add;
  // Unary
  UnOp unOp = UnOp::Neg;

  ExprPtr lhs;
  ExprPtr rhs;
  std::vector<ExprPtr> args; // Call

  Expr(ExprKind k, SourceLocation l) : kind(k), loc(l) {}
};

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------
enum class StmtKind {
  Block, Let, ExprStmt, If, While, Return, Break, Continue,
};

struct Stmt;
using StmtPtr = std::unique_ptr<Stmt>;

struct Stmt {
  StmtKind kind;
  SourceLocation loc;

  // Block
  std::vector<StmtPtr> stmts;

  // Let
  std::string name;
  bool isMutable = false;
  AstType declType{AstTypeKind::I32};
  ExprPtr init;

  // ExprStmt / Return / If condition / While condition
  ExprPtr expr;

  // If / While bodies
  StmtPtr thenBranch;
  StmtPtr elseBranch;
  StmtPtr body;

  Stmt(StmtKind k, SourceLocation l) : kind(k), loc(l) {}
};

// ---------------------------------------------------------------------------
// Function and Module
// ---------------------------------------------------------------------------
struct Param {
  std::string name;
  AstType type{AstTypeKind::I32};
  SourceLocation loc;
};

struct Function {
  std::string name;
  std::vector<Param> params;
  AstType returnType{AstTypeKind::I32};
  StmtPtr body;            // null for extern declarations
  bool isExtern = false;
  SourceLocation loc;
};

struct Module {
  std::string name;
  std::vector<std::unique_ptr<Function>> functions;
};

std::string prettyPrint(const Module &m);

const char *binOpName(BinOp op);
const char *unOpName(UnOp op);
const char *typeName(AstTypeKind k);

} // namespace myotis
