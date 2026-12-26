/*
 * Copyright (C) 2026 Zigbee RX external app authors
 *
 * Self-contained libstdc++ shims for the Zigbee RX external app (M0 side).
 *
 * The app section is linked into SRAM by the .ppma loader, while libstdc++/
 * newlib symbols normally resolve into ARCHIVE members placed in the flash
 * .text of the BUILD - those addresses differ from the flashed (stock)
 * firmware, causing wild jumps. Therefore every archive symbol this app
 * references is re-implemented HERE, pinned into the app section via
 * section attributes matching the external.ld capture pattern
 * "*ui*external_app*zigbee_rx*". Strong definitions in the app section
 * redirect our calls to SRAM-resident code that the loader has installed.
 *
 * NOTE: these overrides must NOT be linked into any self-contained firmware
 * build (they would replace the official libstdc++ members project-wide).
 */

#include <stddef.h>
#include <stdint.h>
#include <ch.h>

#define ZB_SECTION __attribute__((section(".text._ZN2ui16external_app8zigbee_rx9std_shimEv")))
#define ZB_USED __attribute__((used))

/* ---------------------------------------------------------------- std::list */

namespace std {
namespace __detail {

struct _List_node_base {
    _List_node_base* _M_next;
    _List_node_base* _M_prev;

    static void swap(_List_node_base& __x, _List_node_base& __y) noexcept;
    void _M_transfer(_List_node_base* const __first,
                     _List_node_base* const __last) noexcept;
    void _M_hook(_List_node_base* const __position) noexcept;
    void _M_unhook() noexcept;
};

}  // namespace __detail

void __throw_bad_function_call();
}  // namespace std

/* _M_hook: insert this node before `position` */
ZB_USED ZB_SECTION
void std::__detail::_List_node_base::_M_hook(_List_node_base* const position) noexcept {
    _M_next = position;
    _M_prev = position->_M_prev;
    position->_M_prev->_M_next = this;
    position->_M_prev = this;
}

/* _M_unhook: unlink this node */
ZB_USED ZB_SECTION
void std::__detail::_List_node_base::_M_unhook() noexcept {
    _List_node_base* const keep_next = _M_next;
    _List_node_base* const keep_prev = _M_prev;
    keep_prev->_M_next = keep_next;
    keep_next->_M_prev = keep_prev;
}

/* std::function empty-call trap: this image never calls an empty function */
ZB_USED ZB_SECTION
void std::__throw_bad_function_call() {
    chSysHalt();
}

/* ---------------------------------------------------------------- std::string */

namespace std {

template<typename _CharT, typename _Traits, typename _Alloc>
class basic_string;

template<>
void __cxx11::basic_string<char, char_traits<char>, allocator<char>>::_M_dispose();

template<>
void __cxx11::basic_string<char, char_traits<char>, allocator<char>>::_M_construct<unsigned int>(
    unsigned int n, const char& c);

template<>
__cxx11::basic_string<char, char_traits<char>, allocator<char>>::basic_string(
    __cxx11::basic_string<char, char_traits<char>, allocator<char>>&& other);

template<>
__cxx11::basic_string<char, char_traits<char>, allocator<char>>&
__cxx11::basic_string<char, char_traits<char>, allocator<char>>::operator=(
    __cxx11::basic_string<char, char_traits<char>, allocator<char>>&& other);

template<>
void __cxx11::basic_string<char, char_traits<char>, allocator<char>>::push_back(char c);

template<>
void __cxx11::basic_string<char, char_traits<char>, allocator<char>>::resize(
    unsigned int n, char c);

template<>
__cxx11::basic_string<char, char_traits<char>, allocator<char>>&
__cxx11::basic_string<char, char_traits<char>, allocator<char>>::insert(
    unsigned int pos, const char* s);

template<>
__cxx11::basic_string<char, char_traits<char>, allocator<char>>&
__cxx11::basic_string<char, char_traits<char>, allocator<char>>::operator+=(
    const __cxx11::basic_string<char, char_traits<char>, allocator<char>>& other);

template<>
__cxx11::basic_string<char, char_traits<char>, allocator<char>>&
__cxx11::basic_string<char, char_traits<char>, allocator<char>>::append(const char* s);

template<>
__cxx11::basic_string<char, char_traits<char>, allocator<char>>&
__cxx11::basic_string<char, char_traits<char>, allocator<char>>::operator+=(const char* s);

template<>
__cxx11::basic_string<char, char_traits<char>, allocator<char>>::basic_string(
    const __cxx11::basic_string<char, char_traits<char>, allocator<char>>& other);

}  // namespace std
