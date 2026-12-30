// Checks the interface's host: drawing, requests, reloading a changed script,
// and reporting a script that fails, runs too long or requires itself. Also
// starts the game's own scripts, and runs the toolkit's checks in
// checks/interface/ui_check.luau. Run it from the repository's root.

#include "assets/assets.h"
#include "common/check.h"
#include "files/files.h"
#include "interface/host.h"
#include "settings/settings.h"
#include "sim/ids.h"
#include "text/fonts.h"
#include "text/layout.h"
#include "text/noto_sans.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

enum class Shape : std::uint8_t { Round, Square };

const settings::Section kShapes("shapes", "Settings to check the settings panel with.");
const settings::Number kSize(kShapes, "size", 2.5F, 0.0F, 10.0F, "how big");
const settings::Boolean kShown(kShapes, "shown", true, "whether it is shown");
const settings::Choice<Shape> kShape(kShapes, "shape", Shape::Round,
                                     {{"round", Shape::Round}, {"square", Shape::Square}},
                                     "what it looks like");
// Turns on the readout in main.luau, so that it is checked too.
const settings::Number kCount(kShapes, "count", 2.0F, 0.0F, 10.0F, "how many",
                              settings::Reload::AtStart);
const settings::Section kDebug("debug", "For developers.");
const settings::Boolean kReadout(kDebug, "readout", true, "show the frame rate");

using check::expect;

void write(const std::filesystem::path& path, const std::string& text) {
    expect(files::write(path, text), "a file is written");
}

bool has_text(const std::string& text, const char* part) {
    return text.contains(part);
}

// Returns how often the letter was drawn less that lost the most.
int count_most_removed(const std::vector<render::Quad>& before,
                       const std::vector<render::Quad>& after) {
    std::map<std::pair<float, float>, int> removed;
    const auto add = [&](const std::vector<render::Quad>& quads, int change) {
        for (const render::Quad& each : quads) {
            if (each.kind == render::Quad::Kind::Glyph) {
                // The field can cut off the left of the first letter.
                removed[{each.u1, each.v1}] += change;
            }
        }
    };
    add(before, 1);
    add(after, -1);
    int most = 0;
    for (const auto& [letter, times] : removed) {
        most = std::max(most, times);
    }
    return most;
}

std::size_t count(const std::vector<render::Quad>& drawn, render::Quad::Kind kind) {
    std::size_t found = 0;
    for (const render::Quad& quad : drawn) {
        found += quad.kind == kind ? 1 : 0;
    }
    return found;
}

interface::Facts make_empty_facts() {
    return {};
}

// Null unless there is exactly one request and it is a One.
template <typename One> const One* get_only_request(const std::vector<interface::Request>& asked) {
    return asked.size() == 1 ? std::get_if<One>(&asked.front()) : nullptr;
}

std::vector<render::Quad> draw_frame(interface::Host& host,
                                     const interface::Facts& facts = make_empty_facts(),
                                     const interface::ObjectSource& objects = {}) {
    std::vector<render::Quad> drawn;
    host.draw(facts, objects, 640.0F, 360.0F, 1.0F, drawn);
    return drawn;
}

