#include "bind/bindinglist.hpp"
#include "bind/mouse/hinter.hpp"
#include "bind/syscmd/source.hpp"
#include "core/cmdunit.hpp"
#include "core/cmdparser.hpp"
#include "core/entry.hpp"
#include "core/inputgate.hpp"
#include "core/inputhub.hpp"
#include "core/mapsolver.hpp"
#include "core/path.hpp"
#include "core/settable.hpp"
#include "util/point2d.hpp"

#include <atomic>
#include <array>
#include <deque>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <windows.h>

using namespace vind ;

namespace {
    struct Scenario {
        std::string command = "<easyclick><click_left>" ;
        std::deque<unsigned char> keys ;
        int target_count = 3 ;
        int click = 0 ;
        bool provider_error = false ;
        bool send_f15 = false ;
    } ;

    Scenario scenario ;
    int cursor_x = 20 ;
    std::vector<int> mouse_events ;
    std::vector<int> click_positions ;
    std::array<bool, 256> keyboard_state{} ;
    std::atomic<int> restored_labels = 0 ;
    int refreshes = 0 ;
    int scans = 0 ;
    bool latin_layout = true ;
    bool f15_passed = false ;

    Scenario make_scenario(const std::string& name) {
        Scenario result ;
        if(name == "profile-navigation" || name == "profile-return-insert" || name == "profile-f15-hint") {
            result.keys = {KEYCODE_S} ;
            result.click = MOUSEEVENTF_LEFTDOWN ;
            result.send_f15 = name == "profile-f15-hint" ;
        }
        else if(name == "profile-f-cancel" || name == "profile-i-cancel") {
            result.keys = {name == "profile-f-cancel" ? KEYCODE_F : KEYCODE_I} ;
        }
        else if(name == "selected" || name == "atomic-left" || name == "atomic-right") {
            result.keys = {KEYCODE_A, KEYCODE_B} ;
            result.click = name == "atomic-right" ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN ;
            if(name != "selected") {
                result.command = name == "atomic-right" ? "<easyclick_right>" : "<easyclick_left>" ;
            }
        }
        else if(name == "backtrack") {
            result.keys = {KEYCODE_A, KEYCODE_BKSPACE, KEYCODE_B, KEYCODE_A} ;
            result.click = MOUSEEVENTF_LEFTDOWN ;
        }
        else if(name == "no-targets" || name == "uia-error") {
            result.target_count = 0 ;
            result.provider_error = name == "uia-error" ;
        }
        else {
            result.keys = {KEYCODE_ESC} ;
            if(name == "empty-backspace") result.keys = {KEYCODE_BKSPACE} ;
            if(name == "invalid") result.keys = {KEYCODE_Z} ;
            if(name == "enter") result.keys = {KEYCODE_ENTER} ;
            if(name == "window-escape") result.command.insert(0, "<switch_window>") ;
            if(name == "all-escape") result.command = "<easyclick_all><click_left>" ;
            if(name == "grid-escape") result.command = "<gridmove><click_left>" ;
            if(name == "queue-cli-deferred") result.command = "<easyclick><f12><click_left>" ;
        }
        return result ;
    }

    bool hook_passes(unsigned char code, bool pressed, bool injected=false) {
        KBDLLHOOKSTRUCT key{} ;
        key.vkCode = code ;
        key.flags = injected ? LLKHF_INJECTED : 0 ;
        const auto msg = pressed ? WM_KEYDOWN : WM_KEYUP ;
        return core::InputGate::hook_proc(HC_ACTION, msg, reinterpret_cast<LPARAM>(&key)) == 0 ;
    }

