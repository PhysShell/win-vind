#ifndef _HINTER_HPP
#define _HINTER_HPP

#include "core/cmdmatcher.hpp"
#include "core/syscalldef.hpp"
#include "opt/option.hpp"
#include "util/point2d.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>


namespace vind
{
    namespace bind
    {
        using HintClick = void (*)(std::uint16_t, const std::string&) ;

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
