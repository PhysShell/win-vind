#include "easyclick.hpp"

#include "hinter.hpp"

#include "util/container.hpp"
#include "util/cuia.hpp"
#include "util/point2d.hpp"
#include "util/rect.hpp"
#include "util/uiwalker.hpp"
#include "util/winwrap.hpp"

#include "core/cmdmatcher.hpp"
#include "core/cmdunit.hpp"
#include "core/hintassign.hpp"
#include "core/inputgate.hpp"
#include "core/settable.hpp"

#include "opt/optionlist.hpp"
#include "opt/uiacachebuild.hpp"
#include "opt/vcmdline.hpp"

#include "../window/winutil.hpp"

#include <algorithm>
#include <string>
#include <vector>


namespace
{
    using namespace vind ;

    struct ProcessScanInfo {
        DWORD pid ;
        std::vector<bind::HintTarget>& targets ;
    } ;

    BOOL CALLBACK ScanCenterPoint(HWND hwnd, LPARAM lparam) {
        auto targets = reinterpret_cast<std::vector<bind::HintTarget>*>(lparam) ;

        if(!IsWindowVisible(hwnd)) {
            return TRUE ;
        }
        if(!IsWindowEnabled(hwnd)) {
            return TRUE ;
        }

        //also register the position of the other thread window's title bar.
        RECT rect ;
        if(!GetWindowRect(hwnd, &rect)) {
            return TRUE ;
        }

        if(util::width(rect) == 0 || util::height(rect) == 0) {
            return TRUE ;
        }
        if(rect.left < 0 || rect.top < 0 || rect.right < 0 || rect.bottom < 0) {
            return TRUE ;
        }

        auto root = GetAncestor(hwnd, GA_ROOT) ;
        if(!root) {
            return TRUE ;
        }

        DWORD process_id = 0 ;
        auto thread_id = GetWindowThreadProcessId(root, &process_id) ;
        util::SmartElement element ;
        try {
            element = util::CUIA::get_instance().get_root_element(root) ;
        }
        catch(...) {
            // A window without a UI Automation identity cannot be safely replayed.
            return TRUE ;
        }

        targets->emplace_back(bind::HintTarget{
            root,
            process_id,
            thread_id,
            std::move(element),
            util::Box2D(rect),
            util::Point2D(util::center_x(rect), util::center_y(rect))}) ;
        return TRUE ;
    }

    BOOL CALLBACK EnumerateAllThread(HWND hwnd, LPARAM lparam) {
        auto psinfo = reinterpret_cast<ProcessScanInfo*>(lparam) ;

        DWORD procid = 0 ;
        auto thid = GetWindowThreadProcessId(hwnd, &procid) ;

        if(procid == psinfo->pid) {
            //enumerate all threads owned by the parent process.
            EnumThreadWindows(
                thid, ScanCenterPoint,
                reinterpret_cast<LPARAM>(&(psinfo->targets))) ;
        }

        return TRUE ;
    }

    struct UIScanner : public util::UIWalker {
        UIScanner()
        : UIWalker(UIA_IsKeyboardFocusablePropertyId)
        {
            enable_fullcontrol() ;
        }

        bool filter_element(const util::SmartElement& elem) override {
            BOOL flag ;
            if(util::is_failed(elem->get_CachedIsKeyboardFocusable(&flag))) {
                throw RUNTIME_EXCEPT("Could not get the keyboard focusable flag.") ;
            }
            return flag == TRUE ;
        }
    } ;

    bool scan_ui_objects(
            HWND hwnd,
            util::UIWalker& scanner,
            std::vector<bind::HintTarget>& targets) {

        auto root_rect = util::get_window_rect(hwnd) ;
        std::vector<util::SmartElement> elements ;

        auto& settable = core::SetTable::get_instance() ;
        if(settable.get("uiacachebuild").get<bool>()) {
            auto root_elem = opt::AsyncUIACacheBuilder::get_root_element(hwnd) ;
            scanner.scan(root_elem, elements) ;
        }
        else {
            scanner.scan(hwnd, elements) ;
        }

        const auto initial_count = targets.size() ;
        auto root = GetAncestor(hwnd, GA_ROOT) ;
        if(!root) {
            return false ;
        }

        DWORD process_id = 0 ;
        auto thread_id = GetWindowThreadProcessId(root, &process_id) ;
        for(auto& elem : elements) {
            RECT rect ;
            if(util::is_failed(elem->get_CachedBoundingRectangle(&rect))) {
                throw RUNTIME_EXCEPT("Could not get a rectangle of a element.") ;
            }

            if(util::width(rect) > 0 && util::height(rect) > 0
                    && !util::is_offscreen(elem) && util::is_fully_in_range(rect, root_rect)) {
                targets.emplace_back(bind::HintTarget{
                    root,
                    process_id,
                    thread_id,
                    elem,
                    util::Box2D(rect),
                    util::Point2D(util::center_x(rect), util::center_y(rect))}) ;
            }
        }
        if(targets.size() == initial_count) {
            return false ;
        }

        // Legacy hints also include window centers from the same process.
        DWORD procid = 0 ;
        if(!settable.get("mouseless").get<bool>() && GetWindowThreadProcessId(hwnd, &procid)) {
            ProcessScanInfo psinfo{procid, targets} ;
            if(!EnumWindows(EnumerateAllThread, reinterpret_cast<LPARAM>(&psinfo))) {
                throw RUNTIME_EXCEPT("Failed to scan for threads in the same process.") ;
            }
        }

        std::sort(targets.begin(), targets.end(), [](const auto& lhs, const auto& rhs) {
            return lhs.click_point < rhs.click_point ;
        }) ;
        targets.erase(std::unique(targets.begin(), targets.end(), [](const auto& lhs, const auto& rhs) {
            return lhs.click_point == rhs.click_point ;
        }), targets.end()) ;
        return true ;
    }

