#include "myotis/parser/Parser.h"

namespace myotis {

namespace {
// Binary operator precedence table for Pratt-style climbing.
// Higher precedence binds tighter.
struct BinInfo { BinOp op; int prec; };

bool tokenToBinOp(TokenKind k, BinInfo &out) {
  switch (k) {
  case TokenKind::PipePipe:    out = {BinOp::LogOr,  1}; return true;
  case TokenKind::AmpAmp:      out = {BinOp::LogAnd, 2}; return true;
  case TokenKind::Pipe:        out = {BinOp::Or,     3}; return true;
  case TokenKind::Caret:       out = {BinOp::Xor,    4}; return true;
  case TokenKind::Amp:         out = {BinOp::And,    5}; return true;
  case TokenKind::EqEq:        out = {BinOp::Eq,     6}; return true;
  case TokenKind::BangEq:      out = {BinOp::Ne,     6}; return true;
  case TokenKind::Lt:          out = {BinOp::Lt,     7}; return true;
  case TokenKind::LtEq:        out = {BinOp::Le,     7}; return true;
  case TokenKind::Gt:          out = {BinOp::Gt,     7}; return true;
  case TokenKind::GtEq:        out = {BinOp::Ge,     7}; return true;
  case TokenKind::ShiftLeft:   out = {BinOp::Shl,    8}; return true;
  case TokenKind::ShiftRight:  out = {BinOp::AShr,   8}; return true;
  case TokenKind::Plus:        out = {BinOp::Add,    9}; return true;
  case TokenKind::Minus:       out = {BinOp::Sub,    9}; return true;
  case TokenKind::Star:        out = {BinOp::Mul,   10}; return true;
  case TokenKind::Slash:       out = {BinOp::SDiv,  10}; return true;
  case TokenKind::Percent:     out = {BinOp::SRem,  10}; return true;
  default: return false;
  }
}
} // namespace

Parser::Parser(std::vector<Token> tokens, DiagnosticEngine &diags)
    : tokens_(std::move(tokens)), diags_(diags) {}

bool Parser::expect(TokenKind k, const char *what) {
  if (check(k)) { ++pos_; return true; }
  diags_.error(peek().loc,
               std::string("expected ") + what + " but got '" +
                   tokenKindName(peek().kind) + "'");
  return false;
}

void Parser::synchronize() {
  if (!check(TokenKind::EndOfFile)) ++pos_;
  while (!check(TokenKind::EndOfFile)) {
    switch (peek().kind) {
    case TokenKind::KwFn:
    case TokenKind::KwExtern:
    case TokenKind::KwLet:
    case TokenKind::KwReturn:
    case TokenKind::KwIf:
    case TokenKind::KwWhile:
      return;
    default:
      ++pos_;
    }
  }
}

AstType Parser::parseType() {
  SourceLocation loc = peek().loc;
  AstTypeKind k;
  switch (peek().kind) {
  case TokenKind::KwI1:   k = AstTypeKind::I1;   break;
  case TokenKind::KwI8:   k = AstTypeKind::I8;   break;
  case TokenKind::KwI16:  k = AstTypeKind::I16;  break;
  case TokenKind::KwI32:  k = AstTypeKind::I32;  break;
  case TokenKind::KwI64:  k = AstTypeKind::I64;  break;
  case TokenKind::KwVoid: k = AstTypeKind::Void; break;
  default:
    diags_.error(loc, std::string("expected type, got '") +
                          tokenKindName(peek().kind) + "'");
    return AstType::make(AstTypeKind::I32, loc);
  }
  ++pos_;
  return AstType::make(k, loc);
}

std::unique_ptr<Module> Parser::parseModule(const std::string &moduleName) {
  auto mod = std::make_unique<Module>();
  mod->name = moduleName;
  while (!check(TokenKind::EndOfFile)) {
    auto fn = parseFunction();
    if (fn) mod->functions.push_back(std::move(fn));
    else synchronize();
  }
  return mod;
}

std::unique_ptr<Function> Parser::parseFunction() {
  auto fn = std::make_unique<Function>();
  fn->loc = peek().loc;
  if (match(TokenKind::KwExtern)) fn->isExtern = true;
  if (!expect(TokenKind::KwFn, "'fn'")) return nullptr;
  if (!check(TokenKind::Identifier)) {
    diags_.error(peek().loc, "expected function name");
    return nullptr;
  }
  fn->name = consume().text;
  if (!expect(TokenKind::LParen, "'('")) return nullptr;
  if (!check(TokenKind::RParen)) {
    do {
      Param p;
      p.loc = peek().loc;
      if (!check(TokenKind::Identifier)) {
        diags_.error(peek().loc, "expected parameter name");
        return nullptr;
      }
      p.name = consume().text;
      if (!expect(TokenKind::Colon, "':'")) return nullptr;
      p.type = parseType();
      fn->params.push_back(std::move(p));
    } while (match(TokenKind::Comma));
  }
  if (!expect(TokenKind::RParen, "')'")) return nullptr;
  if (!expect(TokenKind::Arrow, "'->'")) return nullptr;
  fn->returnType = parseType();

  if (fn->isExtern) {
    if (!expect(TokenKind::Semicolon, "';'")) return nullptr;
  } else {
    fn->body = parseBlock();
    if (!fn->body) return nullptr;
  }
  return fn;
}

StmtPtr Parser::parseBlock() {
  SourceLocation loc = peek().loc;
  if (!expect(TokenKind::LBrace, "'{'")) return nullptr;
  auto block = std::make_unique<Stmt>(StmtKind::Block, loc);
  while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
    auto s = parseStmt();
    if (s) block->stmts.push_back(std::move(s));
    else synchronize();
  }
  if (!expect(TokenKind::RBrace, "'}'")) return nullptr;
  return block;
}

