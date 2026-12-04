#include "inputhub.hpp"

#include "cmdunit.hpp"
#include "inputgate.hpp"
#include "mapsolver.hpp"
#include "mode.hpp"
#include "syscalldef.hpp"
#include "typeemu.hpp"

#include "util/def.hpp"
#include "util/string.hpp"
#include "util/type_traits.hpp"

#include <algorithm>
#include <deque>
#include <memory>


namespace
{
    using namespace vind ;
    using namespace vind::core ;
    std::string extract_numbers(
            const core::CmdUnit& input_unit,
            bool allow_zero=true) {
        std::vector<char> nums{} ;
        for(const auto& keycode : input_unit) {
            auto uni = core::keycode_to_unicode(keycode, input_unit) ;
            if(uni.empty()) {
                continue ;
            }
            auto ascii = uni.front() ;
            if(!allow_zero && ascii == '0') {
                continue ;
            }
            if('0' <= ascii && ascii <= '9') {
                nums.push_back(ascii) ;
            }
        }
        std::sort(nums.begin(), nums.end()) ;
        return std::string(nums.begin(), nums.end()) ;
    }

    class InputQueue {
    private:
        std::deque<InputHub::QueuedInput> entries_ ;

    public:
        void cancel(InputHub::SequenceId sequence) {
            const auto first = std::remove_if(entries_.begin(), entries_.end(),
                [sequence](const auto& entry) { return entry.sequence == sequence ; }) ;
            entries_.erase(first, entries_.end()) ;
        }

        bool empty() const noexcept {
            return entries_.empty() ;
        }

        bool dequeue(InputHub::QueuedInput& entry) {
            if(empty()) {
                return false ;
            }
            entry = std::move(entries_.front()) ;
            entries_.pop_front() ;
            return true ;
        }

        void enqueue(const CmdUnit::SPtr& key, std::uint16_t count, InputHub::SequenceId sequence) {
            entries_.push_back({key, count, sequence}) ;
        }
    } ;
}

namespace vind
{
    namespace core
    {
        struct InputHub::Impl {
            ModeArray<std::shared_ptr<MapSolver>> solvers_{} ;
            TypingEmulator typeemu_{} ;
            std::string count_{} ;
            InputQueue typing_queue_{} ;
            InputQueue waiting_queue_{} ;
            SequenceId last_sequence_ = 0 ;
        } ;

        InputHub::InputHub()
        : pimpl(std::make_unique<Impl>())
        {
            for(std::size_t m = 0 ; m < pimpl->solvers_.size() ; m ++) {
                pimpl->solvers_[m] = std::make_shared<MapSolver>(false) ;
            }
        }

        InputHub::~InputHub() noexcept = default ;

        InputHub& InputHub::get_instance() {
            static InputHub instance{} ;
            return instance ;
        }

        std::shared_ptr<MapSolver> InputHub::get_solver(Mode mode) {
            return pimpl->solvers_[static_cast<int>(mode)] ;
        }

        bool InputHub::get_typed_input(
                CmdUnit::SPtr& fetched_input,
                std::uint16_t& count,
                Mode mode,
                bool parse_count) {
            auto raw_input = InputGate::get_instance().pressed_list() ;
            auto repeat = !InputGate::get_instance().mouseless_enabled() ||
                (parse_count && !raw_input.is_containing(KEYCODE_F)
                 && !raw_input.is_containing(KEYCODE_G)
                 && !raw_input.is_containing(KEYCODE_I) && !raw_input.is_containing(KEYCODE_SCROLL)) ;
            auto input = pimpl->typeemu_.lowlevel_to_typing(raw_input, repeat) ;
            if(!input) {
                return false ;
            }

            auto solver = get_solver(mode) ;
            if(parse_count && solver->max_history_size() == 0) {
                // parses the sequence of head counts as the string
                // and converts them into a number.
                auto new_count = extract_numbers(
                        *input, pimpl->count_.size() > 0) ;
                if(!new_count.empty()) {
                    pimpl->count_ += new_count ;

                    // Store the count number, but return as false.
                    count = util::extract_num<std::uint16_t>(pimpl->count_) ;
                    return false ;
                }
            }

            if(!pimpl->count_.empty()) {
                if(pimpl->count_.back() != ';') {
                    pimpl->count_ += ';' ;  // Final symbol of counts
                }
                count = util::extract_num<std::uint16_t>(pimpl->count_) ;
            }
            else {
                count = 1 ;
            }
            fetched_input = std::move(input) ;
            return true ;
        }

        bool InputHub::do_typing(const CmdUnit::SPtr& input, SequenceId sequence) {
            if(input->empty()) {
                return false ;
            }
            pimpl->typing_queue_.enqueue(input, 1, sequence) ;
            return true ;
        }

        bool InputHub::is_empty_queue() const noexcept {
            return pimpl->typing_queue_.empty() \
                && pimpl->waiting_queue_.empty() ;
        }

        InputHub::SequenceId InputHub::new_sequence() noexcept {
            return ++pimpl->last_sequence_ ;
        }

        void InputHub::cancel_sequence(SequenceId sequence) {
            if(sequence != 0) {
                pimpl->waiting_queue_.cancel(sequence) ;
                pimpl->typing_queue_.cancel(sequence) ;
            }
        }

        bool InputHub::fetch_input(
                CmdUnit::SPtr& fetched_input,
                std::uint16_t& fetched_count,
                Mode mode,
                bool parse_count) {
            QueuedInput entry ;
            if(!fetch_input(entry, mode, parse_count)) {
                fetched_count = entry.count ;
                return false ;
            }
            fetched_input = std::move(entry.command) ;
            fetched_count = entry.count ;
            return true ;
        }