    bool check_shortcuts() {
        auto& gate = core::InputGate::get_instance() ;
        gate.absorb() ;
        if(!hook_passes(VK_CAPITAL, true) || !hook_passes(VK_CAPITAL, false)
                || !hook_passes(KEYCODE_RCTRL, true) || !hook_passes(KEYCODE_RCTRL, false)
                || !hook_passes(KEYCODE_RWIN, true) || !hook_passes(KEYCODE_RWIN, false)
                || !hook_passes(KEYCODE_LALT, true, true)
                || !hook_passes(KEYCODE_LSHIFT, true, true)
                || !hook_passes(KEYCODE_LSHIFT, false, true)
                || !hook_passes(KEYCODE_LALT, false, true)
                || !hook_passes(KEYCODE_LCTRL, true, true)) {
            return false ;
        }
        const auto passes_chord_key = [&gate](auto key) {
            return hook_passes(key, true) && !gate.is_pressed(key) && hook_passes(key, false) ;
        } ;
        if(!passes_chord_key(KEYCODE_SPACE) || !passes_chord_key(KEYCODE_E)
                || !hook_passes(KEYCODE_LALT, true)) {
            return false ;
        }
        for(auto key : {KEYCODE_SPACE, KEYCODE_E, KEYCODE_F, KEYCODE_1, KEYCODE_2, KEYCODE_3}) {
            if(!passes_chord_key(key)) {
                return false ;
            }
        }
        return hook_passes(KEYCODE_LALT, false)
            && hook_passes(KEYCODE_LCTRL, false, true)
            && hook_passes(KEYCODE_LSHIFT, true)
            && hook_passes(KEYCODE_LCTRL, true)
            && passes_chord_key(KEYCODE_T)
            && hook_passes(KEYCODE_LALT, true)
            && hook_passes(KEYCODE_T, true)
            && hook_passes(KEYCODE_LALT, false)
            && hook_passes(KEYCODE_LCTRL, false)
            && hook_passes(KEYCODE_LSHIFT, false)
            && hook_passes(KEYCODE_T, false)
            && hook_passes(KEYCODE_F15, true, true)
            && hook_passes(KEYCODE_F15, false, true)
            && !gate.is_pressed(KEYCODE_F15)
            && !hook_passes(KEYCODE_F, true)
            && gate.is_pressed(KEYCODE_F)
            && !hook_passes(KEYCODE_F, false)
            && !gate.is_pressed(KEYCODE_F) ;
    }

    bool check_profile_motion(core::MapSolver& solver) {
        const core::CmdUnit lower_g{KEYCODE_G} ;
        const core::CmdUnit upper_g{KEYCODE_SHIFT, KEYCODE_G} ;
        if(!solver.map_command_from(lower_g).empty()
                || !hook_passes(KEYCODE_F15, true, true)
                || !hook_passes(KEYCODE_F15, false, true)) {
            return false ;
        }
        auto beginning = solver.map_command_from(lower_g) ;
        auto end = solver.map_command_from(upper_g) ;
        auto window = solver.map_command_from(core::CmdUnit{KEYCODE_S}) ;
        auto window_command = bind::search_func(std::string("hint_window")) ;
        return beginning.size() == 1 && end.size() == 1 && window.size() == 1
            && std::dynamic_pointer_cast<core::ExternalCmdUnit>(beginning.front())
            && *beginning.front() == core::CmdUnitSet{KEYCODE_CTRL, KEYCODE_HOME}
            && std::dynamic_pointer_cast<core::ExternalCmdUnit>(end.front())
            && *end.front() == core::CmdUnitSet{KEYCODE_CTRL, KEYCODE_END}
            && window.front()->id() == window_command->id() ;
    }

    bool check_modifier_release() {
        auto& gate = core::InputGate::get_instance() ;
        for(auto modifier : {KEYCODE_LCTRL, KEYCODE_RCTRL, KEYCODE_LALT, KEYCODE_RWIN}) {
            if(!hook_passes(modifier, true) || !hook_passes(modifier, false, true)
                    || !hook_passes(modifier, true, true)
                    || !hook_passes(KEYCODE_E, true) || gate.is_pressed(KEYCODE_E)
                    || !hook_passes(modifier, false) || !hook_passes(KEYCODE_E, false)
                    || !hook_passes(KEYCODE_F15, true, true)
                    || !hook_passes(KEYCODE_F15, false, true)) {
                std::cout << "Modifier chord did not pass for VK " << static_cast<int>(modifier) << '\n' ;
                return false ;
            }
            if(hook_passes(KEYCODE_F, true) || !gate.is_pressed(KEYCODE_F)
                    || hook_passes(KEYCODE_F, false) || gate.is_pressed(KEYCODE_F)) {
                std::cout << "Navigation key still passed after physical release of VK "
                    << static_cast<int>(modifier) << '\n' ;
                return false ;
            }
        }
        return true ;
    }
}

bool fixture_scan_targets(std::vector<bind::HintTarget>& targets) {
    ++scans ;
    if(scenario.provider_error) {
        throw std::runtime_error("fixture UI Automation failure") ;
    }
    for(int i = 0 ; i < scenario.target_count ; ++i) {
        targets.emplace_back(bind::HintTarget{
            nullptr,
            0,
            0,
            util::SmartElement{},
            util::Box2D(),
            util::Point2D(100 + i, 200)}) ;
    }
    return !targets.empty() ;
}

