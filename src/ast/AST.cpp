#include "myotis/ast/AST.h"

#include <sstream>

namespace myotis {

const char *binOpName(BinOp op) {
  switch (op) {
  case BinOp::Add:    return "+";
  case BinOp::Sub:    return "-";
  case BinOp::Mul:    return "*";
  case BinOp::SDiv:   return "/";
  case BinOp::SRem:   return "%";
  case BinOp::And:    return "&";
  case BinOp::Or:     return "|";
  case BinOp::Xor:    return "^";
  case BinOp::Shl:    return "<<";
  case BinOp::AShr:   return ">>";
  case BinOp::Eq:     return "==";
  case BinOp::Ne:     return "!=";
  case BinOp::Lt:     return "<";
  case BinOp::Le:     return "<=";
  case BinOp::Gt:     return ">";
  case BinOp::Ge:     return ">=";
  case BinOp::LogAnd: return "&&";
  case BinOp::LogOr:  return "||";
  }
  return "?";
}

const char *unOpName(UnOp op) {
  switch (op) {
  case UnOp::Neg:    return "-";
  case UnOp::Not:    return "~";
  case UnOp::LogNot: return "!";
  }
  return "?";
}

const char *typeName(AstTypeKind k) {
  switch (k) {
  case AstTypeKind::Void: return "void";
  case AstTypeKind::I1:   return "i1";
  case AstTypeKind::I8:   return "i8";
  case AstTypeKind::I16:  return "i16";
  case AstTypeKind::I32:  return "i32";
  case AstTypeKind::I64:  return "i64";
  }
  return "?";
}

namespace {

class Printer {
public:
  std::string take() { return os_.str(); }

  void indent() { for (int i = 0; i < depth_; ++i) os_ << "  "; }

  void printExpr(const Expr &e) {
    switch (e.kind) {
    case ExprKind::IntLit:
      os_ << e.intValue;
      break;
    case ExprKind::BoolLit:
      os_ << (e.intValue ? "true" : "false");
      break;
    case ExprKind::VarRef:
      os_ << e.name;
      break;
    case ExprKind::Binary:
      os_ << '(';
      printExpr(*e.lhs);
      os_ << ' ' << binOpName(e.binOp) << ' ';
      printExpr(*e.rhs);
      os_ << ')';
      break;
    case ExprKind::Unary:
      os_ << '(' << unOpName(e.unOp);
      printExpr(*e.lhs);
      os_ << ')';
      break;
    case ExprKind::Call:
      os_ << e.name << '(';
      for (std::size_t i = 0; i < e.args.size(); ++i) {
        if (i) os_ << ", ";
        printExpr(*e.args[i]);
      }
      os_ << ')';
      break;
    case ExprKind::Assign:
      os_ << '(' << e.name << " = ";
      printExpr(*e.lhs);
      os_ << ')';
      break;
    }
  }

  void printStmt(const Stmt &s) {
    switch (s.kind) {
    case StmtKind::Block:
      indent(); os_ << "{\n";
      ++depth_;
      for (auto &c : s.stmts) printStmt(*c);
      --depth_;
      indent(); os_ << "}\n";
      break;
    case StmtKind::Let:
      indent();
      os_ << "let " << (s.isMutable ? "mut " : "") << s.name
          << ": " << typeName(s.declType.kind);
      if (s.init) {
        os_ << " = ";
        printExpr(*s.init);
      }
      os_ << ";\n";
      break;
    case StmtKind::ExprStmt:
      indent(); printExpr(*s.expr); os_ << ";\n";
      break;
    case StmtKind::If:
      indent(); os_ << "if "; printExpr(*s.expr); os_ << "\n";
      printStmt(*s.thenBranch);
      if (s.elseBranch) { indent(); os_ << "else\n"; printStmt(*s.elseBranch); }
      break;
    case StmtKind::While:
      indent(); os_ << "while "; printExpr(*s.expr); os_ << "\n";
      printStmt(*s.body);
      break;
    case StmtKind::Return:
      indent(); os_ << "return";
      if (s.expr) { os_ << ' '; printExpr(*s.expr); }
      os_ << ";\n";
      break;
    case StmtKind::Break:
      indent(); os_ << "break;\n";
      break;
    case StmtKind::Continue:
      indent(); os_ << "continue;\n";
      break;
    }
  }

  void printFunction(const Function &f) {
    if (f.isExtern) os_ << "extern ";
    os_ << "fn " << f.name << '(';
    for (std::size_t i = 0; i < f.params.size(); ++i) {
      if (i) os_ << ", ";
      os_ << f.params[i].name << ": " << typeName(f.params[i].type.kind);
    }
    os_ << ") -> " << typeName(f.returnType.kind);
    if (f.body) { os_ << "\n"; printStmt(*f.body); } else { os_ << ";\n"; }
  }

private:
  std::ostringstream os_;
  int depth_ = 0;
};

} // namespace

std::string prettyPrint(const Module &m) {
  Printer p;
  for (auto &f : m.functions) p.printFunction(*f);
  return p.take();
}

} // namespace myotis
