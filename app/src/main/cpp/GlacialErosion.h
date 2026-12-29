#pragma once
#include "IceFlow.h"
#include <atomic>
#include <cstdint>
#include <future>
#include <vector>

// Sends a heightmap through an ice age: the snow line comes down, glaciers grow and carve the valleys, and then they
// melt. They carry the rock along, and leave it as moraines where they end. Their
// meltwater spreads gravel over the valleys further down. It works in the background, because this takes seconds. IceFlow moves the ice on a coarser grid, as if the terrain were a real mountain range, 15 km across.
class GlacialErosion {
public:
    struct Settings {
        float snowLine = 0.45f;  // where snow outlasts the summer at the coldest time, as a part of the highest peak
        float length = 1;        // times the usual ice age
        float quarrying = 1, abrasion = 1, sliding = 1;  // times the usual
        float moraines = 1;      // how much of the rock stays on the terrain, times the usual
        float outwash = 1;       // how much gravel the meltwater brings, times the usual
        bool keepIce = false;    // stops at the coldest time
        bool operator==(const Settings&) const = default;
    };

    // The unit is the usual height of the highest peak, in the same measure as the heights and the size.
    GlacialErosion(const std::vector<float>& heights, unsigned columns, unsigned rows, float width, float depth, float unit, const Settings& settings);
    ~GlacialErosion();  // waits for the current step
    GlacialErosion(const GlacialErosion&) = delete;
    GlacialErosion& operator=(const GlacialErosion&) = delete;

    // Writes the heights of the ground, with the ice on top, if there is something new. The first call starts the
    // work. The border stays as it is. Returns whether the heights changed. The end result doesn't depend on
    // how often this is called.
    bool update(std::vector<float>& heights);
    bool finished() const { return m_finished; }
    float progress() const { return m_progress; }  // from 0 to 1, as of the last change
    // What the ice did to every sample, as of the last change, as RGBA8: thickness of the ice, how far it is covered
    // in snow, how far the ground is scoured, and how much rock lies on the ice or was left on the ground.
    void describe(std::vector<uint32_t>& texels) const { texels = m_marks; }

private:
    // The coarse samples that make up a fine one, along one direction. Sharp ones go through all coarse samples
    // (Catmull-Rom), for the ground, and the others smooth them out (a B-spline), for ice.
    struct Blend { int at[4]; float smooth[4], sharp[4]; };
    static std::vector<Blend> blends(unsigned fine, int coarse);
    void refine(const std::vector<float>& coarse, std::vector<float>& fine, float (Blend::*weights)[4]);
    float snowLine() const;
    // Moves part of a layer from every cell to its lowest neighbour, where the surface is steeper than it holds. All
    // cells move at the same time. The amount depends on the cell and on how much too high it is.
    template <class Surface, class Amount> void slide(std::vector<float>& layer, float holds, Surface surface, Amount amount);
    void findHollows();
    void weather(float years);
    void deposit(float years);
    void runMeltwater();
    void work();
    bool step();  // of up to a few months. Returns false once the ice age is over
    void describeResult();

    unsigned m_columns, m_rows;
    Settings m_settings;
    float m_scale;    // from metres in the model to the terrain's own
    float m_cell, m_peak = 0;
    IceFlow m_flow;
    IceFlow::Settings m_flowSettings;
    float m_years = 0;
    bool m_over = false;
    std::vector<float> m_before, m_balance, m_moved;  // coarse, like the next line
    std::vector<float> m_wear;  // how fast every cell erodes, compared with the ice
    float m_lastLook = -1000;   // when that was worked out, in years
    std::vector<float> m_debris, m_till;  // metres of loose rock: carried by the ice, and on the ground as part of the bed
    float m_kept, m_gravelly;  // part of the rock that stays in the ice, and part of the rest that is coarse enough to settle again
    // For the meltwater: gravel and water since it last ran, the lowest levels that let it flow on, and where to.
    std::vector<float> m_gravel, m_water, m_level;
    std::vector<float> m_plains;  // metres of the loose rock that rivers left
    std::vector<int> m_next, m_order;
    float m_lastRun = 0;
    std::vector<Blend> m_acrossX, m_acrossY;
    std::vector<float> m_ground, m_detail, m_worn, m_ice, m_load, m_loose, m_partly;  // fine, and in metres of the model
    std::vector<float> m_result;
    std::vector<uint32_t> m_resultMarks;
    bool m_isLast = false;
    float m_resultProgress = 0;

    // The job writes these, from the result on, only while this is false, and update reads
    // them only while it is true.
    std::atomic<bool> m_ready = false;
    // Apart from those, only these are used outside of the job while it runs.
    std::vector<uint32_t> m_marks;
    bool m_finished = false;
    float m_progress = 0;
    std::atomic<bool> m_stop = false;
    std::future<void> m_job;  // last, so that it ends before the rest is gone
};
