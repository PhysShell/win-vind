#include "bind/bindinglist.hpp"
#include "core/cmdunit.hpp"
#include "core/entry.hpp"
#include "core/inputgate.hpp"
#include "core/inputhub.hpp"
#include "core/settable.hpp"
#include "util/point2d.hpp"

#include <atomic>
#include <array>
#include <deque>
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
    } ;

    Scenario scenario ;
    int cursor_x = 20 ;
    std::vector<int> mouse_events ;
    std::vector<int> click_positions ;
    std::array<bool, 256> keyboard_state{} ;
    std::atomic<int> restored_labels = 0 ;
    int refreshes = 0 ;
    int scans = 0 ;

    Scenario make_scenario(const std::string& name) {
        Scenario result ;
        if(name == "selected" || name == "atomic-left" || name == "atomic-right") {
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
        }
        return result ;
    }
}

bool fixture_scan(std::vector<util::Point2D>& points) {
    ++scans ;
    if(scenario.provider_error) {
        throw std::runtime_error("fixture UI Automation failure") ;
    }
    for(int i = 0 ; i < scenario.target_count ; ++i) {
        points.emplace_back(100 + i, 200) ;
    }
    return !points.empty() ;
}

bool fixture_key(core::CmdUnit::SPtr& input, std::uint16_t& count) {
    if(!core::InputGate::get_instance().is_absorbed() || scenario.keys.empty()) {
        return false ;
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
        return static_cast<SHORT>(character - L'a' + L'A') ;
    }
    if(character >= L'A' && character <= L'Z') {
        return static_cast<SHORT>(0x100 | character) ;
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
    bind::all_global_binded_funcs() ;
    auto& gate = core::InputGate::get_instance() ;
    gate.unabsorb() ;
    auto& settings = core::SetTable::get_instance() ;
    settings.set("hintkeys", "ab") ;
    settings.set("showcmd", false) ;
    const auto mapping_name = "win-vind-hint-fixture-" + std::to_string(GetCurrentProcessId()) ;
    core::VindEntry entry([] {}, mapping_name) ;

    if(name == "grid-escape") {
        bind::search_func(std::string("gridmove"))->reconstruct() ;
    }

    if(name == "mapped-escape") {
        auto& hub = core::InputHub::get_instance() ;
        hub.add_noremap("<f12>", scenario.command, core::Mode::INSERT) ;
        hub.apply_mapping(core::Mode::INSERT) ;
        hub.do_typing(std::make_shared<core::CmdUnit>(core::CmdUnitSet{KEYCODE_F12})) ;
    }
    else {
        core::VindEntry client([] {}, mapping_name) ;
        client.send_command_request(scenario.command) ;
    }
    entry.update() ;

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
    const bool passed = mouse_events == expected_events && click_positions == expected_positions
        && !gate.is_absorbed() && (name == "window-escape" || refreshes >= expected_refreshes)
        && (name != "backtrack" || restored_labels >= 2)
        && (name != "window-escape" || (scans == 0 && !keyboard_state[KEYCODE_LALT]))
        && scenario.keys.empty() ;
    std::cout << (passed ? "PASS " : "FAIL ") << name
        << " mouse events=" << mouse_events.size() << " cursor-x=" << cursor_x
        << " refreshes=" << refreshes << " restored-label frames=" << restored_labels
        << " remaining absorption=" << gate.is_absorbed() << '\n' ;
    return passed ? 0 : 1 ;
}
