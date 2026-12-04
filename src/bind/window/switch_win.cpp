#include "switch_win.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <windows.h>

#include "bind/bindinglist.hpp"
#include "bind/mouse/hinter.hpp"
#include "bind/mouse/jump_actwin.hpp"
#include "bind/window/winutil.hpp"
#include "core/background.hpp"
#include "core/entry.hpp"
#include "core/hintassign.hpp"
#include "core/inputgate.hpp"
#include "core/inputhub.hpp"
#include "core/mode.hpp"
#include "core/settable.hpp"
#include "opt/optionlist.hpp"
#include "opt/uiacachebuild.hpp"
#include "opt/vcmdline.hpp"
#include "util/def.hpp"
#include "util/keystroke_repeater.hpp"
#include "util/screen_metrics.hpp"
#include "util/winwrap.hpp"

namespace {
    BOOL CALLBACK collect_windows(HWND hwnd, LPARAM data) noexcept {
        auto& windows = *reinterpret_cast<std::vector<HWND>*>(data) ;
        try {
            windows.push_back(hwnd) ;
        }
        catch(const std::bad_alloc&) {
            return FALSE ;
        }
        return TRUE ;
    }
}

namespace vind
{
    namespace bind
    {
        struct SwitchWindow::Impl {
            core::Background bg_ ;

            explicit Impl()
            : bg_(opt::search_options(
                    opt::AsyncUIACacheBuilder().name(),
                    opt::VCmdLine().name()
              ))
            {}
        } ;

        //SwitchWindow
        SwitchWindow::SwitchWindow()
        : BindedFuncFlex("switch_window", SystemCall::ABORT_SEQUENCE),
          pimpl(std::make_unique<Impl>())
        {}
        SwitchWindow::~SwitchWindow() noexcept                = default ;
        SwitchWindow::SwitchWindow(SwitchWindow&&)            = default ;
        SwitchWindow& SwitchWindow::operator=(SwitchWindow&&) = default ;

        SystemCall SwitchWindow::sprocess(
                std::uint16_t UNUSED(count),
                const std::string& UNUSED(args)) {
            auto& igate = core::InputGate::get_instance() ;
            auto& ihub = core::InputHub::get_instance() ;

            core::InstantKeyAbsorber ika ;

            core::ScopedKey alt(KEYCODE_LALT) ;
            alt.press() ;
            igate.release_virtually(KEYCODE_LALT) ;
            igate.pushup(KEYCODE_TAB) ;

            // Wait until the switching control is shown.
            Sleep(200) ;

            auto mode = core::get_global_mode() ;

            while(true) {
                if(!pimpl->bg_.update()) {
                    continue ;
                }

                // Queued commands belong to the caller, not the Alt+Tab picker.
                core::CmdUnit::SPtr input ;
                std::uint16_t count ;
                if(!ihub.get_typed_input(input, count, mode, false)) {
                    continue ;
                }
                if(input->is_containing(KEYCODE_ESC)) {
                    igate.release_virtually(KEYCODE_ESC) ;
                    igate.pushup(KEYCODE_ESC) ;
                    return SystemCall::ABORT_SEQUENCE ;
                }
                if(input->is_containing(KEYCODE_ENTER)) {
                    break ;
                }
                if(input->is_containing(KEYCODE_H)) {
                    igate.pushup(KEYCODE_LEFT) ;
                }
                if(input->is_containing(KEYCODE_L)) {
                    igate.pushup(KEYCODE_RIGHT) ;
                }
            }

            igate.release_virtually(KEYCODE_ENTER) ;
            alt.release() ;

            //jump cursor to a selected window after releasing alt and tab.
            Sleep(50) ; //send select-message to OS(wait)
            JumpToActiveWindow::sprocess(1, "") ;

            return SystemCall::SUCCEEDED ;
        }

        struct HintWindow::Impl {
            Hinter hinter_ ;

            Impl()
            : hinter_(opt::search_options(opt::VCmdLine().name()))
            {}
        } ;

        HintWindow::HintWindow()
        : BindedFuncFlex("hint_window", SystemCall::ABORT_SEQUENCE),
          pimpl(std::make_unique<Impl>())
        {}

        HintWindow::~HintWindow() noexcept = default ;

        SystemCall HintWindow::sprocess(
                std::uint16_t UNUSED(count), const std::string& UNUSED(args)) {
            std::vector<HWND> windows ;
            if(!EnumWindows(collect_windows, reinterpret_cast<LPARAM>(&windows))) {
                throw RUNTIME_EXCEPT("Could not enumerate windows.") ;
            }

            std::vector<HWND> targets ;
            std::vector<std::string> titles ;
            for(auto hwnd : windows) {
                if(!is_visible_hwnd(hwnd) || (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
                    continue ;
                }
                std::array<wchar_t, 33> title{} ;
                auto length = GetWindowTextW(hwnd, title.data(), static_cast<int>(title.size())) ;
                if(length > 0) {
                    titles.push_back(util::ws_to_s(std::wstring(title.data(), length))) ;
                    targets.push_back(hwnd) ;
                }
            }
            if(targets.empty()) {
                return SystemCall::ABORT_SEQUENCE ;
            }

            auto foreground = util::get_foreground_window() ;
            util::MonitorInfo monitor ;
            util::get_monitor_metrics(foreground, monitor) ;
            auto scale = util::get_monitor_scale(foreground) ;
            const auto row_height = (std::max)(24, static_cast<int>(28 * scale)) ;
            const auto column_width = (std::max)(360, static_cast<int>(540 * scale)) ;
            const auto& work = monitor.work_rect ;
            const auto rows = (std::max)(1L, (work.height() - row_height) / row_height) ;
            const auto columns = (std::max)(1L, (work.width() - 16) / column_width) ;
            if(targets.size() > static_cast<std::size_t>(rows * columns)) {
                throw RUNTIME_EXCEPT("The window picker has more candidates than fit on this monitor.") ;
            }

            auto& settings = core::SetTable::get_instance() ;
            std::vector<core::Hint> hints ;
            std::vector<std::string> labels ;
            core::assign_identifier_hints(targets.size(), hints, labels,
                settings.get("hintkeys").get<std::string>(), settings.get("mouseless").get<bool>()) ;

            std::vector<util::Point2D> points ;
            std::vector<core::CmdMatcher> matchers ;
            for(std::size_t index = 0 ; index < targets.size() ; ++index) {
                labels[index] += "  " + titles[index] ;
                auto row = static_cast<int>(index % rows) ;
                auto column = static_cast<int>(index / rows) ;
                points.emplace_back(work.left() + 16 + column * column_width,
                                    work.top() + row_height + row * row_height) ;
                std::vector<core::CmdUnit::SPtr> command ;
                for(auto key : hints[index]) {
                    command.push_back(std::make_shared<core::CmdUnit>(key)) ;
                }
                matchers.emplace_back(std::move(command)) ;
            }

            pimpl->hinter_.set_style("ffffff", "202020", 15, 600, "Segoe UI") ;
            auto selected = pimpl->hinter_.start_matching(points, labels, matchers) ;
            if(!selected || !is_visible_hwnd(targets[*selected])) {
                return SystemCall::ABORT_SEQUENCE ;
            }
            auto target = targets[*selected] ;
            if(util::get_foreground_window() != target) {
                util::set_foreground_window(target) ;
            }
            if(util::get_foreground_window() != target) {
                return SystemCall::ABORT_SEQUENCE ;
            }
            Hinter::finish_selection() ;
            return SystemCall::SUCCEEDED ;
        }
    }
}
