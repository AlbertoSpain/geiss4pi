#include "scene/Expression.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace geiss4pi {

namespace {

// Indices into the variable table built from ExprContext in eval(). Keep in
// sync with kVarNames and Expression::eval().
constexpr const char* kVarNames[] = {"time", "dt", "bass", "mid", "treb", "energy", "beat",
                                     "bpm", "base", "x", "y", "rad", "ang"};
constexpr int kVarCount = 13;

int variableIndex(const std::string& name) {
    if (name == "treble") return 4; // alias for treb (MilkDrop uses "treb")
    for (int i = 0; i < kVarCount; ++i) {
        if (name == kVarNames[i]) return i;
    }
    return -1;
}

// eval() runs on a fixed stack; the parser verifies at compile time that no
// expression can exceed it.
constexpr int kMaxStack = 32;

} // namespace

// Recursive-descent parser emitting postfix code straight into expr->code_.
// Grammar:  expr    := term (('+'|'-') term)*
//           term    := unary (('*'|'/'|'%') unary)*
//           unary   := '-' unary | primary
//           primary := number | ident | ident '(' expr (',' expr)* ')' | '(' expr ')'
struct ExprParser {
    const char* p;
    Expression* out;
    std::string error;

    void skipWs() {
        while (*p && std::isspace(static_cast<unsigned char>(*p))) ++p;
    }

    bool fail(const std::string& msg) {
        if (error.empty()) error = msg;
        return false;
    }

    void emit(Expression::Op op, float value = 0.f) { out->code_.push_back({op, value}); }

    bool parseExpr() {
        if (!parseTerm()) return false;
        for (skipWs(); *p == '+' || *p == '-'; skipWs()) {
            char op = *p++;
            if (!parseTerm()) return false;
            emit(op == '+' ? Expression::Op::Add : Expression::Op::Sub);
        }
        return true;
    }

    bool parseTerm() {
        if (!parseUnary()) return false;
        for (skipWs(); *p == '*' || *p == '/' || *p == '%'; skipWs()) {
            char op = *p++;
            if (!parseUnary()) return false;
            emit(op == '*' ? Expression::Op::Mul
                           : (op == '/' ? Expression::Op::Div : Expression::Op::Mod));
        }
        return true;
    }

    bool parseUnary() {
        skipWs();
        if (*p == '-') {
            ++p;
            if (!parseUnary()) return false;
            emit(Expression::Op::Neg);
            return true;
        }
        return parsePrimary();
    }

    bool parsePrimary() {
        skipWs();
        if (*p == '(') {
            ++p;
            if (!parseExpr()) return false;
            skipWs();
            if (*p != ')') return fail("expected ')'");
            ++p;
            return true;
        }
        if (std::isdigit(static_cast<unsigned char>(*p)) || *p == '.') {
            char* end = nullptr;
            float v = std::strtof(p, &end);
            if (end == p) return fail("bad number");
            p = end;
            emit(Expression::Op::PushConst, v);
            return true;
        }
        if (std::isalpha(static_cast<unsigned char>(*p)) || *p == '_') {
            const char* start = p;
            while (std::isalnum(static_cast<unsigned char>(*p)) || *p == '_') ++p;
            std::string name(start, p);
            skipWs();
            if (*p == '(') return parseCall(name);

            if (name == "pi") {
                emit(Expression::Op::PushConst, 3.14159265358979f);
                return true;
            }
            if (name == "tau") {
                emit(Expression::Op::PushConst, 6.28318530717959f);
                return true;
            }
            int var = variableIndex(name);
            if (var < 0) return fail("unknown variable '" + name + "'");
            emit(Expression::Op::PushVar, static_cast<float>(var));
            return true;
        }
        if (*p == '\0') return fail("unexpected end of expression");
        return fail(std::string("unexpected character '") + *p + "'");
    }

    bool parseCall(const std::string& name) {
        struct Fn {
            const char* name;
            Expression::Op op;
            int arity;
        };
        static const Fn kFns[] = {
            {"sin", Expression::Op::Sin, 1},     {"cos", Expression::Op::Cos, 1},
            {"tan", Expression::Op::Tan, 1},     {"abs", Expression::Op::Abs, 1},
            {"sqrt", Expression::Op::Sqrt, 1},   {"exp", Expression::Op::Exp, 1},
            {"log", Expression::Op::Log, 1},     {"floor", Expression::Op::Floor, 1},
            {"fract", Expression::Op::Fract, 1}, {"sign", Expression::Op::Sign, 1},
            {"pow", Expression::Op::Pow, 2},     {"min", Expression::Op::Min, 2},
            {"max", Expression::Op::Max, 2},     {"atan2", Expression::Op::Atan2, 2},
            {"clamp", Expression::Op::Clamp, 3}, {"lerp", Expression::Op::Lerp, 3},
        };
        const Fn* fn = nullptr;
        for (const auto& f : kFns) {
            if (name == f.name) {
                fn = &f;
                break;
            }
        }
        if (!fn) return fail("unknown function '" + name + "'");

        ++p; // consume '('
        for (int arg = 0; arg < fn->arity; ++arg) {
            if (arg > 0) {
                skipWs();
                if (*p != ',') return fail(name + "() takes " + std::to_string(fn->arity) + " arguments");
                ++p;
            }
            if (!parseExpr()) return false;
        }
        skipWs();
        if (*p != ')') return fail(name + "() takes " + std::to_string(fn->arity) + " arguments");
        ++p;
        emit(fn->op);
        return true;
    }
};