StmtPtr Parser::parseStmt() {
  switch (peek().kind) {
  case TokenKind::LBrace:    return parseBlock();
  case TokenKind::KwLet:     return parseLet();
  case TokenKind::KwIf:      return parseIf();
  case TokenKind::KwWhile:   return parseWhile();
  case TokenKind::KwReturn:  return parseReturn();
  case TokenKind::KwBreak: {
    auto s = std::make_unique<Stmt>(StmtKind::Break, consume().loc);
    expect(TokenKind::Semicolon, "';'");
    return s;
  }
  case TokenKind::KwContinue: {
    auto s = std::make_unique<Stmt>(StmtKind::Continue, consume().loc);
    expect(TokenKind::Semicolon, "';'");
    return s;
  }
  default: return parseExprStmt();
  }
}

StmtPtr Parser::parseLet() {
  SourceLocation loc = consume().loc; // 'let'
  auto s = std::make_unique<Stmt>(StmtKind::Let, loc);
  if (match(TokenKind::KwMut)) s->isMutable = true;
  if (!check(TokenKind::Identifier)) {
    diags_.error(peek().loc, "expected variable name");
    return nullptr;
  }
  s->name = consume().text;
  if (match(TokenKind::Colon)) s->declType = parseType();
  else s->declType = AstType::make(AstTypeKind::I32, s->loc);
  if (match(TokenKind::Assign)) {
    s->init = parseExpr();
    if (!s->init) return nullptr;
  }
  if (!expect(TokenKind::Semicolon, "';'")) return nullptr;
  return s;
}

StmtPtr Parser::parseIf() {
  SourceLocation loc = consume().loc; // 'if'
  auto s = std::make_unique<Stmt>(StmtKind::If, loc);
  s->expr = parseExpr();
  if (!s->expr) return nullptr;
  s->thenBranch = parseBlock();
  if (!s->thenBranch) return nullptr;
  if (match(TokenKind::KwElse)) {
    if (check(TokenKind::KwIf)) s->elseBranch = parseIf();
    else                        s->elseBranch = parseBlock();
    if (!s->elseBranch) return nullptr;
  }
  return s;
}

StmtPtr Parser::parseWhile() {
  SourceLocation loc = consume().loc; // 'while'
  auto s = std::make_unique<Stmt>(StmtKind::While, loc);
  s->expr = parseExpr();
  if (!s->expr) return nullptr;
  s->body = parseBlock();
  if (!s->body) return nullptr;
  return s;
}

StmtPtr Parser::parseReturn() {
  SourceLocation loc = consume().loc; // 'return'
  auto s = std::make_unique<Stmt>(StmtKind::Return, loc);
  if (!check(TokenKind::Semicolon)) {
    s->expr = parseExpr();
    if (!s->expr) return nullptr;
  }
  if (!expect(TokenKind::Semicolon, "';'")) return nullptr;
  return s;
}