bool fixture_key(core::CmdUnit::SPtr& input, std::uint16_t& count) {
    if(!core::InputGate::get_instance().is_absorbed() || scenario.keys.empty()) {
        return false ;
    }
    if(scenario.send_f15) {
        auto& gate = core::InputGate::get_instance() ;
        f15_passed = hook_passes(KEYCODE_F15, true, true)
            && hook_passes(KEYCODE_F15, false, true) && !gate.is_pressed(KEYCODE_F15) ;
        scenario.send_f15 = false ;
    }
    Sleep(45) ;
    input = std::make_shared<core::CmdUnit>(core::CmdUnitSet{scenario.keys.front()}) ;
    scenario.keys.pop_front() ;
    count = 1 ;
    return true ;
}

bool fixture_move(int x, int) {
    cursor_x = x ;
    return true ;
}

bool fixture_refresh() {
    ++refreshes ;
    return true ;
}

void fixture_draw(const std::string& label) {
    if(label == " BA ") {
        ++restored_labels ;
    }
}

SHORT fixture_key_scan(WCHAR character) {
    if(character >= L'a' && character <= L'z') {
        return latin_layout ? static_cast<SHORT>(character - L'a' + L'A') : -1 ;
    }
    if(character >= L'A' && character <= L'Z') {
        return latin_layout ? static_cast<SHORT>(0x100 | character) : -1 ;
    }
    return VkKeyScanW(character) ;
}

UINT fixture_send(UINT count, LPINPUT events, int) {
    for(UINT i = 0 ; i < count ; ++i) {
        if(events[i].type == INPUT_MOUSE) {
            mouse_events.push_back(static_cast<int>(events[i].mi.dwFlags)) ;
            click_positions.push_back(cursor_x) ;
        }
        else if(events[i].type == INPUT_KEYBOARD && events[i].ki.wVk < keyboard_state.size()) {
            keyboard_state[events[i].ki.wVk] = (events[i].ki.dwFlags & KEYEVENTF_KEYUP) == 0 ;
        }
    }
    return count ;
}

short fixture_async_key(int key) {
    return keyboard_state.at(key) ? static_cast<short>(0x8000) : 0 ;
}

