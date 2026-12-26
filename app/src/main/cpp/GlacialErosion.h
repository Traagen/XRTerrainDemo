#pragma once
#include "IceFlow.h"
#include <atomic>
#include <cstdint>
#include <future>
#include <vector>

// Sends a heightmap through an ice age: the snow line comes down, glaciers grow and carve the valleys, and then they
// melt. They carry the rock along, and leave it as moraines where they end. It works in the background, because this takes seconds. IceFlow moves the ice on a coarser grid, as if the terrain were a real mountain range, 15 km across.
class GlacialErosion {
public:
    struct Settings {
        float snowLine;   // where snow outlasts the summer at the coldest time, as a part of the highest peak
        float length;     // times the usual ice age
        float quarrying, abrasion, sliding;  // times the usual
        float moraines;   // how much of the rock stays on the terrain, times the usual
        bool keepIce;     // stops at the coldest time
    };

    // The unit is the usual height of the highest peak, in the same measure as the heights and the size.
    GlacialErosion(const std::vector<float>& heights, unsigned columns, unsigned rows, float width, float depth, float unit, const Settings& settings);
    ~GlacialErosion() { m_stop = true; }  // waits for the current step
    GlacialErosion(const GlacialErosion&) = delete;
    GlacialErosion& operator=(const GlacialErosion&) = delete;

    // Only changes the measure of the heights.
    void rescale(float factor) { m_scale *= factor; }
    // Writes the heights of the ground, with the ice on top, if there is something new, and starts to work on what
    // comes next. The border stays as it is. Returns whether the heights changed. The end result doesn't depend on
    // how often this is called.
    bool update(std::vector<float>& heights);
    bool finished() const { return m_finished; }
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
    void weather(float years);
    void deposit(float years);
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
    std::vector<float> m_debris, m_till;  // metres of loose rock: carried by the ice, and on the ground as part of the bed
    float m_kept;                         // part of the rock that isn't washed away
    std::vector<Blend> m_acrossX, m_acrossY;
    std::vector<float> m_ground, m_detail, m_worn, m_ice, m_load, m_loose, m_partly;  // fine, and in metres of the model
    std::vector<float> m_result;
    std::vector<uint32_t> m_resultMarks;

    // Only these are used outside of the job while it runs.
    std::vector<uint32_t> m_marks;
    bool m_finished = false;
    std::atomic<bool> m_stop = false;
    std::future<void> m_job;  // last, so that it ends before the rest is gone
};
