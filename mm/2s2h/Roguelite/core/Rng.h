#pragma once
#include <cstdint>

namespace Roguelite {

// SplitMix64. std:: distributions differ between compilers, so shared seeds need our own.
class Rng {
  public:
    explicit Rng(uint64_t seed) : state(seed) {
    }
    uint64_t Next() {
        uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    // Inclusive range
    int Range(int lo, int hi) {
        return lo + static_cast<int>(Next() % static_cast<uint64_t>(hi - lo + 1));
    }
    bool Chance(int percent) {
        return Range(1, 100) <= percent;
    }
    // Independent stream, so changing one generator does not reshuffle the others.
    static Rng Stream(uint32_t seed, uint32_t stream, uint32_t index = 0) {
        Rng mix((static_cast<uint64_t>(seed) << 32) ^ (static_cast<uint64_t>(stream) << 16) ^ index);
        return Rng(mix.Next());
    }

  private:
    uint64_t state;
};

} // namespace Roguelite
