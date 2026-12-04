#include "hinter.hpp"

#include "bind/mode/change_mode.hpp"
#include "util/color.hpp"
#include "util/cuia.hpp"
#include "util/point2d.hpp"
#include "util/rect.hpp"
#include "util/screen_metrics.hpp"
#include "util/screen_textrender.hpp"
#include "util/uiafwd.hpp"
#include "util/winwrap.hpp"

#include "core/background.hpp"
#include "core/cmdmatcher.hpp"
#include "core/cmdunit.hpp"
#include "core/inputgate.hpp"
#include "core/inputhub.hpp"
#include "core/keycode.hpp"
#include "core/keycodedef.hpp"
#include "core/settable.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>


namespace
{
    using namespace vind ;

    struct HintStyle {
        COLORREF text = 0 ;
        COLORREF background = 0 ;
        long font_size = 0 ;
        long font_weight = 0 ;
        std::string font_name ;
    } ;

    class HintOverlay {
    private:
        POINT origin_{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN)} ;
        SIZE size_{GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN)} ;
        COLORREF transparent_ = RGB(255, 0, 255) ;
        util::HBitmapUPtr bitmap_{nullptr, util::delete_obj} ;
        util::HDCUPtr dc_{CreateCompatibleDC(nullptr), util::delete_hdc} ;
        util::ScreenTextRenderer painter_{dc_.get()} ;
        std::unique_ptr<HWND__, decltype(&DestroyWindow)> window_{nullptr, DestroyWindow} ;
        std::vector<float> scales_ ;

    public:
        HintOverlay(const HintStyle& style, const std::vector<util::Point2D>& points) {
            for(auto color : {RGB(255, 0, 255), RGB(0, 255, 0), RGB(0, 255, 255)}) {
                if(color != style.text && color != style.background) {
                    transparent_ = color ;
                    break ;
                }
            }
            auto screen = util::create_display_dc() ;
            bitmap_.reset(CreateCompatibleBitmap(screen.get(), size_.cx, size_.cy)) ;
            if(!dc_ || !bitmap_ || !SelectObject(dc_.get(), bitmap_.get())) {
                throw RUNTIME_EXCEPT("Could not create the hint overlay bitmap.") ;
            }
            painter_.set_font(style.font_size, style.font_weight, style.font_name) ;
            painter_.set_text_color(style.text) ;
            painter_.set_back_color(style.background) ;
            scales_.reserve(points.size()) ;
            for(const auto& point : points) {
                scales_.push_back(util::get_monitor_scale(point)) ;
            }
            window_.reset(CreateWindowExW(
                WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                L"STATIC", L"win-vind hints", WS_POPUP, origin_.x, origin_.y,
                size_.cx, size_.cy, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr)) ;
            if(!window_) {
                throw RUNTIME_EXCEPT("Could not create the hint overlay window.") ;
            }
        }

        void draw(const std::vector<util::Point2D>& points,
                  const std::vector<std::string>& labels,
                  const std::vector<std::size_t>& matched) {
            const RECT rect{0, 0, size_.cx, size_.cy} ;
            std::unique_ptr<HBRUSH__, decltype(&util::delete_obj)> brush(
                CreateSolidBrush(transparent_), util::delete_obj) ;
            if(!brush || !FillRect(dc_.get(), &rect, brush.get())) {
                throw RUNTIME_EXCEPT("Could not clear the hint overlay.") ;
            }
            for(std::size_t i = 0 ; i < points.size() ; i ++) {
                if(matched[i] >= labels[i].size()) {
                    continue ;
                }
                const auto text = std::string(matched[i] + 1, ' ') + labels[i].substr(matched[i]) + " " ;
                const util::Point2D local{points[i].x() - origin_.x, points[i].y() - origin_.y} ;
                painter_.draw(text, local, 1, scales_[i]) ;
            }
            POINT source{} ;
            if(!UpdateLayeredWindow(window_.get(), nullptr, &origin_, &size_, dc_.get(),
                                    &source, transparent_, nullptr, ULW_COLORKEY)) {
                throw RUNTIME_EXCEPT("Could not present the hint overlay.") ;
            }
            if(!IsWindowVisible(window_.get())) {
                ShowWindow(window_.get(), SW_SHOWNOACTIVATE) ;
            }
        }
    } ;

    bool same_or_ancestor(
            const util::SmartElement& expected,
            const util::SmartElement& actual) {
        auto& automation = util::CUIA::get_instance() ;
        BOOL same = FALSE ;
        if(!expected || !actual
                || FAILED(automation->CompareElements(
                    expected.get(), actual.get(), &same))) {
            return false ;
        }
        if(same == TRUE) {
            return true ;
        }

        IUIAutomationTreeWalker* walker_raw = nullptr ;
        if(FAILED(automation->get_RawViewWalker(&walker_raw)) || !walker_raw) {
            return false ;
        }
        util::SmartTreeWalker walker(walker_raw) ;
        auto current = actual ;
        for(std::size_t depth = 0 ; depth < 128 && current ; depth ++) {
            IUIAutomationElement* parent_raw = nullptr ;
            if(FAILED(walker->GetParentElement(current.get(), &parent_raw))
                    || !parent_raw) {
                return false ;
            }

            util::SmartElement parent(parent_raw) ;
            if(FAILED(automation->CompareElements(
                    expected.get(), parent.get(), &same))) {
                return false ;
            }
            if(same == TRUE) {
                return true ;
            }
            current = std::move(parent) ;
        }
        return false ;
    }

    bool valid_hint_target(
            const bind::HintTarget& target,
            HWND expected_foreground) {
        if(!target.root || !IsWindow(target.root)
                || !IsWindowVisible(target.root)
                || !IsWindowEnabled(target.root)) {
            return false ;
        }

        DWORD process_id = 0 ;
        auto thread_id = GetWindowThreadProcessId(target.root, &process_id) ;
        if(process_id != target.process_id || thread_id != target.thread_id) {
            return false ;
        }

        auto foreground = GetForegroundWindow() ;
        auto foreground_root = foreground ? GetAncestor(foreground, GA_ROOT) : nullptr ;
        if(expected_foreground && foreground_root != expected_foreground) {
            return false ;
        }

        auto hit = WindowFromPoint(target.click_point.data()) ;
        auto hit_root = hit ? GetAncestor(hit, GA_ROOT) : nullptr ;
        if(hit_root != target.root) {
            return false ;
        }

        if(!target.element) {
            return false ;
        }

        IUIAutomationElement* current_raw = nullptr ;
        auto& automation = util::CUIA::get_instance() ;
        if(FAILED(automation->ElementFromPoint(
                    target.click_point.data(), &current_raw)) || !current_raw) {
            return false ;
        }
        util::SmartElement current(current_raw) ;
        if(!same_or_ancestor(target.element, current)) {
            return false ;
        }

        RECT current_bounds{} ;
        BOOL enabled = FALSE ;
        BOOL offscreen = TRUE ;
        if(FAILED(target.element->get_CurrentBoundingRectangle(&current_bounds))
                || FAILED(target.element->get_CurrentIsEnabled(&enabled))
                || FAILED(target.element->get_CurrentIsOffscreen(&offscreen))) {
            return false ;
        }
        if(!util::is_equal(current_bounds, target.original_bounds.data())
                || enabled != TRUE || offscreen == TRUE
                || target.click_point.x() < current_bounds.left
                || target.click_point.x() >= current_bounds.right
                || target.click_point.y() < current_bounds.top
                || target.click_point.y() >= current_bounds.bottom) {
            return false ;
        }

        return true ;
    }

}

