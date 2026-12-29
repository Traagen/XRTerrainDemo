#pragma once
#include <cstddef>
#include <vector>

// Mountain ranges made of noise. Smooth noise is folded where it crosses zero, which turns those lines into crests, and
// smaller copies are added, mostly on the high ground (Musgrave's ridged multifractal). More noise bends the result, so that
// the ranges wind and vary in width.
class RidgedNoise {
public:
    struct Settings {
        float size = 1;          // distance between ranges, times the usual
        float sharpness = 0.8f;  // of the crests, from 0 to 1
        float roughness = 0.5f;  // strength of each copy compared to the one before
        float bend = 1;          // times the usual
        bool operator==(const Settings&) const = default;
    };
    // Changing the size of the area keeps the middle for the same seed.
    RidgedNoise(unsigned columns, unsigned rows, float width, float depth, const Settings& settings, unsigned seed);

    // Fills a grid of columns x rows. Progress from 0 to 1 adds the copies, from large to small.
    void evaluate(float progress, std::vector<float>& grid) const;

private:
    size_t m_samples;
    std::vector<std::vector<float>> m_layers;
};
