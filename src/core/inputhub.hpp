#ifndef _INPUTHUB_HPP
#define _INPUTHUB_HPP

#include "cmdunit.hpp"
#include "mode.hpp"
#include "syscalldef.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>


namespace vind
{
    namespace core
    {
        class MapSolver ;

        class InputHub {
        private:
            struct Impl ;
            std::unique_ptr<Impl> pimpl ;

            explicit InputHub() ;
            virtual ~InputHub() noexcept ;

        public:
            using SequenceId = std::size_t ;

            struct QueuedInput {
                CmdUnit::SPtr command ;
                std::uint16_t count = 0 ;
                SequenceId sequence = 0 ;
            } ;

            static InputHub& get_instance() ;

            std::shared_ptr<MapSolver> get_solver(Mode mode=get_global_mode()) ;

            /*
             * Emulate text input and retrieve input at the appropriate time.
             * @param[out] (fetched_input) Retrieved input
             * @param[out] (fetched_count) Retrived prefix count of a command
             * @param[in] (mode) The mode of solver to analyze the prefix count.
             * @param[in] (parse_count) If false, treats the prefix number as the normal.
             */
            bool get_typed_input(
                CmdUnit::SPtr& fetched_input,
                std::uint16_t& fetched_count,
                Mode mode=get_global_mode(),
                bool parse_count=true) ;

            /*
             * Enqueue the input directly to the input euque.
             *
             * @param[in] (input) A raw input or a function unit.
             */
            bool do_typing(const CmdUnit::SPtr& input, SequenceId sequence=0) ;

            /*
             * Check if the input queue is empty.
             */
            bool is_empty_queue() const noexcept ;

            SequenceId new_sequence() noexcept ;
            void cancel_sequence(SequenceId sequence) ;

            /*
             * Dequeue an input from the input queue. If the input queue is empty,
             * get an input from the current states of a keyboard like typing.
             *
             * @param[out] (fetched_input) Retrieved input
             * @param[out] (fetched_count) Retrived prefix count of a command
             * @param[in] (mode) The mode of solver to analyze the prefix count.
             * @param[in] (parse_count) If false, treats the prefix number as the normal.
             */
            bool fetch_input(
                CmdUnit::SPtr& fetched_input,
                std::uint16_t& fetched_count,
                Mode mode=get_global_mode(),
                bool parse_count=true) ;

            bool fetch_input(
                QueuedInput& input,
                Mode mode=get_global_mode(),
                bool parse_count=true) ;

            /*
             * Enqueue the unit into whe waiting queue.
             *
             * @param[in] (input) The trigger input of map
             * @param[in] (count) The prefix number of input command.
             */
            bool enqueue(
                const CmdUnit::SPtr& unit,
                std::uint16_t prefix_count,
                SequenceId sequence=0) ;

            /*
             * Fetch and map an input, retaining the sequence of queued commands.
             */
            bool pull_input(
                QueuedInput& input,
                Mode mode=get_global_mode(),
                bool parse_count=true) ;

            bool map_pending_inputs(Mode mode) ;

            void add_map(
                const std::string& trigger_cmd,
                const std::string& target_cmd,
                Mode mode,
                bool as_default=false) ;

            void add_noremap(
                const std::string& trigger_cmd,
                const std::string& target_cmd,
                Mode mode,
                bool as_default=false) ;

            bool remove_mapping(
                const std::string& trigger_cmd,
                Mode mode,
                bool as_default=false) ;

            void clear_mapping(
                Mode mode=Mode::UNDEFINED,
                bool as_default=false) ;

            void apply_mapping(
                Mode mode=Mode::UNDEFINED,
                bool as_default=false) ;

        private:
            void enqueue_mapped(QueuedInput& input, Mode mode) ;
        } ;
    }
}

#endif