namespace vind
{
    namespace bind
    {
        struct Hinter::Impl
        {
            core::Background bg_ ;
            HintStyle style_ ;

            template <typename T>
            Impl(T&& opts)
            : bg_(std::forward<T>(opts))
            {}
        } ;

        Hinter::Hinter(const std::vector<opt::Option::SPtr>& opts)
        : pimpl(std::make_unique<Impl>(opts))
        {}

        Hinter::Hinter(std::vector<opt::Option::SPtr>&& opts)
        : pimpl(std::make_unique<Impl>(std::move(opts)))
        {}

        Hinter::~Hinter() noexcept = default ;
        Hinter::Hinter(Hinter&&) = default ;
        Hinter& Hinter::operator=(Hinter&&) = default ;

        std::optional<std::size_t> Hinter::start_matching(
                const std::vector<util::Point2D>& points,
                const std::vector<std::string>& hint_texts,
                std::vector<core::CmdMatcher>& matchers) {
            if(points.size() != hint_texts.size() || points.size() != matchers.size()) {
                throw std::runtime_error("Hint positions, labels and matchers must have the same size.") ;
            }
            if(points.empty()) {
                return std::nullopt ;
            }
            auto& ihub = core::InputHub::get_instance() ;
            auto& gate = core::InputGate::get_instance() ;
            auto mouseless = gate.mouseless_enabled() ;
            std::vector<core::KeyCode> held_keys ;
            if(mouseless) {
                auto pressed = gate.pressed_list() ;
                held_keys.assign(pressed.begin(), pressed.end()) ;
            }
            bool insert_after_cancel = false ;

            // If this function was called in insert/resident,
            // this instance absorbs key messages within its scope.
            core::InstantKeyAbsorber ika ;

            for(auto& mt : matchers) {
                mt.reset_state() ;
            }

            std::vector<std::size_t> start_indices(hint_texts.size(), 0) ;
            std::optional<HintOverlay> overlay(std::in_place, pimpl->style_, points) ;
            overlay->draw(points, hint_texts, start_indices) ;
            std::optional<std::size_t> selected ;
            while(true) {
                if(!pimpl->bg_.update()) {
                    continue ;
                }
                held_keys.erase(std::remove_if(held_keys.begin(), held_keys.end(), [&gate](auto key) {
                    return !gate.is_really_pressed(key) ;
                }), held_keys.end()) ;

                // To use combined macros like <easyclick><click_left>,
                // get the keys from the input queue rather than the mapped queue.
                core::CmdUnit::SPtr inputs ;
                std::uint16_t count ;
                if(!ihub.get_typed_input(
                        inputs, count, core::get_global_mode(), false)) {
                    continue ;
                }
                if(std::any_of(held_keys.begin(), held_keys.end(), [&inputs](auto key) {
                    return inputs->is_containing(key) ;
                })) {
                    continue ;
                }

                if(inputs->is_containing(KEYCODE_ESC)
                        || inputs->is_containing(KEYCODE_ENTER)) {
                    break ;
                }
                if(mouseless && inputs->size() == 1) {
                    if(inputs->is_containing(KEYCODE_I) || inputs->is_containing(KEYCODE_SCROLL)) {
                        insert_after_cancel = true ;
                        break ;
                    }
                    if(inputs->is_containing(KEYCODE_F)) {
                        gate.suppress_mouseless_release(KEYCODE_F) ;
                        break ;
                    }
                }

                if(inputs->is_containing(KEYCODE_BKSPACE)) {
                    // If all matchers are an initial state,
                    // the BackSpace is the same as Escape.
                    if(matchers.front().history_size() == 0) {
                        break ;
                    }

                    for(std::size_t i = 0 ; i < matchers.size() ; i ++) {
                        auto& mt = matchers[i] ;
                        mt.backward_state(1) ;

                        if(mt.is_rejected()) {
                            start_indices[i] = std::string::npos ;  // No more drawing
                        }
                        else {
                            start_indices[i] = mt.history_size() ; // Draw only matches
                        }
                    }

                    overlay->draw(points, hint_texts, start_indices) ;
                    continue ;
                }

                // Fetch out only the characters.
                core::CmdUnitSet ascii_set{} ;
                for(auto& key : *inputs) {
                    if(!key.is_major_system()) {
                        ascii_set.insert(key) ;
                    }
                }
                if(ascii_set.empty()) {
                    continue ;
                }
                core::CmdUnit ascii_unit(std::move(ascii_set)) ;

                bool break_loop = true ;
                for(std::size_t i = 0 ; i < matchers.size() ; i ++) {
                    auto& mt = matchers[i] ;
                    mt.update_state(ascii_unit) ;

                    if(mt.is_accepted()) {
                        selected = i ;
                        break ;
                    }

                    if(mt.is_rejected()) {
                        start_indices[i] = std::string::npos ; // No more drawing
                    }
                    else {
                        break_loop = false ;
                        start_indices[i] = mt.history_size() ; // Draw only matches
                    }
                }

                if(selected || break_loop) {
                    break ;
                }
                overlay->draw(points, hint_texts, start_indices) ;
            }
            overlay.reset() ;
            if(insert_after_cancel) {
                ToInsert::sprocess(1, "") ;
            }
            return selected ;
        }

