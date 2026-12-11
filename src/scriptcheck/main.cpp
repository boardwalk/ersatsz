// Checks that number arithmetic in a Luau script gives the same bits on every
// machine. The script below does the arithmetic and hands each result to
// emit(); this program hashes what it is given and prints the checksum, which
// `build.py check` compares with the recorded one.
//
//     ersatsz-scriptcheck          print the checksum
//     ersatsz-scriptcheck --dump   also print every value, to diff two machines
//
// Only operations whose result the floating-point standard fixes are here:
// + - * / % //, square root, rounding, comparisons, and conversion to and from
// decimal text. Left out on purpose, because their results are not fixed:
//   - sin, cos, exp, log, pow and the ^ operator, which come from the
//     platform's maths library;
//   - the sign and payload bits of a NaN, which differ between x86 and ARM
//     (emit() hashes every NaN as the same value);
//   - converting a number that does not fit to an integer, as bit32 does.
// The simulation's scripts will need their own answer for each of those.

#include "lua.h"
#include "luacode.h"
#include "lualib.h"

#include <bit>
#include <cinttypes>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace {

constexpr std::string_view kScript = R"luau(--!strict

-- Operands come from a small generator whose arithmetic is exact in doubles,
-- so every machine draws the same ones.
local state = 20261211

local function draw(): number
    state = (state * 69069 + 1) % 4294967296
    return state // 65536
end

-- A number in [0, 1) using all 53 bits of a double.
local function unit(): number
    return ((draw() * 65536 + draw()) * 2097152 + draw() * 32 + draw() % 32) / 9007199254740992
end

-- Either sign, with magnitudes spread from about 1e-9 to 1e9.
local function operand(): number
    local magnitude = math.ldexp(unit() + 0.5, draw() % 61 - 30)
    return if draw() % 2 == 0 then magnitude else -magnitude
end

local function emit_vector(v: vector)
    emit(v.x)
    emit(v.y)
    emit(v.z)
end

-- Values the compiler can work out before the script runs.
emit(0.1 + 0.2)
emit(1 / 3 * 3)
emit(1e15 + 0.3)
emit(math.sqrt(2))
emit(7.5 % 2)
emit(-7.5 // 2)
emit(9007199254740992 + 1)
emit(9007199254740992 + 3)

-- The edges: infinities, NaN, signed zero, and numbers too small to be normal.
local zero = draw() * 0
local tiny = 2.2250738585072014e-308
emit(1 / zero)
emit(-1 / zero)
emit(-zero)
emit(zero / zero)
emit(math.huge - math.huge)
emit(if zero / zero ~= zero / zero then 1 else 0)
emit(math.min(zero / zero, 1))
emit(math.min(1, zero / zero))
emit(1.7976931348623157e308 * 2)
emit(5e-324)
emit(5e-324 / 2)
emit(tiny / 3)
emit(tiny / 3 * 3)
emit(tiny * 0.75 + tiny * 0.5)
emit(math.sqrt(tiny / 5))

-- Decimal text to number and back.
emit(tostring(0.1 + 0.2))
emit(tostring(1 / 3))
emit(tostring(-zero))
emit(tostring(1e21))
emit(tostring(123456789012345680000))
emit(tostring(5e-324))
emit(tostring(math.huge))
emit(tonumber("0.1") :: number)
emit(tonumber("0.30000000000000004") :: number)
emit(tonumber("1e-320") :: number)
emit(tonumber("8.5070591730234615865843651857942052864e37") :: number)
emit(tonumber("0x7fffffff") :: number)

local running = 0
for _ = 1, 20000 do
    local a, b, c = operand(), operand(), operand()
    local t = unit()

    emit(a + b)
    emit(a - b)
    emit(a * b)
    emit(a / b)
    emit(a * b + c)
    emit(a % b)
    emit(a // b)
    emit(math.fmod(a, b))
    emit(math.sqrt(math.abs(a)))
    emit(math.floor(a))
    emit(math.ceil(a))
    emit(math.round(a))
    emit(math.lerp(a, b, t))
    emit(math.min(a, b, c))
    emit(math.max(a, b, c))
    emit(math.clamp(a, -1, 1))
    emit(math.sign(a))

    -- A value that carries its rounding from one step to the next, as
    -- simulation state does.
    running = running * 0.999 + a / 3
    emit(running)

    local text = tostring(a)
    emit(text)
    emit(tonumber(text) :: number)

    -- Vectors hold 32-bit floats.
    local v = vector.create(a, b, c)
    local w = vector.create(c, t, b)
    emit_vector(v + w)
    emit_vector(v - w)
    emit_vector(v * w)
    emit_vector(v / w)
    emit_vector(v * t)
    emit(vector.dot(v, w))
    emit(vector.magnitude(v))
    emit_vector(vector.normalize(v))
    emit_vector(vector.cross(v, w))
end
)luau";

constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;
constexpr std::uint64_t kCanonicalNan = 0x7ff8000000000000ULL;

struct Report {
    std::uint64_t hash = kFnvOffset;
    std::uint64_t count = 0;
    bool dump = false;
};

void add_byte(Report& report, unsigned char byte) {
    report.hash ^= byte;
    report.hash *= kFnvPrime;
}

// emit(value): adds a number or a string to the report.
int emit(lua_State* state) {
    auto* report = static_cast<Report*>(lua_touserdata(state, lua_upvalueindex(1)));
    if (lua_type(state, 1) == LUA_TNUMBER) {
        const double number = lua_tonumber(state, 1);
        const std::uint64_t bits =
            std::isnan(number) ? kCanonicalNan : std::bit_cast<std::uint64_t>(number);
        add_byte(*report, 'n');
        for (unsigned i = 0; i < 8; ++i) {
            add_byte(*report, static_cast<unsigned char>((bits >> (8U * i)) & 0xffU));
        }
        if (report->dump) {
            std::printf("n %016" PRIx64 " %.17g\n", bits, number);
        }
    } else {
        std::size_t length = 0;
        const char* text = luaL_checklstring(state, 1, &length);
        add_byte(*report, 's');
        for (const char c : std::string_view(text, length)) {
            add_byte(*report, static_cast<unsigned char>(c));
        }
        add_byte(*report, 0);
        if (report->dump) {
            std::printf("s %s\n", text);
        }
    }
    report->count += 1;
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    Report report;
    report.dump = argc > 1 && std::string_view(argv[1]) == "--dump";

    lua_State* state = luaL_newstate();
    luaL_openlibs(state);
    lua_pushlightuserdata(state, &report);
    lua_pushcclosure(state, emit, "emit", 1);
    lua_setglobal(state, "emit");
    luaL_sandbox(state);

    std::size_t bytecode_size = 0;
    char* bytecode = luau_compile(kScript.data(), kScript.size(), nullptr, &bytecode_size);
    // A script that does not compile comes back as bytecode that reports the
    // error when loaded, so one check covers both.
    const bool loaded = luau_load(state, "=scriptcheck", bytecode, bytecode_size, 0) == 0;
    std::free(bytecode);
    if (!loaded || lua_pcall(state, 0, 0, 0) != 0) {
        std::fprintf(stderr, "ersatsz-scriptcheck: %s\n", lua_tostring(state, -1));
        lua_close(state);
        return 1;
    }
    lua_close(state);

    std::printf("ersatsz-scriptcheck: %" PRIu64 " values, checksum %016" PRIx64 "\n", report.count,
                report.hash);
    return 0;
}
