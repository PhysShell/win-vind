#include "hintassign.hpp"

#include "util/string.hpp"

#include <stdexcept>
#include <unordered_set>
#include <vector>


namespace vind
{
    namespace core
    {
        void assign_identifier_hints(
                std::size_t target_count,
                std::vector<Hint>& hint_codes,
                std::vector<std::string>& hint_labels,
                const std::string& hintkeys,
                bool physical_letters) {
            hint_codes.resize(target_count) ;
            hint_labels.resize(target_count) ;
            if(target_count == 0) {
                return ;
            }

            std::unordered_set<KeyCode> alphabet ;
            std::vector<KeyCode> keys ;
            keys.reserve(hintkeys.size()) ;
            for(auto key : hintkeys) {
                KeyCode code ;
                if(physical_letters) {
                    auto letter = util::A2a(key) ;
                    if(letter < 'a' || letter > 'z' || letter == 'f' || letter == 'i') {
                        throw std::runtime_error("Mouseless hint keys must be A-Z, excluding F and I.") ;
                    }
                    code = KeyCode{static_cast<unsigned char>(KEYCODE_A + letter - 'a')} ;
                }
                else {
                    code = KeyCode{key} ;
                }
                alphabet.insert(code) ;
                keys.push_back(code) ;
            }
            if(alphabet.size() != hintkeys.size() || alphabet.empty()
                    || (alphabet.size() == 1 && target_count > 1)) {
                throw std::runtime_error("Hint keys must provide distinct keys for the targets.") ;
            }
            const auto base = hintkeys.size() ;
            int hint_length = 1 ;
            for(auto remaining = (target_count - 1) / base ; remaining > 0 ; remaining /= base) {
                ++hint_length ;
            }
            std::vector<std::size_t> indices(hint_length, 0) ;

            // Consider a hint as a number in base n and
            // compute a number sequence without duplicates.
            for(std::size_t i = 0 ; i < target_count ; i ++) {
                std::size_t num = i ;

                for(int j = 0 ; j < hint_length ; j ++) {
                    indices[j] = num % hintkeys.size() ;
                    num /= hintkeys.size() ;
                }

                std::string str ;
                for(int j = hint_length - 1 ; j >= 0; j --) {
                    hint_codes[i].push_back(keys[indices[j]]) ;
                    hint_labels[i] += util::a2A(hintkeys[indices[j]]) ;
                }
            }
        }
    }
}
