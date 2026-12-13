#pragma once
#include "CoreMinimal.h"
// The one deterministic generator for arrangement planning/selection, so a seed gives
// the same plans on every machine. The planner and the selector historically carried
// duplicate copies with different seed salts and different I() semantics; both streams
// are preserved bit-exactly via the Salt / bModuloI parameters (the selector passes
// 0x7777 + modulo, the planner uses the defaults) so saved-seed behaviour cannot drift.
struct FRng
{
    uint64 S;
    bool bModuloI;
    explicit FRng(uint64 Seed, uint64 Salt = 0x1234567ull, bool bInModuloI = false)
        : S(Seed * 0x9E3779B97F4A7C15ull + Salt), bModuloI(bInModuloI)
    {
        for (int32 I = 0; I < 4; ++I)
            Next();
    }
    uint64 Next()
    {
        S ^= S >> 12;
        S ^= S << 25;
        S ^= S >> 27;
        return S * 0x2545F4914F6CDD1Dull;
    }
    double U() { return double(Next() >> 11) * (1.0 / 9007199254740992.0); }
    int32 I(int32 N)
    {
        if (N <= 1)
            return 0;
        return bModuloI ? int32((Next() >> 11) % uint64(N)) : int32(U() * N) % N;
    }
    double Range(double A, double B) { return A + (B - A) * U(); }
};
