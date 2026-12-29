// Checks that arithmetic in Luau gives the same bits on every machine. The
// script hands each result to emit(), and the program prints a checksum that
// `build.py check` compares with the recorded one. With --dump it also prints
// every value. The script has the same libraries as those of the simulation.
// Left out are ^, the sign and payload of a NaN, and converting a number that
// does not fit an integer, because their results are not fixed.

#include "common/check.h"
#include "lua.h"
#include "lualib.h"
#include "script/approved_libraries.h"
#include "sim/hash.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <print>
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

-- What differs between machines must be gone, and not only from the library:
-- the compiler can call these directly.
for name, call in
    {
        exp = function() return math.exp(1) end,
        log = function() return math.log(2) end,
        log10 = function() return math.log10(2) end,
        pow = function() return math.pow(2, 0.3) end,
        sinh = function() return math.sinh(1) end,
        cosh = function() return math.cosh(1) end,
        tanh = function() return math.tanh(1) end,
        random = function() return math.random() end,
        angle = function() return vector.angle(vector.one, vector.zero) end,
    } :: { [string]: () -> number }
do
    if pcall(call) then
        error(name .. " can be called")
    end
end

-- Returns `value` if it is as good as a 32-bit float can be.
local function check_near(what: string, value: number, expected: number): number
    if math.abs(value - expected) > 1e-6 then
        error(what .. " gave " .. tostring(value) .. " and not " .. tostring(expected))
    end
    return value
end
emit(check_near("sin", math.sin(math.pi / 6), 0.5))
emit(check_near("cos", math.cos(math.pi * 2 / 3), -0.5))
emit(check_near("tan", math.tan(math.pi / 4), 1))
-- Large angles, such as a world time, must not lose their precision.
for _, turns in { 1000, 1000000 } do
    emit(check_near("sin", math.sin(turns * math.tau + math.pi / 6), 0.5))
end
for _, angle in { 4e9, -4e9, 1e15, 1e300 } do
    emit(math.sin(angle))
    emit(math.cos(angle))
    emit(math.tan(angle))
end
for _, wrong in { math.huge, -math.huge, 0 / 0 } do
    if pcall(math.sin, wrong) or pcall(math.cos, wrong) or pcall(math.tan, wrong) then
        error("the sine of a number that is not finite has a result")
    end
end
emit(check_near("asin", math.asin(0.5), math.pi / 6))
emit(check_near("acos", math.acos(-0.5), math.pi * 2 / 3))
emit(check_near("atan", math.atan(-1), -math.pi / 4))
emit(check_near("atan2", math.atan2(1, -1), math.pi * 3 / 4))
emit(check_near("atan2", math.atan2(-1, -1), -math.pi * 3 / 4))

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

    local angle = (t - 0.5) * 8 * math.pi
    emit(math.sin(angle))
    emit(math.cos(angle))
    emit(math.tan(angle))
    emit(math.asin(t))
    emit(math.acos(t))
    emit(math.atan(a))
    emit(math.atan2(a, b))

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

constexpr std::uint64_t kCanonicalNan = 0x7ff8000000000000ULL;

struct Report {
    sim::Hasher hasher;
    std::uint64_t count = 0;
    bool dump = false;
};

void add_byte(Report& report, unsigned char byte) {
    report.hasher.add_number(byte);
}

// The script's emit(value). Every NaN is hashed as the same value.
int add_value(lua_State* state) {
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
            std::println("n {:016x} {:.17g}", bits, number);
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
            std::println("s {}", text);
        }
    }
    report->count += 1;
    return 0;
}

int run(bool dump) {
    Report report;
    report.dump = dump;

    lua_State* state = luaL_newstate();
    const script::ApprovedLibraries libraries(state);
    lua_pushlightuserdata(state, &report);
    lua_pushcclosure(state, add_value, "emit", 1);
    lua_setglobal(state, "emit");
    luaL_sandbox(state);

    const script::ApprovedLibraries::Bytecode code = libraries.make_bytecode(kScript);
    // A script that does not compile comes back as bytecode that raises the
    // error when loaded, so this covers both.
    const bool loaded = luau_load(state, "=scriptcheck", code.bytes.get(), code.size, 0) == 0;
    if (!loaded || lua_pcall(state, 0, 0, 0) != 0) {
        std::println(stderr, "ersatsz-scriptcheck: {}", lua_tostring(state, -1));
        lua_close(state);
        return 1;
    }
    lua_close(state);

    std::println("ersatsz-scriptcheck: {} values, checksum {:016x}", report.count,
                 report.hasher.get_hash());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    return check::run_checks(
        [&] { return run(argc > 1 && std::string_view(argv[1]) == "--dump"); });
}
