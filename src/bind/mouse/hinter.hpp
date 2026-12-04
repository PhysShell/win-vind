#ifndef _HINTER_HPP
#define _HINTER_HPP

#include "core/cmdmatcher.hpp"
#include "core/syscalldef.hpp"
#include "opt/option.hpp"
#include "util/box2d.hpp"
#include "util/point2d.hpp"
#include "util/uiafwd.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>


namespace vind
{
    namespace bind
    {
        using HintClick = void (*)(std::uint16_t, const std::string&) ;

        struct HintTarget {
            HWND root = nullptr ;
            DWORD process_id = 0 ;
            DWORD thread_id = 0 ;
            util::SmartElement element ;
            util::Box2D original_bounds ;
            util::Point2D click_point ;
        } ;

        class Hinter {
        private:
            struct Impl ;
            std::unique_ptr<Impl> pimpl ;

        public:
            explicit Hinter(const std::vector<opt::Option::SPtr>& opts) ;
            explicit Hinter(std::vector<opt::Option::SPtr>&& opts) ;
            virtual ~Hinter() noexcept ;

            Hinter(const Hinter&) = delete ;
            Hinter& operator=(const Hinter&) = delete ;

            Hinter(Hinter&&) ;
            Hinter& operator=(Hinter&&) ;

            std::optional<std::size_t> start_matching(
                const std::vector<util::Point2D>& points,
                const std::vector<std::string>& hint_texts,
                std::vector<core::CmdMatcher>& matchers) ;

            SystemCall select_point(
                const std::vector<util::Point2D>& points,
                const std::vector<std::string>& hint_texts,
                std::vector<core::CmdMatcher>& matchers,
                HintClick click) ;

            SystemCall select_point(
                const std::vector<util::Point2D>& points,
                const std::vector<std::string>& hint_texts,
                std::vector<core::CmdMatcher>& matchers,
                const std::vector<HintTarget>& targets,
                HWND expected_foreground,
                HintClick click) ;

            static void finish_selection() ;

            void set_style(
                const std::string& font_color,
                const std::string& bg_color,
                long fontsize,
                long fontweight,
                const std::string& fontname) ;
        } ;
    }
}

#endif
