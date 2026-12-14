#pragma once

// pluginval strictness level 9 runs processBlock() with allocations disabled.
// These tests mirror that check. Include this header in exactly one translation
// unit per test binary: it replaces the global allocator. Only allocations on
// the thread that opened a Watch are counted, so JUCE and the AI worker do not
// create false positives. Direct malloc calls and aligned new are not counted;
// the audio path uses neither.

#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <new>

namespace defb_test
{
    inline thread_local bool watching = false;
    inline std::atomic<int> allocations { 0 };

    struct Watch
    {
        Watch() : previous (watching)
        {
            allocations.store (0, std::memory_order_relaxed);
            watching = true;
        }

        ~Watch() { watching = previous; }

        int count() const { return allocations.load (std::memory_order_relaxed); }

    private:
        bool previous;
    };

    // Positive control: a watch that does not see an allocation would make
    // every check pass without testing anything. A direct call cannot be
    // elided by the compiler.
    inline bool watchWorks()
    {
        Watch watch;
        void* probe = ::operator new (16);
        ::operator delete (probe);
        return watch.count() > 0;
    }
}

void* operator new (std::size_t bytes)
{
    if (defb_test::watching)
        defb_test::allocations.fetch_add (1, std::memory_order_relaxed);

    if (void* p = std::malloc (bytes == 0 ? 1 : bytes))
        return p;

    throw std::bad_alloc();
}

void* operator new[] (std::size_t bytes) { return ::operator new (bytes); }

// GCC cannot see that this delete matches the new above and warns at every
// call site (-Wmismatched-new-delete). The pair is correct: both use malloc
// and free.
#if defined(__GNUC__) && ! defined(__clang__)
 #pragma GCC diagnostic push
 #pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }
#if defined(__GNUC__) && ! defined(__clang__)
 #pragma GCC diagnostic pop
#endif
