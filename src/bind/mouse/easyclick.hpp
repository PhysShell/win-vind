#ifndef _EASYCLICK_HPP
#define _EASYCLICK_HPP

#include "bind/bindedfunc.hpp"
#include "hinter.hpp"

#include <memory>


namespace vind
{
    namespace bind
    {
        class EasyClick : public BindedFuncFlex<EasyClick> {
        private:
            struct Impl ;
            std::unique_ptr<Impl> pimpl ;

        public:
            explicit EasyClick(const char* name="easyclick", HintClick click=nullptr) ;
            virtual ~EasyClick() noexcept ;

            SystemCall sprocess(
                std::uint16_t count, const std::string& args) ;

            EasyClick(EasyClick&&) ;
            EasyClick& operator=(EasyClick&&) ;
            EasyClick(const EasyClick&)            = delete ;
            EasyClick& operator=(const EasyClick&) = delete ;

            void reconstruct() override ;
        } ;


        class EasyClickAll : public BindedFuncFlex<EasyClickAll> {
        private:
            struct Impl ;
            std::unique_ptr<Impl> pimpl ;

        public:
            explicit EasyClickAll(const char* name="easyclick_all", HintClick click=nullptr) ;
            virtual ~EasyClickAll() noexcept ;

            SystemCall sprocess(
                std::uint16_t count, const std::string& args) ;

            EasyClickAll(EasyClickAll&&) ;
            EasyClickAll& operator=(EasyClickAll&&) ;
            EasyClickAll(const EasyClickAll&)            = delete ;
            EasyClickAll& operator=(const EasyClickAll&) = delete ;

            void reconstruct() override ;
        } ;
    }
}

#endif
