#pragma once

// Visual Studio 18 / MSVC 19.50+ removed stdext::make_checked_array_iterator,
// which Qt 5.15 headers (qlist.h / qvector.h) still reference on MSVC.
#if defined(_MSC_VER) && _MSC_VER >= 1950
#include <cstddef>
namespace stdext {
template <class Ptr>
inline Ptr make_checked_array_iterator(Ptr p, size_t) noexcept {
    return p;
}
template <class Ptr>
inline Ptr make_unchecked_array_iterator(Ptr p) noexcept {
    return p;
}
} // namespace stdext
#endif