        bool InputHub::fetch_input(
                QueuedInput& input,
                Mode mode,
                bool parse_count) {
            if(pimpl->waiting_queue_.dequeue(input) || pimpl->typing_queue_.dequeue(input)) {
                return true ;
            }
            input.sequence = 0 ;
            return get_typed_input(input.command, input.count, mode, parse_count) ;
        }

        bool InputHub::enqueue(
            const CmdUnit::SPtr& unit,
            std::uint16_t prefix_count,
            SequenceId sequence) {
            pimpl->waiting_queue_.enqueue(unit, prefix_count, sequence) ;
            return true ;
        }

        void InputHub::enqueue_mapped(QueuedInput& entry, Mode mode) {
            const auto& input = entry.command ;
            auto solver = get_solver(mode) ;
            if(mode == Mode::GUI_NORMAL && InputGate::get_instance().mouseless_enabled()
                    && input->size() == 1 && (input->is_containing(KEYCODE_ESC)
                    || input->is_containing(KEYCODE_SCROLL) || input->is_containing(KEYCODE_I))) {
                solver->reset_state() ;
                pimpl->count_.clear() ;
            }
            auto map_cmd = solver->map_command_from(*input, false) ;
            if(solver->is_accepted_any() || solver->is_rejected_all()) {
                if(!pimpl->count_.empty() && pimpl->count_.back() == ';') {
                    pimpl->count_.clear() ;  // Erase previous counts.
                }
                solver->reset_state() ;
            }
            if(map_cmd.empty()) {
                return ;
            }

            // Update states of a solver using the solved mapping.
            for(const auto& unit : map_cmd) {
                if(!unit->empty()) {
                    // To make solver state transition.
                    solver->map_command_from(*unit) ;
                }
            }

            if(entry.sequence == 0) {
                entry.sequence = new_sequence() ;
            }
            if(map_cmd.size() == 1) {
                // For commands consisting of single command unit,
                // it is more efficient to repeat using an internal counter.
                enqueue(map_cmd.front(), entry.count, entry.sequence) ;
                return ;
            }

            // For commands consisting of the multiple unit,
            // assume the count as one and add multiple commands with a count of one.
            for(std::uint16_t i = 0 ; i < entry.count ; i ++) {
                for(const auto& command : map_cmd) {
                    enqueue(command, 1, entry.sequence) ;
                }
            }
        }

        bool InputHub::pull_input(
                QueuedInput& input,
                Mode mode,
                bool parse_count) {
            if(!fetch_input(input, mode, parse_count)) {
                return false ;
            }
            enqueue_mapped(input, mode) ;
            return true ;
        }

        bool InputHub::map_pending_inputs(Mode mode) {
            if(is_empty_queue()) {
                QueuedInput input ;
                return pull_input(input, mode) ;
            }

            std::vector<QueuedInput> inputs ;
            QueuedInput input ;
            while(pimpl->waiting_queue_.dequeue(input) || pimpl->typing_queue_.dequeue(input)) {
                inputs.push_back(std::move(input)) ;
            }
            for(auto& queued : inputs) {
                enqueue_mapped(queued, mode) ;
            }
            return true ;
        }

        void InputHub::add_map(
            const std::string& trigger_cmd,
            const std::string& target_cmd,
            Mode mode,
            bool as_default) {

            auto solver = get_solver(mode) ;

            if(as_default) {
                solver->add_default(trigger_cmd, target_cmd) ;
            }
            else {
                solver->add_map(trigger_cmd, target_cmd) ;
            }
        }

        void InputHub::add_noremap(
            const std::string& trigger_cmd,
            const std::string& target_cmd,
            Mode mode,
            bool as_default) {

            auto solver = get_solver(mode) ;

            if(as_default) {
                solver->add_default(trigger_cmd, target_cmd) ;
            }
            else {
                solver->add_noremap(trigger_cmd, target_cmd) ;
            }
        }

        bool InputHub::remove_mapping(
            const std::string& trigger_cmd,
            Mode mode,
            bool as_default) {

            auto solver = get_solver(mode) ;

            if(as_default) {
                return solver->remove_default(trigger_cmd) ;
            }
            return solver->remove(trigger_cmd) ;
        }

        void InputHub::clear_mapping(Mode mode, bool as_default) {
            if(mode == Mode::UNDEFINED) {
                for(auto& solver : pimpl->solvers_) {
                    if(as_default) {
                        solver->clear_default() ;
                    }
                    else {
                        solver->clear() ;
                    }
                }
            }
            else {
                auto solver = get_solver(mode) ;
                if(as_default) {
                    solver->clear_default() ;
                }
                else {
                    solver->clear() ;
                }
            }
        }

        void InputHub::apply_mapping(Mode mode, bool as_default) {
            if(mode == Mode::UNDEFINED) {
                for(std::size_t m = 0 ; m < pimpl->solvers_.size() ; m ++) {
                    auto& solver = pimpl->solvers_[m] ;
                    if(as_default) {
                        solver->deploy_default(true) ;
                    }
                    solver->deploy(static_cast<Mode>(m)) ;
                }
            }
            else {
                auto solver = get_solver(mode) ;
                if(as_default) {
                    solver->deploy_default(true) ;
                }
                solver->deploy(mode) ;
            }
        }
    }
}