void check_drawing(const std::filesystem::path& folder, text::Fonts& fonts, text::FaceId face) {
    write(folder / "main.luau", R"(
local host = require("@host")
local shapes = require("@game/interface/shapes")
return {
    frame = function(facts, width, height)
        shapes.box(0, 0, width, height)
        for _, line in facts.status do
            host.draw_text(10, 20, line, 16, { 1, 1, 1 })
        end
    end,
}
)");
    write(folder / "shapes.luau", R"(
local host = require("@host")
return {
    box = function(left, top, right, bottom)
        host.fill(left, top, right, bottom, { 0.5, 0.5, 0.5, 0.5 })
    end,
}
)");
    interface::Host host(folder, "main", fonts, face);
    interface::Facts facts;
    facts.frame = 1;
    facts.status = {"ab", "c"};
    std::vector<render::Quad> drawn = draw_frame(host, facts);
    expect(host.get_error().empty() && drawn.size() == 4 &&
               count(drawn, render::Quad::Kind::Fill) == 1 && drawn[0].right == 640.0F &&
               drawn[0].bottom == 360.0F && drawn[0].color.a == 0.5F &&
               drawn[0].color.r == interface::convert_to_linear(0.5F),
           "the entry script draws what it is told to, through a script it requires, in linear "
           "colours");

    write(folder / "shapes.luau", R"(
local host = require("@host")
return {
    box = function(left, top, right, bottom)
        host.fill(left, top, right, bottom, { 0.5, 0.5, 0.5, 0.5 })
        host.fill(left, top, right, bottom, { 0.25, 0.25, 0.25, 1 })
    end,
}
)");
    host.reload();
    drawn = draw_frame(host, facts);
    expect(host.get_error().empty() && count(drawn, render::Quad::Kind::Fill) == 2,
           "a changed script is loaded again");

    write(folder / "shapes.luau", "return { box = function() error(\"no box\") end }\n");
    host.reload();
    drawn = draw_frame(host, facts);
    expect(has_text(host.get_error(), "shapes.luau:1: no box") &&
               count(drawn, render::Quad::Kind::Glyph) > 0 &&
               count(drawn, render::Quad::Kind::Fill) == 1,
           "an error in a frame is reported, and drawn on the screen");

    write(folder / "shapes.luau", "return { box = function() error({ code = 1 }) end }\n");
    host.reload();
    drawn = draw_frame(host, facts);
    expect(has_text(host.get_error(), "raised a table"),
           "an error that is not text is reported with its type");
    write(folder / "shapes.luau", "error()\nreturn {}\n");
    host.reload();
    drawn = draw_frame(host, facts);
    expect(has_text(host.get_error(), "raised a nil"),
           "a nil error is reported, also while the scripts load");

    write(folder / "shapes.luau", "return { box = function() while true do end end }\n");
    host.reload();
    drawn = draw_frame(host, facts);
    expect(has_text(host.get_error(), "ran too long"), "a script that runs too long is stopped");
    write(folder / "shapes.luau", R"(
return {
    box = function()
        while true do
            pcall(function() while true do end end)
        end
    end,
}
)");
    host.reload();
    drawn = draw_frame(host, facts);
    expect(has_text(host.get_error(), "ran too long"),
           "a script that runs too long is stopped even if it catches the error");

    write(folder / "shapes.luau", "return require(\"@game/interface/main\")\n");
    host.reload();
    drawn = draw_frame(host, facts);
    expect(has_text(host.get_error(), "main.luau requires itself"),
           "a script that requires itself is an error");

    write(folder / "shapes.luau", "this is not Luau\n");
    host.reload();
    drawn = draw_frame(host, facts);
    expect(has_text(host.get_error(), "shapes.luau:1:"), "a script that is not Luau is an error");

    write(folder / "shapes.luau", R"(
shared = 1
local ok = pcall(function() string.upper = nil end)
return { box = function() if ok then error("the library changed") end end }
)");
    write(folder / "main.luau", R"(
local shapes = require("@game/interface/shapes")
return {
    frame = function()
        if shared ~= nil then error("a global was shared") end
        shapes.box()
    end,
}
)");
    host.reload();
    drawn = draw_frame(host, facts);
    expect(host.get_error().empty() && drawn.empty(),
           "scripts do not share globals, and cannot change the libraries");

    write(folder / "main.luau", "assert(os == nil)\nreturn { frame = function() end }\n");
    host.reload();
    expect(host.get_error().empty(), "a script cannot read the clock");

    write(folder / "main.luau", R"(
local host = require("@host")
local seen = {}
return {
    frame = function(_facts, width, height)
        host.fill(0.3, 0, width, height, { 1, 1, 1 })
        host.draw_text(1.25, 10, seen.kind .. " " .. seen.name .. " " .. tostring(seen.repeated) .. " " .. tostring(seen.x), 10, { 1, 1, 1 })
    end,
    event = function(e)
        seen = e
        return e.name == "a"
    end,
}
)");
    host.reload();
    interface::Event given{.kind = "key_down", .name = "a", .text = "", .repeated = true};
    expect(host.handle_event(given), "an event that the entry script takes is taken");
    given.name = "b";
    expect(!host.handle_event(given),
           "an event that the entry script does not take is left for the game");
    std::vector<render::Quad> scaled;
    host.draw(make_empty_facts(), interface::ObjectSource(), 640.0F, 360.0F, 2.0F, scaled);
    expect(host.get_error().empty() && !scaled.empty() && scaled[0].left == 1.0F &&
               scaled[0].right == 640.0F && scaled[0].bottom == 360.0F,
           "at twice the scale the scripts see half the size, and rectangles lie on whole pixels");
    const text::Line expected =
        text::make_line(fonts, face, "key_down b true nil", 20.0F, 2.5F, 20.0F);
    expect(
        scaled.size() == 1 + expected.glyphs.size() && scaled[1].left == expected.glyphs[0].left &&
            scaled[1].top == expected.glyphs[0].top,
        "at twice the scale text is twice as large, and an event has only the fields of its kind");

    write(folder / "main.luau", R"(
local host = require("@host")
return {
    frame = function()
        host.clip(10, 20, 50, 60)
        host.clip(0, 0, 40, 100)
        host.fill(0, 0, 100, 100, { 1, 1, 1 })
        host.unclip()
        host.fill(30, 0, 100, 100, { 1, 1, 1 })
        host.fill(60, 0, 100, 100, { 1, 1, 1 })
        host.unclip()
        host.draw_text(0, 60, "W", 40, { 1, 1, 1 })
        host.clip(0, 0, 640, 55)
        host.draw_text(0, 60, "W", 40, { 1, 1, 1 })
        host.unclip()
    end,
}
)");
    host.reload();
    drawn = draw_frame(host);
    const auto box_is = [&](std::size_t i, float left, float top, float right, float bottom) {
        return i < drawn.size() && drawn[i].left == left && drawn[i].top == top &&
               drawn[i].right == right && drawn[i].bottom == bottom;
    };
    expect(host.get_error().empty() && drawn.size() == 4 && box_is(0, 10.0F, 20.0F, 40.0F, 60.0F) &&
               box_is(1, 30.0F, 20.0F, 50.0F, 60.0F),
           "everything is cut to the clip box, and nothing outside it is drawn");
    if (drawn.size() == 4) {
        const render::Quad& whole = drawn[2];
        const render::Quad& cut = drawn[3];
        const float down = (whole.v1 - whole.v0) / (whole.bottom - whole.top);
        expect(cut.bottom == 55.0F && cut.top == whole.top && cut.v0 == whole.v0 &&
                   std::abs(cut.v1 - (whole.v0 + ((55.0F - whole.top) * down))) < 1e-3F,
               "a glyph cut by the clip box has its distance field cut too");
    }
    write(folder / "main.luau", R"(
local host = require("@host")
return {
    frame = function()
        host.draw_text(0, 30, "Hi", 12, { 1, 1, 1 })
        host.draw_text(0, 30, "Hi", 12, { 1, 1, 1 }, {
            outline = { color = { 0, 0, 0 }, width = 1 },
            shadow = { color = { 0, 0, 0 }, x = 2, y = 3, softness = 1 },
            glow = { color = { 1, 1, 0 }, width = 40 },
        })
    end,
}
)");
    host.reload();
    drawn = draw_frame(host);
    expect(host.get_error().empty() && drawn.size() == 10,
           "text effects are drawn first: a glow, a shadow and an outline, and then the glyphs");
    // A glow, a shadow and an outline, and the two glyphs.
    if (drawn.size() == 10) {
        const render::Quad& plain = drawn[0];
        const render::Quad& glow = drawn[2];
        const render::Quad& shadow = drawn[4];
        const render::Quad& outline = drawn[6];
        const render::Quad& glyph = drawn[8];
        // At 12 pixels to the em, the 12 texels a field reaches at 48 are 3
        // pixels.
        const float reach = 3.0F;
        expect(glyph.left == plain.left && glyph.weight == plain.weight &&
                   outline.left == plain.left && outline.weight == plain.weight + 1.0F &&
                   outline.softness == 0.0F && shadow.left == plain.left + 2.0F &&
                   shadow.top == plain.top + 3.0F && shadow.weight == outline.weight &&
                   shadow.softness == 1.0F,
               "an outline makes the glyphs heavier, and a shadow is the outlined glyphs moved");
        expect(glow.weight <= reach - 0.5F &&
                   glow.weight + ((1.0F + glow.softness) / 2.0F) <= reach + 1e-4F,
               "a glow is limited to the range of the distance fields");
    }

    write(folder / "main.luau", R"(
local host = require("@host")
return {
    frame = function()
        host.draw_text(0, 30, "Hi", 12, { 1, 1, 1 })
        host.draw_text(0, 30, "Hi", 12, { 1, 1, 1 }, { outline = { color = { 0, 0, 0 } } })
    end,
}
)");
    host.reload();
    drawn.clear();
    host.draw(make_empty_facts(), interface::ObjectSource(), 1280.0F, 720.0F, 2.0F, drawn);
    expect(host.get_error().empty() && drawn.size() == 6 &&
               drawn[2].weight == drawn[0].weight + 2.0F,
           "an effect has a default size, given in points");

    write(folder / "main.luau", R"(
local host = require("@host")
return { frame = function() host.draw_text(0, 30, "Hi", 12, { 1, 1, 1 }, { outline = { width = 1 } }) end }
)");
    host.reload();
    drawn = draw_frame(host);
    expect(has_text(host.get_error(), "an effect needs a color"),
           "an effect without a colour is an error");

    write(folder / "main.luau", R"(
local host = require("@host")
return {
    frame = function(facts)
        local joining = facts.joining
        if facts.menu == nil and joining and joining.busy and joining.characters[2].name == "Bea" then
            host.request({ what = "join", character = joining.characters[2].number })
        end
    end,
}
)");
    host.reload();
    interface::Facts told = make_empty_facts();
    told.joining.emplace();
    told.joining->busy = true;
    told.joining->characters = {
        {.number = 1, .name = "Ann", .done = 0, .played = 0, .playing = true},
        {.number = 4, .name = "Bea", .done = 2, .played = 9, .playing = false},
    };
    drawn = draw_frame(host, told);
    const std::vector<interface::Request> asked = host.take_requests();
    expect(host.get_error().empty() && get_only_request<interface::Join>(asked) != nullptr &&
               get_only_request<interface::Join>(asked)->character == 4,
           "the client's facts arrive as a table, and requests come back whole");
    write(folder / "main.luau", R"(
local host = require("@host")
return { frame = function() host.request({ what = "jion", character = 4 }) end }
)");
    host.reload();
    drawn = draw_frame(host);
    expect(has_text(host.get_error(), "unknown request") && host.take_requests().empty(),
           "a request that does not exist is an error");
    write(folder / "main.luau", R"(
local host = require("@host")
return { frame = function() host.request({ what = "join", character = "four" }) end }
)");
    host.reload();
    drawn = draw_frame(host);
    expect(has_text(host.get_error(), "unknown request") && host.take_requests().empty(),
           "a request with a field of the wrong type is an error");

    write(folder / "main.luau", R"(
local host = require("@host")
return { frame = function() host.unclip() end }
)");
    host.reload();
    drawn = draw_frame(host);
    expect(has_text(host.get_error(), "no clip to remove"),
           "removing a clip that was not set is an error");

    write(folder / "main.luau", "return {}\n");
    host.reload();
    drawn = draw_frame(host, facts);
    expect(has_text(host.get_error(), "without a frame function"),
           "an entry script without a frame function is an error");
}

