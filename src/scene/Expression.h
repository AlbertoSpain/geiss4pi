#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace geiss4pi {

// Variables visible to per-frame preset equations (docs/presets.md#per-frame).
struct ExprContext {
    float time = 0.f;   // seconds since start, scaled by Motion Speed
    float dt = 0.f;     // frame delta in seconds
    float bass = 0.f;   // 0..~1 band levels from the analyzer
    float mid = 0.f;
    float treb = 0.f;
    float energy = 0.f;
    float beat = 0.f;   // beat impulse: 1 on beat, exponential decay after
    float bpm = 0.f;
    float base = 0.f;   // the preset's static value for the equated parameter

    // Per-vertex warp equations only (docs/presets.md#per-vertex); always 0
    // in per-frame equations.
    float x = 0.f;      // vertex position, 0..1 across the screen
    float y = 0.f;
    float rad = 0.f;    // distance from screen center: 0 center, 1 corners
    float ang = 0.f;    // angle around the center, -pi..pi
};

// One preset equation (e.g. "base + 0.01 * sin(time * 0.1)"), MilkDrop-style.
// Compiled once at preset load into a postfix program; eval() runs it with a
// fixed stack -- no parsing and no allocations on the render path.
class Expression {
public:
    // Returns nullptr on a syntax/arity error (and the reason via `error`).
    static std::shared_ptr<const Expression> compile(const std::string& src,
                                                     std::string* error = nullptr);

    // Guarded against div-by-zero / log(<=0) / sqrt(<0); a non-finite result
    // falls back to ctx.base so a bad equation can never corrupt the feedback
    // FBO with NaNs.
    float eval(const ExprContext& ctx) const;

private:
    enum class Op : uint8_t {
        PushConst, PushVar,
        Add, Sub, Mul, Div, Mod, Neg,
        Sin, Cos, Tan, Abs, Sqrt, Exp, Log, Floor, Fract, Sign,
        Pow, Min, Max, Atan2,
        Clamp, Lerp,
    };
    struct Instr {
        Op op;
        float value; // PushConst: the constant; PushVar: the variable index
    };
    std::vector<Instr> code_;

    friend struct ExprParser;
};

} // namespace geiss4pi