    std::vector<util::Point2D> get_points(
            const std::vector<bind::HintTarget>& targets) {
        std::vector<util::Point2D> points ;
        points.reserve(targets.size()) ;
        for(const auto& target : targets) {
            points.push_back(target.click_point) ;
        }
        return points ;
    }
}


namespace vind
{

    namespace bind
    {
        struct EasyClick::Impl {
            Hinter hinter_ ;
            UIScanner scanner_ ;
            HintClick click_ ;

            explicit Impl(HintClick click)
            : hinter_(opt::search_options(
                opt::AsyncUIACacheBuilder().name(),
                opt::VCmdLine().name())),
              scanner_(),
              click_(click)
            {}
        } ;

        EasyClick::EasyClick(const char* name, HintClick click)
        : BindedFuncFlex(name, SystemCall::ABORT_SEQUENCE),
          pimpl(std::make_unique<Impl>(click))
        {
            opt::AsyncUIACacheBuilder::register_properties(
                    pimpl->scanner_.get_properties()) ;
        }

        EasyClick::~EasyClick() noexcept = default ;
        EasyClick::EasyClick(EasyClick&&) = default ;
        EasyClick& EasyClick::operator=(EasyClick&&) = default ;

        SystemCall EasyClick::sprocess(
                std::uint16_t UNUSED(count),
                const std::string& UNUSED(args)) {
            auto& settable = core::SetTable::get_instance() ;

            std::vector<HintTarget> targets ;

            auto hwnd = util::get_foreground_window() ;
            if(!hwnd) {
                return SystemCall::ABORT_SEQUENCE ;
            }

            if(!scan_ui_objects(hwnd, pimpl->scanner_, targets)) {
                return SystemCall::ABORT_SEQUENCE ;
            }

            auto points = get_points(targets) ;

            std::vector<core::Hint> hints ;
            std::vector<std::string> hint_texts ;
            core::assign_identifier_hints(
                points.size(), hints, hint_texts,
                settable.get("hintkeys").get<std::string>(),
                settable.get("mouseless").get<bool>()) ;

            std::vector<core::CmdMatcher> matchers{} ;
            for(const auto& hint : hints) {
                std::vector<core::CmdUnit::SPtr> cmds ;
                for(const auto& unit : hint) {
                    cmds.push_back(std::make_shared<core::CmdUnit>(unit)) ;
                }
                matchers.emplace_back(std::move(cmds)) ;
            }

            return pimpl->hinter_.select_point(
                points, hint_texts, matchers, targets,
                GetAncestor(hwnd, GA_ROOT), pimpl->click_) ;
        }

        void EasyClick::reconstruct() {
            auto& settable = core::SetTable::get_instance() ;
            pimpl->hinter_.set_style(
                settable.get("easyclick_fontcolor").get<std::string>(),
                settable.get("easyclick_bgcolor").get<std::string>(),
                settable.get("easyclick_fontsize").get<long>(),
                settable.get("easyclick_fontweight").get<long>(),
                settable.get("easyclick_fontname").get<std::string>()) ;
        }
    }
}


namespace
{
    HWND get_top_hwnd_from_point(const util::Point2D& pos) {
        return GetAncestor(WindowFromPoint(pos), GA_ROOT) ;
    }

