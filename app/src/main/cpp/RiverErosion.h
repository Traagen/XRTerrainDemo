#pragma once
#include <atomic>
#include <future>
#include <utility>
#include <vector>

// Raises mountains from flat ground while rivers cut into them. Where more land drains through a point, or where it is
// steeper, the river there cuts faster (the stream power law). That makes valleys that branch and join, all the way
// to the border. It works in the background, because every step has to find all rivers again.
class RiverErosion {
public:
    struct Settings {
        float uplift = 1;       // how fast the ground rises, times the usual
        float rivers = 1;       // how fast they cut, times the usual
        float hardness = 0.5f;  // how much the rock differs from place to place, from 0 to 1
        float valleys = 1;      // how far large rivers wear away their banks, times the usual
        float steepest = 44;    // degrees that slopes hold before they slide
        bool operator==(const Settings&) const = default;
    };
    static constexpr unsigned kUsualSteps = 160;

    // The unit is what a height of 1 stands for, in the same measure as the size.
    RiverErosion(unsigned columns, unsigned rows, float width, float depth, float unit, const Settings& settings, unsigned seed);
    ~RiverErosion() { m_stop = true; }  // waits for the current step
    RiverErosion(const RiverErosion&) = delete;
    RiverErosion& operator=(const RiverErosion&) = delete;

    // Writes the heights, times a scale, if there is something new, and starts on the next steps until there are
    // enough. Returns whether the heights changed.
    bool update(std::vector<float>& heights, float scale, unsigned steps, unsigned stepsAtOnce);
    unsigned steps() const { return m_shownSteps; }
    unsigned startedSteps() const { return m_startedSteps; }  // with those that are still in progress
    // How much water runs through every sample, from 0 to 1.
    const std::vector<float>& water() const { return m_shownWater; }

private:
    void findRivers();
    void step();
    void wearBanks();
    void creep();

    unsigned m_columns, m_rows;
    Settings m_settings;
    float m_cellArea;               // as a part of a square with the shorter side
    float m_steepest;               // in heights for each shorter side
    std::vector<float> m_heights, m_uplift, m_softness;
    std::vector<float> m_distances;  // from every sample to its 8 neighbours, in shorter sides
    std::vector<float> m_level, m_area, m_along;  // of the water, the land that drains through, and the distance to the next sample
    std::vector<int> m_next, m_order;    // where the water goes, and all samples from the border upstream
    std::vector<std::pair<float, int>> m_open;
    std::vector<float> m_moved, m_result, m_resultWater;
    unsigned m_steps = 0;

    // Only these are used outside of the job while it runs.
    std::vector<float> m_shownWater;
    unsigned m_shownSteps = 0, m_startedSteps = 0;
    std::atomic<bool> m_stop = false;
    std::future<void> m_job;  // last, so that it ends before the rest is gone
};
