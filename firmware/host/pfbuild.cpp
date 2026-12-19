// picosid-grue: every 6581 chip profile built with residfp in RESIDFP_SAMPLED mode (as the
// board will build the profile in use), timed, and written out for host/pfcompare.py to
// compare with pfexport's full builds.
//
//   pfbuild <outdir> [rate divider]
//   pfbuild -8 <outdir> [rate divider]     the 8580 profiles (pf8580_params blocks)
//   <outdir>/<n>.bin: the pf6581_params block, then oscDAC[4096] and envDAC[256] (floats)
//   <outdir>/names.txt: the profile of each n
//
// Copyright 2026 Jarkko Lehti. GPL v2 or later.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <memory>
#include <string>

#include "pfprofile.h"
#include "Sampled.h"

// the heap a build takes (the board has ~170 KB): every operator new counted
namespace
{
std::size_t heapNow, heapPeak;
unsigned long entries;
}
void* operator new(std::size_t n)
{
    char* b = static_cast<char*>(std::malloc(n + 16));
    if (!b) throw std::bad_alloc();
    *reinterpret_cast<std::size_t*>(b) = n;
    heapNow += n;
    if (n >= 1024 && std::getenv("PFBUILD_ALLOCS"))
        std::fprintf(stderr, "  alloc %zu (now %zu)\n", n, heapNow);
    if (heapNow > heapPeak) heapPeak = heapNow;
    return b + 16;
}
void operator delete(void* p) noexcept
{
    if (!p) return;
    char* b = static_cast<char*>(p) - 16;
    heapNow -= *reinterpret_cast<std::size_t*>(b);
    std::free(b);
}
void* operator new[](std::size_t n) { return operator new(n); }
void operator delete[](void* p) noexcept { operator delete(p); }
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { operator delete(p); }

#ifndef RESIDFP_SAMPLED
#error "pfbuild is the RESIDFP_SAMPLED build"
#endif

int main(int argc, char** argv)
{
    bool is8580 = false;
    if (argc > 1 && std::string(argv[1]) == "-8")
    {
        is8580 = true;
        argv++;
        argc--;
    }
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: pfbuild <outdir> [rate divider]\n");
        return 1;
    }
    const std::string out = argv[1];
    const int div = argc > 2 ? std::atoi(argv[2]) : 3;
    FILE* names = std::fopen((out + "/names.txt").c_str(), "w");
    if (!names) { std::perror("names.txt"); return 1; }
    std::unique_ptr<pf6581_params> p(new pf6581_params());
    std::unique_ptr<pf8580_params> p8(new pf8580_params());
    static float osc[4096], env[256];
    // the profile numbers of this chip, in order (<n>.bin: the n-th of them)
    for (int k = 0, i = 0; k < pf_profile_count(); k++)
    {
        if (pf_profile_is8580(k) != is8580)
            continue;
        const char* name = pf_profile_name(k);
        const auto t0 = std::chrono::steady_clock::now();
        const std::size_t before = heapNow;
        heapPeak = heapNow;
        entries = 0;
        reSIDfp::sampledProgress = [] { entries++; };
        *p = pf6581_params();
        *p8 = pf8580_params();
        if (is8580 ? !pf_build_profile8580(pf_profile8580_index(k), p8.get(), osc, env, div)
                   : !pf_build_profile(k, p.get(), osc, env, div))
            return 1;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("%-32s %7.1f ms, %6lu table entries, heap peak +%zu (kept +%zu), combined %d\n",
                    name, ms, entries, heapPeak - before, heapNow - before,
                    is8580 ? 1 : pf_profile_combined(k));
        std::fprintf(names, "%s\n", name);
        FILE* f = std::fopen((out + "/" + std::to_string(i++) + ".bin").c_str(), "wb");
        if (!f) { std::perror("bin"); return 1; }
        if (is8580)
            std::fwrite(p8.get(), sizeof(pf8580_params), 1, f);
        else
            std::fwrite(p.get(), sizeof(pf6581_params), 1, f);
        std::fwrite(osc, sizeof osc, 1, f);
        std::fwrite(env, sizeof env, 1, f);
        std::fclose(f);
    }
    std::fclose(names);
    return 0;
}