// Draws the game's own scripts from the repository.
void check_own(text::Fonts& fonts, text::FaceId face) {
    const std::filesystem::path own = assets::find("interface");
    interface::Host main(own, "main", fonts, face);
    interface::Facts untimed;
    untimed.frame = 12;
    untimed.status = {"somewhere"};
    interface::Facts facts = untimed;
    facts.timing = interface::Timing{
        .fps = 60.0,
        .drawing_ms = 1.0,
        .gpu_ms = 0.5,
        .screen_ms = 0.25,
        .tick_ms = 0.01,
    };
    std::vector<render::Quad> drawn = draw_frame(main, facts);
    expect(main.get_error().empty() && count(drawn, render::Quad::Kind::Glyph) > 0,
           "main.luau draws the readout");
    drawn = draw_frame(main, untimed);
    expect(main.get_error().empty() && count(drawn, render::Quad::Kind::Glyph) > 0,
           "main.luau draws the readout before any frame has been timed");
    const std::size_t readout = drawn.size();
    expect(main.handle_event({.kind = "key_down", .name = "f1", .text = ""}),
           "main.luau takes F1 to open the menu");
    drawn = draw_frame(main, facts);
    expect(main.get_error().empty() && drawn.size() > readout + 20,
           "the menu is drawn over the readout");
    const auto toggle_menu = [&] {
        static_cast<void>(main.handle_event({.kind = "action", .name = "toggle_menu", .text = ""}));
    };
    const auto go_back = [&] {
        static_cast<void>(main.handle_event({.kind = "action", .name = "go_back", .text = ""}));
    };
    toggle_menu();
    const auto key = [&](const char* name) {
        static_cast<void>(main.handle_event({.kind = "key_down", .name = name, .text = ""}));
    };
    const auto select = [&] {
        return main.handle_event({.kind = "action", .name = "select", .text = ""});
    };
    const auto type = [&](const char* text) {
        static_cast<void>(main.handle_event({.kind = "text", .name = "", .text = text}));
    };
    interface::Facts roomy = untimed;
    roomy.may_add_player = true;
    static_cast<void>(draw_frame(main, untimed));
    toggle_menu();
    static_cast<void>(draw_frame(main, roomy));
    key("down");
    static_cast<void>(select());
    std::vector<interface::Request> added = main.take_requests();
    expect(main.get_error().empty() && get_only_request<interface::AddPlayer>(added) != nullptr,
           "the menu can add another player when there is room");
    roomy.may_add_player = false;
    roomy.joining.emplace();
    roomy.joining->page = "device";
    expect(main.get_error().empty() && draw_frame(main, roomy).size() > readout + 5,
           "a new player is asked which device to use");
    go_back();
    added = main.take_requests();
    expect(get_only_request<interface::GoBack>(added) != nullptr,
           "adding a player can be cancelled");
    static_cast<void>(draw_frame(main, untimed));
    interface::Facts controls = untimed;
    controls.controls.emplace();
    controls.controls->device = "gamepad";
    interface::ControlGroup& world = controls.controls->groups.emplace_back();
    world.name = "World";
    world.controls.push_back({
        .layer = "world",
        .name = "jump",
        .title = "Jump",
        .help = "Jump, or fly up",
        .keyboard = {.label = "Space", .changed = false, .bound = {}},
        .gamepad =
            {
                .label = "Cross",
                .changed = false,
                .bound = {{.label = "Cross", .way = "press", .shared = "Fly", .needed = false}},
            },
    });
    expect(draw_frame(main, controls).size() > readout + 20 && main.get_error().empty(),
           "main.luau shows the controls");
    key("tab");
    static_cast<void>(select());
    static_cast<void>(draw_frame(main, controls));
    static_cast<void>(select());
    std::vector<interface::Request> changing = main.take_requests();
    const auto* chosen = get_only_request<interface::Bind>(changing);
    expect(chosen != nullptr && chosen->which == 1 && chosen->place.layer == "world" &&
               chosen->place.name == "jump" && chosen->place.device == "gamepad",
           "choosing an action and then its binding asks for a new one");
    controls.controls->listening = {.prompt = "Press a button.", .left = 5};
    static_cast<void>(draw_frame(main, controls));
    go_back();
    changing = main.take_requests();
    expect(main.get_error().empty() &&
               get_only_request<interface::StopBinding>(changing) != nullptr,
           "choosing a new button can be cancelled");
    controls.controls->listening.reset();
    static_cast<void>(draw_frame(main, controls));
    key("tab");
    key("tab");
    static_cast<void>(select());
    static_cast<void>(main.take_requests());
    controls.controls->groups.front().controls.front().gamepad.bound.front().needed = true;
    static_cast<void>(draw_frame(main, controls));
    static_cast<void>(select());
    changing = main.take_requests();
    expect(get_only_request<interface::Bind>(changing) != nullptr,
           "when a button that was pressed goes away, the first one is selected");
    static_cast<void>(draw_frame(main, untimed));
    interface::Facts joining = untimed;
    joining.joining.emplace();
    joining.joining->device = "a gamepad";
    joining.joining->accounts = {"ann", "bob"};
    const auto at_page = [&](const char* page, const char* told, bool busy, const char* account,
                             const char* name) {
        joining.joining->page = page;
        joining.joining->told = told;
        joining.joining->busy = busy;
        joining.joining->account = account;
        joining.joining->name = name;
        return draw_frame(main, joining);
    };
    static_cast<void>(main.take_requests());
    drawn = at_page("accounts", "", false, "", "");
    const std::size_t choosing = drawn.size();
    expect(main.get_error().empty() && choosing > readout + 20,
           "main.luau lists the saved accounts for a player who is joining");
    expect(select(), "the window takes the gamepad button");
    std::vector<interface::Request> requests = main.take_requests();
    expect(get_only_request<interface::UseSavedLogin>(requests) != nullptr &&
               get_only_request<interface::UseSavedLogin>(requests)->name == "ann",
           "the button chooses the first account, and logs in with it");
    go_back();
    requests = main.take_requests();
    expect(get_only_request<interface::GoBack>(requests) != nullptr,
           "going back asks for the page before");
    drawn = at_page("login", "", false, "", "ann");
    key("tab");
    type("hush");
    const std::size_t typed = count(draw_frame(main, joining), render::Quad::Kind::Glyph);
    type("!");
    const std::vector<render::Quad> hidden = draw_frame(main, joining);
    const std::size_t more = count(hidden, render::Quad::Kind::Glyph);
    key("tab");
    static_cast<void>(select());
    const int fewer_stars = count_most_removed(hidden, draw_frame(main, joining));
    expect(fewer_stars == 5, "the box for showing the password replaces its stars");
    static_cast<void>(select());
    expect(count_most_removed(hidden, draw_frame(main, joining)) == 0,
           "the password can be hidden again");
    key("tab");
    key("tab");
    static_cast<void>(select());
    requests = main.take_requests();
    const auto* login = get_only_request<interface::LogIn>(requests);
    expect(main.get_error().empty() && more == typed + 1 && login != nullptr &&
               login->name == "ann" && login->password == "hush!" && !login->remember,
           "logging in sends the name and password, draws the password as stars, and does not save "
           "the login");
    drawn = at_page("login", "That's not the right password.", false, "", "ann");
    key("tab");
    key("tab");
    key("tab");
    type("again");
    key("tab");
    key("tab");
    const std::size_t clear = draw_frame(main, joining).size();
    static_cast<void>(select());
    const std::size_t ticked = draw_frame(main, joining).size();
    static_cast<void>(select());
    expect(ticked > clear && draw_frame(main, joining).size() == clear,
           "the box for saving the login shows its tick, and can be cleared");
    static_cast<void>(select());
    key("tab");
    static_cast<void>(select());
    requests = main.take_requests();
    login = get_only_request<interface::LogIn>(requests);
    expect(main.get_error().empty() && login != nullptr && login->password == "again" &&
               login->remember,
           "logging in with the box ticked saves the login");
    drawn = at_page("create", "", false, "", "ann");
    static_cast<void>(select());
    requests = main.take_requests();
    expect(main.get_error().empty() &&
               get_only_request<interface::CreateAccount>(requests) != nullptr,
           "a name without an account can be confirmed, which creates it");
    drawn = at_page("login", "", true, "", "ann");
    static_cast<void>(select());
    go_back();
    expect(main.get_error().empty() && main.take_requests().empty(),
           "nothing more is requested while the game is busy");
    joining.joining->characters = {
        {.number = 1, .name = "Ann", .done = 2, .played = 90, .playing = true},
        {.number = 4, .name = "Bea of Dale", .done = 0, .played = 3725, .playing = false},
    };
    const std::vector<interface::Character> known = std::exchange(joining.joining->characters, {});
    static_cast<void>(at_page("characters", "", true, "ann", ""));
    joining.joining->characters = known;
    drawn = at_page("characters", "", false, "ann", "");
    static_cast<void>(select());
    requests = main.take_requests();
    expect(main.get_error().empty() && get_only_request<interface::Join>(requests) != nullptr &&
               get_only_request<interface::Join>(requests)->character == 4,
           "the first character that nobody is playing is selected, once the list has arrived");
    key("tab");
    static_cast<void>(select());
    requests = main.take_requests();
    expect(get_only_request<interface::ShowNamePage>(requests) != nullptr,
           "a new character can be started from the characters page");
    drawn = at_page("name", "", false, "ann", "");
    type("Cy");
    key("tab");
    static_cast<void>(select());
    requests = main.take_requests();
    expect(main.get_error().empty() && get_only_request<interface::JoinNew>(requests) != nullptr &&
               get_only_request<interface::JoinNew>(requests)->name == "Cy",
           "a new character is created with the name that was typed");
    drawn = draw_frame(main, untimed);
    expect(main.get_error().empty() && drawn.size() < choosing,
           "the window closes when nobody is choosing");
    interface::Facts at_menu = untimed;
    at_menu.menu = interface::Menu{.told = "", .busy = false, .address = "somewhere:7"};
    drawn = draw_frame(main, at_menu);
    const std::size_t choices = drawn.size();
    static_cast<void>(select());
    requests = main.take_requests();
    expect(main.get_error().empty() && choices > readout + 20 &&
               get_only_request<interface::Play>(requests) != nullptr,
           "main.luau shows the main menu, with playing as the first choice");
    key("tab");
    key("tab");
    static_cast<void>(select());
    drawn = draw_frame(main, at_menu);
    const bool typing = main.is_text_wanted();
    go_back();
    drawn = draw_frame(main, at_menu);
    expect(typing && !main.is_text_wanted(), "going back from a page with a field ends typing");
    static_cast<void>(select());
    drawn = draw_frame(main, at_menu);
    key("tab");
    static_cast<void>(select());
    requests = main.take_requests();
    expect(main.get_error().empty() && get_only_request<interface::Connect>(requests) != nullptr &&
               get_only_request<interface::Connect>(requests)->address == "somewhere:7",
           "connecting sends the server's address");
    at_menu.menu = interface::Menu{.told = "Connecting...", .busy = true, .address = "somewhere:7"};
    drawn = draw_frame(main, at_menu);
    key("tab");
    static_cast<void>(select());
    requests = main.take_requests();
    expect(main.get_error().empty() && get_only_request<interface::Cancel>(requests) != nullptr,
           "while connecting, the only choice is to cancel");
    drawn = draw_frame(main, untimed);
    expect(main.get_error().empty() && drawn.size() < choices,
           "the main menu closes when the game starts");
    interface::Host sample(own, "text_sample", fonts, face);
    drawn = draw_frame(sample);
    expect(sample.get_error().empty() && count(drawn, render::Quad::Kind::Glyph) > 0,
           "text_sample.luau draws without errors");
    interface::Host gallery(own, "gallery", fonts, face);
    drawn = draw_frame(gallery);
    expect(gallery.get_error().empty() && count(drawn, render::Quad::Kind::Glyph) > 0,
           "gallery.luau draws without errors");
}

