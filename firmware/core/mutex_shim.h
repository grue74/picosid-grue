// picosid-grue: residfp-grue's WaveformCalculator locks a cache with std::mutex. Bare-metal
// newlib has no threads and no std::mutex, so give it a no-op one there. (The tables are
// built once at startup, on one core.)
#pragma once
#include <mutex>
#if !defined(_GLIBCXX_HAS_GTHREADS)
namespace std
{
struct mutex
{
    void lock() {}
    void unlock() {}
    bool try_lock() { return true; }
};
}
#endif