        SystemCall Hinter::select_point(
                const std::vector<util::Point2D>& points,
                const std::vector<std::string>& hint_texts,
                std::vector<core::CmdMatcher>& matchers,
                HintClick click) {
            auto selected = start_matching(points, hint_texts, matchers) ;
            if(!selected) {
                return SystemCall::ABORT_SEQUENCE ;
            }
            util::set_cursor_pos(points[*selected]) ;
            if(click) {
                click(1, "") ;
            }
            finish_selection() ;
            return SystemCall::SUCCEEDED ;
        }

        SystemCall Hinter::select_point(
                const std::vector<util::Point2D>& points,
                const std::vector<std::string>& hint_texts,
                std::vector<core::CmdMatcher>& matchers,
                const std::vector<HintTarget>& targets,
                HWND expected_foreground,
                HintClick click) {
            if(points.size() != targets.size()) {
                throw std::runtime_error("Hint positions and targets must have the same size.") ;
            }

            auto selected = start_matching(points, hint_texts, matchers) ;
            if(!selected) {
                return SystemCall::ABORT_SEQUENCE ;
            }

            const auto& target = targets[*selected] ;
            if(!valid_hint_target(target, expected_foreground)) {
                return SystemCall::ABORT_SEQUENCE ;
            }

            util::set_cursor_pos(points[*selected]) ;
            if(!valid_hint_target(target, expected_foreground)) {
                return SystemCall::ABORT_SEQUENCE ;
            }

            if(click) {
                click(1, "") ;
            }
            finish_selection() ;
            return SystemCall::SUCCEEDED ;
        }

        void Hinter::finish_selection() {
            auto& settings = core::SetTable::get_instance() ;
            if(core::InputGate::get_instance().mouseless_enabled()
                    && core::get_global_mode() == core::Mode::GUI_NORMAL
                    && settings.get("mouseless_hint_insert").get<bool>()) {
                ToInsert::sprocess(1, "") ;
            }
        }

        void Hinter::set_style(
                const std::string& font_color,
                const std::string& bg_color,
                long fontsize,
                long fontweight,
                const std::string& fontname) {
            pimpl->style_ = {util::hex2COLORREF(font_color), util::hex2COLORREF(bg_color),
                            fontsize, fontweight, fontname} ;
        }
    }
}