int main(int argc, char** argv) {
    const std::string name = argc == 2 ? argv[1] : "" ;
    scenario = make_scenario(name) ;
    const auto profile = name.compare(0, 8, "profile-") == 0 ;
    bind::all_global_binded_funcs() ;
    auto& gate = core::InputGate::get_instance() ;
    gate.unabsorb() ;
    auto& settings = core::SetTable::get_instance() ;
    settings.set("hintkeys", "ab") ;
    settings.set("showcmd", false) ;
    const auto mapping_name = "win-vind-hint-fixture-" + std::to_string(GetCurrentProcessId()) ;
    core::VindEntry entry([] {}, mapping_name) ;
    auto& hub = core::InputHub::get_instance() ;

    if(profile) {
        latin_layout = false ;
        settings.set("mouseless_hint_insert", name == "profile-return-insert") ;
        std::ofstream(core::RC()) << "version mouseless\n" ;
        bind::Source::sprocess(1, "") ;
        gate.enable_mouseless(settings.get("mouseless").get<bool>()) ;
        if(!gate.mouseless_enabled() || !hook_passes(KEYCODE_F, true)
                || !hook_passes(KEYCODE_F, false)) {
            std::cout << "FAIL " << name << ": did not load profile in Insert\n" ;
            return 1 ;
        }
        if(name == "profile-shortcuts") {
            const auto passed = check_shortcuts() ;
            std::cout << (passed ? "PASS " : "FAIL ") << name << '\n' ;
            return passed ? 0 : 1 ;
        }
        hub.do_typing(std::make_shared<core::CmdUnit>(core::CmdUnitSet{KEYCODE_SCROLL})) ;
        entry.update() ;
        if(core::get_global_mode() != core::Mode::GUI_NORMAL) {
            std::cout << "FAIL " << name << ": ScrollLock did not enter Navigation\n" ;
            return 1 ;
        }
        if(name == "profile-modifier-release") {
            const auto passed = check_modifier_release() ;
            std::cout << (passed ? "PASS " : "FAIL ") << name << '\n' ;
            return passed ? 0 : 1 ;
        }
        if(name == "profile-motion") {
            auto passed = check_profile_motion(*hub.get_solver(core::Mode::GUI_NORMAL)) ;
            hub.do_typing(std::make_shared<core::CmdUnit>(core::CmdUnitSet{KEYCODE_G})) ;
            hub.do_typing(std::make_shared<core::CmdUnit>(core::CmdUnitSet{KEYCODE_ESC})) ;
            entry.update() ;
            passed = passed && core::get_global_mode() == core::Mode::INSERT && !gate.is_absorbed() ;
            std::cout << (passed ? "PASS " : "FAIL ") << name << '\n' ;
            return passed ? 0 : 1 ;
        }
        hub.do_typing(std::make_shared<core::CmdUnit>(core::CmdUnitSet{KEYCODE_F})) ;
    }

    if(name == "grid-escape") {
        bind::search_func(std::string("gridmove"))->reconstruct() ;
    }

    if(name == "mapped-escape" || name == "queue-mapped-independent") {
        hub.add_noremap("<f12>", scenario.command, core::Mode::INSERT) ;
        if(name == "queue-mapped-independent") {
            hub.add_noremap("<f11>", "<click_right><click_left>", core::Mode::INSERT) ;
        }
        hub.apply_mapping(core::Mode::INSERT) ;
        hub.do_typing(std::make_shared<core::CmdUnit>(core::CmdUnitSet{KEYCODE_F12})) ;
        if(name == "queue-mapped-independent") {
            hub.do_typing(std::make_shared<core::CmdUnit>(core::CmdUnitSet{KEYCODE_F11})) ;
        }
    }
    else if(!profile) {
        if(name == "queue-independent" || name == "queue-cli-deferred") {
            for(const auto& command : core::parse_command("<click_right>")) {
                hub.enqueue(command, 1) ;
            }
            if(name == "queue-cli-deferred") {
                hub.add_noremap("<f12>", "<click_left>", core::Mode::INSERT) ;
                hub.apply_mapping(core::Mode::INSERT) ;
            }
        }
        core::VindEntry client([] {}, mapping_name) ;
        client.send_command_request(scenario.command) ;
    }
    entry.update() ;

    if(name == "queue-mapped-independent") {
        const std::vector<int> expected{MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_RIGHTUP,
                                        MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP} ;
        const bool passed = mouse_events == expected
            && click_positions == std::vector<int>{20, 20, 20, 20} && scenario.keys.empty() ;
        std::cout << (passed ? "PASS " : "FAIL ") << name
            << ": expected independent right and left clicks, observed "
            << mouse_events.size() << " mouse events\n" ;
        return passed ? 0 : 1 ;
    }

    if(name == "queue-independent" || name == "queue-cli-deferred") {
        const bool passed = mouse_events == std::vector<int>{MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_RIGHTUP}
            && click_positions == std::vector<int>{20, 20} && scenario.keys.empty() ;
        std::cout << (passed ? "PASS " : "FAIL ") << name
            << ": expected exactly one independently queued right click at x=20"
            << ", observed " << mouse_events.size() << " mouse events\n" ;
        return passed ? 0 : 1 ;
    }

    if(name == "retry") {
        if(!mouse_events.empty()) {
            std::cout << "FAIL retry: cancellation clicked at " << cursor_x << '\n' ;
            return 1 ;
        }
        scenario = make_scenario("selected") ;
        core::VindEntry client([] {}, mapping_name) ;
        client.send_command_request(scenario.command) ;
        Sleep(1050) ;
        entry.update() ;
    }

    const int expected_x = name == "backtrack" ? 102 : 101 ;
    const std::vector<int> expected_events = scenario.click
        ? std::vector<int>{scenario.click, scenario.click << 1}
        : std::vector<int>{} ;
    const std::vector<int> expected_positions = scenario.click
        ? std::vector<int>{expected_x, expected_x}
        : std::vector<int>{} ;
    const auto expected_refreshes = name == "backtrack" ? 4 : (scenario.target_count ? 1 : 0) ;
    const auto navigation = profile && name != "profile-i-cancel" && name != "profile-return-insert" ;
    const auto mode = navigation ? core::Mode::GUI_NORMAL : core::Mode::INSERT ;
    const bool passed = mouse_events == expected_events && click_positions == expected_positions
        && gate.is_absorbed() == navigation && core::get_global_mode() == mode
        && (name == "window-escape" || refreshes >= expected_refreshes)
        && (name != "backtrack" || restored_labels == 2)
        && (name != "window-escape" || (scans == 0 && !keyboard_state[KEYCODE_LALT]))
        && (name != "profile-f15-hint" || f15_passed)
        && scenario.keys.empty() ;
    std::cout << (passed ? "PASS " : "FAIL ") << name
        << " mouse events=" << mouse_events.size() << " cursor-x=" << cursor_x
        << " refreshes=" << refreshes << " restored-label frames=" << restored_labels
        << " remaining absorption=" << gate.is_absorbed() << '\n' ;
    return passed ? 0 : 1 ;
}
