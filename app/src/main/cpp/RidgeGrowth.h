#pragma once
#include <atomic>
#include <future>
#include <random>
#include <vector>

// Grows mountain ridges like the veins of a leaf, by space colonization (Runions et al.). Points are scattered over the
// land, and each pulls the nearest ridge towards itself until a ridge gets close enough. That makes branches that
// fill the space, but never meet. Once all points are reached, closer ones follow, for the spurs between the ridges.
//
// The original only makes branches. Here, every branch comes down from the ridge it left until its end reaches the
// ground, and the slopes on both sides make the land. The valleys are what remains between the branches.
// It works in the background.
class RidgeGrowth {
public:
    struct Settings {
        float summits = 3;      // where ridges start
        float spacing = 1;      // distance between the first ridges, times the usual
        float rounds = 3;       // how many times closer points follow
        float cover = 0.85f;    // part of the land with mountains, from 0 to 1
        float winding = 0.5f;   // from 0 to 1
        float steepness = 1;    // of the slopes, times the usual
        bool operator==(const Settings&) const = default;
    };

    // Heights are in parts of the unit, which is in the same measure as the size.
    RidgeGrowth(unsigned columns, unsigned rows, float width, float depth, float unit, const Settings& settings, unsigned seed);
    ~RidgeGrowth() { m_stop = true; }  // waits for the current step
    RidgeGrowth(const RidgeGrowth&) = delete;
    RidgeGrowth& operator=(const RidgeGrowth&) = delete;

    // Writes the heights, times a scale, if there is something new, and starts on the next steps. Returns whether the
    // heights changed.
    bool update(std::vector<float>& heights, float scale, unsigned stepsAtOnce);
    bool finished() const { return m_finished; }

private:
    struct Point { float x, y; };                        // in shorter sides
    struct Node { Point place; int parent; float length = 0, height = 0; };  // length: to the furthest end beyond it
    struct Target { Point place; int nearest; float distance; };

    bool suits(Point p) const;
    void scatter();
    bool grow();  // returns false once all is done
    void shape();
    float heightFrom(int node, float x, float y, float slope) const;

    int m_columns, m_rows;
    float m_width, m_depth, m_cellX, m_cellY, m_unit;
    Settings m_settings;
    std::mt19937 m_random;
    std::vector<Node> m_nodes;    // parents come before their children
    std::vector<Target> m_targets;
    size_t m_known = 0;           // nodes that the targets have been compared with
    float m_reached = 0;          // how far apart the targets of this round are
    unsigned m_round = 0;
    bool m_done = false;
    std::vector<float> m_land, m_bend, m_slopes;  // where mountains can be, and patterns for the ridges and the slopes
    std::vector<Point> m_places;  // of the samples, bent a little
    std::vector<int> m_source;    // the node that every sample gets its height from
    std::vector<float> m_result, m_moved;

    bool m_finished = false;      // only this is used outside of the job while it runs
    std::atomic<bool> m_stop = false;
    std::future<void> m_job;      // last, so that it ends before the rest is gone
};