    BOOL CALLBACK EnumerateVisibleWindows(HWND hwnd, LPARAM lparam) {
        if(!bind::is_visible_hwnd(hwnd)) {
            return TRUE ;
        }

        auto rect = util::get_window_rect(hwnd) ;

        auto mid_coord = [](auto lx, auto rx) {
            return lx + (rx - lx) / 2 ;
        } ;
        // To check if the window is visible or not, samples reference
        // points. In this implementation, the points are the centers
        // of the grid that divides the window into four sections.
        //
        //  Window
        //  _________________________
        // |            |            |
        // |     A      |      B     |
        // |            |            |
        // |-------------------------|
        // |            |            |
        // |     C      |      D     |
        // |____________|____________|
        //
        std::vector<util::Point2D> reference_points ;
        reference_points.emplace_back(
            mid_coord(rect.left(), rect.center_x()),
            mid_coord(rect.top(), rect.center_y())) ;
        reference_points.emplace_back(
            mid_coord(rect.center_x(), rect.right()),
            mid_coord(rect.top(), rect.center_y())) ;
        reference_points.emplace_back(
            mid_coord(rect.left(), rect.center_x()),
            mid_coord(rect.center_y(), rect.bottom())) ;
        reference_points.emplace_back(
            mid_coord(rect.center_x(), rect.right()),
            mid_coord(rect.center_y(), rect.bottom())) ;

        // For a window to be considered visible,
        // the reference point must be at least 50% visible.
        std::size_t visibility_count = 0 ;
        for(const auto& point : reference_points) {
            auto top_z_hwnd = get_top_hwnd_from_point(point) ;
            if(top_z_hwnd == hwnd) {
                visibility_count ++ ;
            }
        }
        if(visibility_count < reference_points.size() / 2) {
            return TRUE ;
        }

        auto p_set = reinterpret_cast<std::vector<HWND>*>(lparam) ;
        p_set->push_back(hwnd) ;
        return TRUE ;
    }
}

namespace vind
{
    namespace bind
    {
        struct EasyClickAll::Impl {
            Hinter hinter_ ;
            UIScanner scanner_ ;
            HintClick click_ ;

            explicit Impl(HintClick click)
            : hinter_(opt::search_options(
                opt::AsyncUIACacheBuilder().name(),
                opt::VCmdLine().name())),
              scanner_(),
              click_(click)
            {}
        } ;

        EasyClickAll::EasyClickAll(const char* name, HintClick click)
        : BindedFuncFlex(name, SystemCall::ABORT_SEQUENCE),
          pimpl(std::make_unique<Impl>(click))
        {
            opt::AsyncUIACacheBuilder::register_properties(
                    pimpl->scanner_.get_properties()) ;
        }

        EasyClickAll::~EasyClickAll() noexcept = default ;
        EasyClickAll::EasyClickAll(EasyClickAll&&) = default ;
        EasyClickAll& EasyClickAll::operator=(EasyClickAll&&) = default ;

        SystemCall EasyClickAll::sprocess(
                std::uint16_t UNUSED(count),
                const std::string& UNUSED(args)) {
            auto& settable = core::SetTable::get_instance() ;

            std::vector<HWND> hwnds ;
            if(!EnumWindows(EnumerateVisibleWindows, reinterpret_cast<LPARAM>(&hwnds))) {
                throw RUNTIME_EXCEPT("Could not enumerate all visible windows on the screen.") ;
            }

            if(hwnds.empty()) {
                return SystemCall::ABORT_SEQUENCE ;
            }

            std::vector<HintTarget> targets ;
            for(auto hwnd : hwnds) {
                scan_ui_objects(hwnd, pimpl->scanner_, targets) ;
            }
            if(targets.empty()) {
                return SystemCall::ABORT_SEQUENCE ;
            }

            auto points = get_points(targets) ;

            std::vector<core::Hint> hints ;
            std::vector<std::string> hint_texts ;
            core::assign_identifier_hints(
                points.size(), hints, hint_texts,
                settable.get("hintkeys").get<std::string>(),
                settable.get("mouseless").get<bool>()) ;

            std::vector<core::CmdMatcher> matchers{} ;
            for(const auto& hint : hints) {
                std::vector<core::CmdUnit::SPtr> cmds ;
                for(const auto& unit : hint) {
                    cmds.push_back(std::make_shared<core::CmdUnit>(unit)) ;
                }
                matchers.emplace_back(std::move(cmds)) ;
            }

            return pimpl->hinter_.select_point(
                points, hint_texts, matchers, targets, nullptr, pimpl->click_) ;
        }

        void EasyClickAll::reconstruct() {
            auto& settable = core::SetTable::get_instance() ;
            pimpl->hinter_.set_style(
                settable.get("easyclick_fontcolor").get<std::string>(),
                settable.get("easyclick_bgcolor").get<std::string>(),
                settable.get("easyclick_fontsize").get<long>(),
                settable.get("easyclick_fontweight").get<long>(),
                settable.get("easyclick_fontname").get<std::string>()) ;
        }
    }
}