// The menu during a game, and the one the game starts with.
void check_menus(text::Fonts& fonts, text::FaceId face) {
    interface::Host main(assets::find("interface"), "main", fonts, face);
    interface::Facts untimed;
    untimed.frame = 12;
    const auto toggle_menu = [&] {
        static_cast<void>(main.handle_event({.kind = "action", .name = "toggle_menu", .text = ""}));
    };
    const auto go_back = [&] {
        static_cast<void>(main.handle_event({.kind = "action", .name = "go_back", .text = ""}));
    };
    const auto key = [&](const char* name) {
        static_cast<void>(main.handle_event({.kind = "key_down", .name = name, .text = ""}));
    };
    const auto select = [&] {
        return main.handle_event({.kind = "action", .name = "select", .text = ""});
    };
    const std::size_t closed = draw_frame(main, untimed).size();
    toggle_menu();
    const std::size_t menu = draw_frame(main, untimed).size();
    key("down");
    key("down");
    static_cast<void>(select());
    static_cast<void>(draw_frame(main, untimed));
    const std::size_t panel = draw_frame(main, untimed).size();
    go_back();
    expect(main.get_error().empty() && menu > closed && panel > menu &&
               draw_frame(main, untimed).size() == menu,
           "the main menu opens the settings, and comes back from them");
    key("down");
    static_cast<void>(select());
    const std::vector<interface::Request> quitting = main.take_requests();
    expect(get_only_request<interface::Quit>(quitting) != nullptr,
           "the main menu can quit the game");
    key("up");
    static_cast<void>(select());
    static_cast<void>(draw_frame(main, untimed));
    toggle_menu();
    expect(draw_frame(main, untimed).size() == closed,
           "the button that opens the menu also closes it");
    interface::Facts begun_there = untimed;
    begun_there.may_leave = true;
    static_cast<void>(draw_frame(main, begun_there));
    toggle_menu();
    key("down");
    key("down");
    key("down");
    static_cast<void>(select());
    const std::vector<interface::Request> leaving = main.take_requests();
    expect(get_only_request<interface::LeaveGame>(leaving) != nullptr,
           "the game's menu can go back to the main menu, if the game started there");
    toggle_menu();
    interface::Facts at_menu = untimed;
    at_menu.menu = interface::Menu{.told = "", .busy = false, .address = ""};
    const std::size_t choices = draw_frame(main, at_menu).size();
    toggle_menu();
    expect(draw_frame(main, at_menu).size() == choices,
           "the game's menu does not open over the main menu");
    key("down");
    key("down");
    key("down");
    key("down");
    static_cast<void>(select());
    static_cast<void>(draw_frame(main, at_menu));
    const std::size_t set = draw_frame(main, at_menu).size();
    go_back();
    static_cast<void>(draw_frame(main, at_menu));
    expect(main.get_error().empty() && set != choices &&
               draw_frame(main, at_menu).size() == choices,
           "the game's menu opens the settings, and comes back from them");
}

