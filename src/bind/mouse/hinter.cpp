#include "hinter.hpp"

#include "bind/mode/change_mode.hpp"
#include "util/color.hpp"
#include "util/point2d.hpp"
#include "util/screen_textrender.hpp"
#include "util/winwrap.hpp"

#include "core/background.hpp"
#include "core/cmdmatcher.hpp"
#include "core/cmdunit.hpp"
#include "core/errlogger.hpp"
#include "core/inputgate.hpp"
#include "core/inputhub.hpp"
#include "core/keycode.hpp"
#include "core/keycodedef.hpp"
#include "core/settable.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>


namespace
{
    using namespace vind ;

    template <typename T>
    auto expand(T&& str) {
        return " " + str + " " ;
    }

    class HintRenderer {
    private:
        util::ScreenTextRenderer painter_ ;
        std::atomic_bool running_ ;

        void draw(
                const std::vector<util::Point2D>& points,
                const std::vector<std::string>& hint_texts,
                const std::vector<std::size_t>& start_indices,
                std::vector<std::mutex>& mtxes) {
            while(running_) {
                for(std::size_t i = 0 ; i < points.size() ; i ++) {
                    std::lock_guard<std::mutex> scoped_lock(mtxes[i]) ;
                    if(start_indices[i] == std::string::npos) {
                        continue ;
                    }

                    auto text = hint_texts[i].substr(start_indices[i]) ;

                    // Do no draw unnecessarry hints.
                    if(text.empty()) {
                        continue ;
                    }

                    // If the index is greater than 0 (not first character),
                    // replace the matched one into space. (#161)
                    if(start_indices[i] > 0) {
                        text = std::string(start_indices[i], ' ') + text ;
                    }

                    painter_.draw(expand(text), points[i], 1) ;
                }
                painter_.refresh() ;
                Sleep(20) ;  // approximately 60 fps
            }
        }

    public:
        explicit HintRenderer()
        : painter_(0, 0, ""),
          running_(false)
        {}

        auto launch_drawing(
                const std::vector<util::Point2D>& points,
                const std::vector<std::string>& hint_texts,
                const std::vector<std::size_t>& start_indices,
                std::vector<std::mutex>& mtxes) {

            running_ = true ;

            auto ft = std::async(
                std::launch::async,
                &HintRenderer::draw,
                this,
                std::cref(points),
                std::cref(hint_texts),
                std::cref(start_indices),
                std::ref(mtxes)) ;
            return ft.share() ;
        }

        void stop_drawing() {
            running_ = false ;
        }

        void set_color(
                const std::string& font_color,
                const std::string& bg_color) {
            auto [tx_r, tx_g, tx_b] = util::hex2rgb(font_color) ;
            auto txcolor = RGB(tx_r, tx_g, tx_b) ;
            painter_.set_text_color(txcolor) ;

            auto [bk_r, bk_g, bk_b] = util::hex2rgb(bg_color) ;
            auto bkcolor = RGB(bk_r, bk_g, bk_b) ;
            painter_.set_back_color(bkcolor) ;
        }

        void set_font(
                long fontsize,
                long fontweight,
                const std::string& fontname) {
            painter_.set_font(fontsize, fontweight, fontname) ;
        }
    } ;

}

namespace vind
{
    namespace bind
    {
        struct Hinter::Impl
        {
            core::Background bg_ ;
            HintRenderer renderer_ ;

            template <typename T>
            Impl(T&& opts)
            : bg_(std::forward<T>(opts)),
              renderer_()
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

            // Save matching-status as the index of texts.
            std::vector<std::size_t> start_indices(hint_texts.size(), 0) ;
            std::vector<std::mutex> mtxes(hint_texts.size()) ;

            // Start drawing process asynchronously.
            auto& renderer = pimpl->renderer_ ;
            auto ft = renderer.launch_drawing(
                    points, hint_texts, start_indices, mtxes) ;

            std::optional<std::size_t> selected ;
            try {
                while(ft.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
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
                            std::lock_guard<std::mutex> scoped_lock(mtxes[i]) ;
                            auto& mt = matchers[i] ;
                            mt.backward_state(1) ;

                            if(mt.is_rejected()) {
                                start_indices[i] = std::string::npos ;  // No more drawing
                            }
                            else {
                                start_indices[i] = mt.history_size() ; // Draw only matches
                            }
                        }

                        // Update display pixels to show back-spaced keys.
                        util::refresh_display() ;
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
                        std::lock_guard<std::mutex> scoped_lock(mtxes[i]) ;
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
                    else {
                        // If input a key, the display should be refreshed.
                        util::refresh_display() ;
                    }
                }
                renderer.stop_drawing() ;
                ft.get() ;
                util::refresh_display() ;
            }
            catch(...) {
                renderer.stop_drawing() ;
                ft.wait() ;
                try {
                    util::refresh_display() ;
                }
                catch(const std::runtime_error& error) {
                    PRINT_ERROR(error.what()) ;
                }
                throw ;
            }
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
            pimpl->renderer_.set_color(font_color, bg_color) ;
            pimpl->renderer_.set_font(fontsize, fontweight, fontname) ;
        }
    }
}