StmtPtr Parser::parseExprStmt() {
  SourceLocation loc = peek().loc;
  auto s = std::make_unique<Stmt>(StmtKind::ExprStmt, loc);
  s->expr = parseExpr();
  if (!s->expr) return nullptr;
  if (!expect(TokenKind::Semicolon, "';'")) return nullptr;
  return s;
}

ExprPtr Parser::parseExpr() { return parseAssignment(); }

ExprPtr Parser::parseAssignment() {
  // We only allow simple `IDENT = expr` assignments (no chained l-values).
  if (check(TokenKind::Identifier) && peek(1).kind == TokenKind::Assign) {
    SourceLocation loc = peek().loc;
    std::string name = consume().text;
    consume(); // '='
    auto rhs = parseAssignment();
    if (!rhs) return nullptr;
    auto e = std::make_unique<Expr>(ExprKind::Assign, loc);
    e->name = std::move(name);
    e->lhs = std::move(rhs);
    return e;
  }
  return parseBinary(1);
}

ExprPtr Parser::parseBinary(int minPrec) {
  auto lhs = parseUnary();
  if (!lhs) return nullptr;
  for (;;) {
    BinInfo info;
    if (!tokenToBinOp(peek().kind, info)) break;
    if (info.prec < minPrec) break;
    SourceLocation loc = consume().loc;
    auto rhs = parseBinary(info.prec + 1);
    if (!rhs) return nullptr;
    auto bin = std::make_unique<Expr>(ExprKind::Binary, loc);
    bin->binOp = info.op;
    bin->lhs = std::move(lhs);
    bin->rhs = std::move(rhs);
    lhs = std::move(bin);
  }
  return lhs;
}

ExprPtr Parser::parseUnary() {
  if (check(TokenKind::Minus) || check(TokenKind::Bang) ||
      check(TokenKind::Caret)) {
    SourceLocation loc = peek().loc;
    UnOp op = (peek().kind == TokenKind::Minus) ? UnOp::Neg
            : (peek().kind == TokenKind::Bang)  ? UnOp::LogNot
                                                : UnOp::Not;
    consume();
    auto operand = parseUnary();
    if (!operand) return nullptr;
    auto e = std::make_unique<Expr>(ExprKind::Unary, loc);
    e->unOp = op;
    e->lhs = std::move(operand);
    return e;
  }
  return parseCallOrPrimary();
}

ExprPtr Parser::parseCallOrPrimary() {
  if (check(TokenKind::Identifier) && peek(1).kind == TokenKind::LParen) {
    SourceLocation loc = peek().loc;
    std::string name = consume().text;
    consume(); // '('
    auto e = std::make_unique<Expr>(ExprKind::Call, loc);
    e->name = std::move(name);
    if (!check(TokenKind::RParen)) {
      do {
        auto a = parseExpr();
        if (!a) return nullptr;
        e->args.push_back(std::move(a));
      } while (match(TokenKind::Comma));
    }
    if (!expect(TokenKind::RParen, "')'")) return nullptr;
    return e;
  }
  return parsePrimary();
}

ExprPtr Parser::parsePrimary() {
  SourceLocation loc = peek().loc;
  switch (peek().kind) {
  case TokenKind::IntLiteral: {
    auto e = std::make_unique<Expr>(ExprKind::IntLit, loc);
    e->intValue = consume().intValue;
    return e;
  }
  case TokenKind::KwTrue:
  case TokenKind::KwFalse: {
    auto e = std::make_unique<Expr>(ExprKind::BoolLit, loc);
    e->intValue = (consume().kind == TokenKind::KwTrue) ? 1 : 0;
    e->type = AstType::make(AstTypeKind::I1, loc);
    return e;
  }
  case TokenKind::Identifier: {
    auto e = std::make_unique<Expr>(ExprKind::VarRef, loc);
    e->name = consume().text;
    return e;
  }
  case TokenKind::LParen: {
    consume();
    auto e = parseExpr();
    if (!e) return nullptr;
    if (!expect(TokenKind::RParen, "')'")) return nullptr;
    return e;
  }
  default:
    diags_.error(loc, std::string("expected expression, got '") +
                          tokenKindName(peek().kind) + "'");
    return nullptr;
  }
}

} // namespace myotis