// Character 7 holds some balls. It can use a gate.
class Holder : public interface::ObjectSource {
public:
    explicit Holder(std::vector<sim::ObjectId> held) : held_(std::move(held)) {}

    [[nodiscard]] interface::ObjectValue read_object(sim::ObjectId object,
                                                     std::string_view name) const override {
        if (name == "usable" && object == sim::ObjectId{7}) {
            return sim::ObjectId{9};
        }
        if (name == "kind") {
            return std::string(object == sim::ObjectId{9} ? "gate" : "ball");
        }
        return {};
    }
    [[nodiscard]] interface::ObjectValues read_values(sim::ObjectId /*object*/) const override {
        return {{"size", 2.0}, {"is_round", true}};
    }
    [[nodiscard]] std::vector<sim::ObjectId>
    find_held_objects(sim::ObjectId holder) const override {
        return holder == sim::ObjectId{7} ? held_ : std::vector<sim::ObjectId>();
    }

private:
    std::vector<sim::ObjectId> held_;
};

void check_inventory(text::Fonts& fonts, text::FaceId face) {
    interface::Host main(assets::find("interface"), "main", fonts, face);
    interface::Facts untimed;
    untimed.frame = 12;
    untimed.players = {{.character = 7}, {.character = 8}};
    const Holder empty({});
    const Holder full({{70}, {71}});
    const std::size_t readout = draw_frame(main, untimed, empty).size();
    const auto press = [&](const char* button) {
        static_cast<void>(main.handle_event({.kind = "pad_down", .name = button, .text = ""}));
    };
    // Returns whether the script asked for this of the object, for character 7.
    const auto has_asked = [&](const char* what, sim::ObjectId object) {
        static_cast<void>(main.take_requests());
        static_cast<void>(main.handle_event({.kind = "action", .name = "select", .text = ""}));
        const std::vector<interface::Request> requests = main.take_requests();
        const auto* asked = get_only_request<interface::CharacterRequest>(requests);
        return asked != nullptr && asked->character == sim::ObjectId{7} && asked->name == what &&
               asked->values.size() == 1 && asked->values.front().first == "object" &&
               std::get<sim::ObjectId>(asked->values.front().second) == object;
    };
    const auto toggle = [&](sim::ObjectId character) {
        return main.handle_event(
            {.kind = "action", .name = "toggle_inventory", .text = "", .character = character});
    };
    expect(!toggle({}) && !main.get_input_owner(), "a device without a player opens no inventory");
    expect(toggle({7}) && main.get_input_owner() == sim::ObjectId{7},
           "a player who opens their inventory has the interface to themselves");
    const std::size_t nothing = draw_frame(main, untimed, empty).size();
    expect(main.get_error().empty() && nothing > readout, "main.luau shows an empty inventory");
    static_cast<void>(draw_frame(main, untimed, full));
    expect(main.get_error().empty() && draw_frame(main, untimed, full).size() > nothing + 20,
           "the inventory lists each object, with its values");
    press("dpad_down");
    expect(has_asked("use", {70}), "the first object can be used");
    press("dpad_right");
    press("dpad_down");
    expect(has_asked("drop", {71}), "another object can be put down");
    expect(toggle({7}) && !main.get_input_owner() &&
               draw_frame(main, untimed, full).size() == readout,
           "the button that opens the inventory closes it");
    static_cast<void>(toggle({7}));
    untimed.players[0].is_map_open = true;
    expect(draw_frame(main, untimed, full).size() == readout && !main.get_input_owner() &&
               !toggle({7}),
           "the inventory closes when it cannot be open, and gives the interface back");
}