std::shared_ptr<const Expression> Expression::compile(const std::string& src, std::string* error) {
    auto expr = std::make_shared<Expression>();
    ExprParser parser{src.c_str(), expr.get(), {}};

    bool ok = parser.parseExpr();
    if (ok) {
        parser.skipWs();
        if (*parser.p != '\0') {
            ok = parser.fail(std::string("unexpected trailing '") + *parser.p + "'");
        }
    }

    // Verify the program fits eval()'s fixed stack (each Push* is +1, binary
    // ops -1, ternary ops -2).
    if (ok) {
        int depth = 0, maxDepth = 0;
        for (const auto& in : expr->code_) {
            switch (in.op) {
                case Op::PushConst:
                case Op::PushVar: ++depth; break;
                case Op::Neg:
                case Op::Sin: case Op::Cos: case Op::Tan:
                case Op::Abs: case Op::Sqrt: case Op::Exp: case Op::Log:
                case Op::Floor: case Op::Fract: case Op::Sign: break;
                case Op::Clamp:
                case Op::Lerp: depth -= 2; break;
                default: --depth; break; // binary ops
            }
            maxDepth = std::max(maxDepth, depth);
        }
        if (maxDepth > kMaxStack) ok = parser.fail("expression too deep");
    }

    if (!ok) {
        if (error) *error = parser.error;
        return nullptr;
    }
    return expr;
}

float Expression::eval(const ExprContext& ctx) const {
    const float vars[kVarCount] = {ctx.time, ctx.dt,   ctx.bass, ctx.mid, ctx.treb, ctx.energy,
                                   ctx.beat, ctx.bpm,  ctx.base, ctx.x,   ctx.y,    ctx.rad,
                                   ctx.ang};
    float stack[kMaxStack];
    int sp = 0;

    for (const auto& in : code_) {
        switch (in.op) {
            case Op::PushConst: stack[sp++] = in.value; break;
            case Op::PushVar: stack[sp++] = vars[static_cast<int>(in.value)]; break;
            case Op::Add: --sp; stack[sp - 1] += stack[sp]; break;
            case Op::Sub: --sp; stack[sp - 1] -= stack[sp]; break;
            case Op::Mul: --sp; stack[sp - 1] *= stack[sp]; break;
            case Op::Div:
                --sp;
                stack[sp - 1] = stack[sp] == 0.f ? 0.f : stack[sp - 1] / stack[sp];
                break;
            case Op::Mod:
                --sp;
                stack[sp - 1] = stack[sp] == 0.f ? 0.f : std::fmod(stack[sp - 1], stack[sp]);
                break;
            case Op::Neg: stack[sp - 1] = -stack[sp - 1]; break;
            case Op::Sin: stack[sp - 1] = std::sin(stack[sp - 1]); break;
            case Op::Cos: stack[sp - 1] = std::cos(stack[sp - 1]); break;
            case Op::Tan: stack[sp - 1] = std::tan(stack[sp - 1]); break;
            case Op::Abs: stack[sp - 1] = std::fabs(stack[sp - 1]); break;
            case Op::Sqrt: stack[sp - 1] = std::sqrt(std::max(stack[sp - 1], 0.f)); break;
            case Op::Exp: stack[sp - 1] = std::exp(stack[sp - 1]); break;
            case Op::Log: stack[sp - 1] = stack[sp - 1] <= 0.f ? 0.f : std::log(stack[sp - 1]); break;
            case Op::Floor: stack[sp - 1] = std::floor(stack[sp - 1]); break;
            case Op::Fract: stack[sp - 1] = stack[sp - 1] - std::floor(stack[sp - 1]); break;
            case Op::Sign:
                stack[sp - 1] = stack[sp - 1] > 0.f ? 1.f : (stack[sp - 1] < 0.f ? -1.f : 0.f);
                break;
            case Op::Pow: --sp; stack[sp - 1] = std::pow(stack[sp - 1], stack[sp]); break;
            case Op::Min: --sp; stack[sp - 1] = std::min(stack[sp - 1], stack[sp]); break;
            case Op::Max: --sp; stack[sp - 1] = std::max(stack[sp - 1], stack[sp]); break;
            case Op::Atan2: --sp; stack[sp - 1] = std::atan2(stack[sp - 1], stack[sp]); break;
            case Op::Clamp:
                sp -= 2;
                stack[sp - 1] = std::min(std::max(stack[sp - 1], stack[sp]), stack[sp + 1]);
                break;
            case Op::Lerp:
                sp -= 2;
                stack[sp - 1] += (stack[sp] - stack[sp - 1]) * stack[sp + 1];
                break;
        }
    }

    float v = sp > 0 ? stack[0] : ctx.base;
    return std::isfinite(v) ? v : ctx.base;
}

} // namespace geiss4pi