// Two balls: the first holds the second, which is in view.
class Balls : public interface::ObjectSource {
public:
    [[nodiscard]] interface::ObjectValue read_object(sim::ObjectId object,
                                                     std::string_view name) const override {
        if (name == "size") {
            return static_cast<double>(object.value) * 2.0;
        }
        return name == "owner" && object == sim::ObjectId{8}
                   ? interface::ObjectValue(sim::ObjectId{7})
                   : interface::ObjectValue();
    }
    [[nodiscard]] std::vector<interface::ObjectInView>
    find_objects_in_view(sim::ObjectId character, float reach, float /*aspect*/) const override {
        return {{.object = character + 1, .x = 0.5F, .y = 0.25F, .distance = reach}};
    }
};

// The scripts are in a folder of the game, beside those that they share with others.
void check_objects(const std::filesystem::path& game, text::Fonts& fonts, text::FaceId face) {
    std::error_code failed;
    std::filesystem::create_directories(game / "screen", failed);
    std::filesystem::create_directories(game / "kinds" / "shared", failed);
    const auto write_shared = [&](const char* times) {
        write(game / "kinds" / "shared" / "sizes.luau", std::string(R"(
local types = require("@sim")
return { measure = function(object: types.Object) return object.size * )") +
                                                            times + " end }");
    };
    write_shared("1");
    write(game / "screen" / "main.luau", R"(
local host = require("@host")
local sizes = require("@game/kinds/shared/sizes")
return {
    frame = function()
        local first = host.get_object(7)
        local seen = host.get_objects_in_view(first, 30)[1]
        assert(seen.object ~= first and seen.object.owner == first, "an object is the same each time")
        assert(seen.object.colour == nil and not seen.hidden, "a value that is not there is nil")
        host.fill(seen.x, seen.y, seen.x + seen.distance, seen.y + sizes.measure(seen.object), { 1, 1, 1 })
        host.add_style(first, seen.object, { tint = { 1, 0, 0, 0.5 } })
    end,
}
)");
    interface::Host host(game / "screen", "main", fonts, face);
    std::vector<render::Quad> drawn = draw_frame(host, {}, Balls());
    if (!host.get_error().empty()) {
        std::println("FAILED: {}", host.get_error());
    }
    expect(drawn.size() == 1 && drawn[0].left == 320.0F && drawn[0].top == 90.0F &&
               drawn[0].right == 350.0F && drawn[0].bottom == 106.0F,
           "scripts read objects and where they are, also through a script of another folder");
    // A second frame replaces the styles of the first.
    static_cast<void>(draw_frame(host, {}, Balls()));
    const std::vector<interface::StyledObject>& styled = host.get_styled_objects();
    const render::Rgba tint =
        styled.empty() ? render::Rgba() : styled[0].style.tint.value_or(render::Rgba());
    expect(styled.size() == 1 && styled[0].character == sim::ObjectId{7} &&
               styled[0].object == sim::ObjectId{8} && tint.r == 1.0F && tint.g == 0.0F &&
               tint.a == 0.5F,
           "a style is for one object, one player and one frame");
    write_shared("10");
    host.reload();
    drawn = draw_frame(host, {}, Balls());
    expect(drawn.size() == 1 && drawn[0].bottom == 250.0F,
           "reloading also reads the shared scripts again");
}

void check_settings(const std::filesystem::path& folder, text::Fonts& fonts, text::FaceId face) {
    const std::filesystem::path kept = folder / "kept";
    std::error_code failed;
    std::filesystem::create_directories(kept, failed);
    const std::filesystem::path file = kept / "settings.luau";
    settings::load(file);
    write(folder / "main.luau", R"(
local settings = require("@settings")
local found = nil
for _, section in settings.list() do
    if section.name == "shapes" then
        found = section
    end
end
assert(found and #found.settings == 4, "the section is listed, with its settings")
local size, shown, shape = found.settings[1], found.settings[2], found.settings[3]
assert(size.kind == "number" and size.value == 2.5 and size.min == 0 and size.max == 10, "a number")
assert(shown.kind == "boolean" and shown.value == true, "a boolean")
assert(shape.kind == "choice" and shape.names[2] == "square", "a choice")
local before = settings.count_changes()
assert(settings.set("shapes", "size", 4, false), "a number is set")
assert(settings.set("shapes", "shape", "square", true), "a choice is set, and kept")
local ok, why = settings.set("shapes", "size", 40, true)
assert(not ok and string.find(why, "from 0 to 10"), "a value out of range is refused")
assert(not settings.set("shapes", "colour", 1, true), "an unknown setting is refused")
assert(settings.count_changes() == before + 2, "changes count what was set")
assert(settings.set("shapes", "count", 7, true), "a number for the next start is set")
for _, section in settings.list() do
    for _, setting in section.settings do
        assert(setting.key ~= "count" or setting.value == 7, "it shows what was chosen")
    end
end
return { frame = function() end }
)");
    interface::Host host(folder, "main", fonts, face);
    draw_frame(host);
    if (!host.get_error().empty()) {
        std::println("FAILED: {}", host.get_error());
    }
    const std::string text = files::read(file).value_or("");
    expect(host.get_error().empty() && kSize.get() == 4.0F && kCount.get() == 2.0F &&
               kShape.get() == Shape::Square &&
               has_text(text, R"(shape = "square", -- default "round")") &&
               has_text(text, "-- size = 2.5,"),
           "scripts read and change the settings, and changes are written to the file");
    settings::load(std::nullopt);
}

void check_toolkit(const std::filesystem::path& folder, text::Fonts& fonts, text::FaceId face) {
    std::error_code failed;
    for (const std::filesystem::path& from :
         {assets::find("interface"), std::filesystem::path("checks/interface")}) {
        for (const auto& entry : std::filesystem::directory_iterator(from, failed)) {
            std::filesystem::copy_file(entry.path(), folder / entry.path().filename(),
                                       std::filesystem::copy_options::overwrite_existing, failed);
        }
    }
    interface::Host host(folder, "ui_check", fonts, face);
    const std::vector<render::Quad> drawn = draw_frame(host);
    if (!host.get_error().empty()) {
        std::println("FAILED: {}", host.get_error());
    }
    expect(host.get_error().empty(), "the toolkit's checks in ui_check.luau pass");
    expect(drawn.size() == 2 && drawn[0].color.g == 1.0F && drawn[1].color.r == 1.0F,
           "a window at a higher level is drawn over one that opened later");
}

int run() {
    // The host reports the errors made here on stderr, which is expected.
    if (std::freopen("/dev/null", "w", stderr) == nullptr) {
        std::println("ersatsz-interfacecheck: the errors about scripts above are expected");
    }
    text::Fonts fonts;
    const std::optional<text::FaceId> face = fonts.add(fonts::kNotoSans);
    if (!face) {
        std::println("FAILED: Noto Sans could not be read");
        return 1;
    }
    check::Folder folder("interfacecheck");
    check_drawing(folder.get_path(), fonts, *face);
    folder.clear();
    check_toolkit(folder.get_path(), fonts, *face);
    folder.clear();
    check_settings(folder.get_path(), fonts, *face);
    folder.clear();
    check_objects(folder.get_path(), fonts, *face);
    check_own(fonts, *face);
    check_menus(fonts, *face);
    check_inventory(fonts, *face);
    return check::print_summary("ersatsz-interfacecheck");
}

} // namespace

int main() {
    return check::run_checks(run);
}
