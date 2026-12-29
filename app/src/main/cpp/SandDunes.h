#pragma once
#include <atomic>
#include <future>
#include <vector>

// Sand that the wind piles up into dunes (Werner's model). It picks up small amounts in random places, and drops them a
// short way downwind. Sand stays more easily where there is sand already, and behind dunes, where there is no wind. The rest
// follows from that: dunes grow, move, take in smaller ones, and get a gentle side and a steep one. What leaves at
// one side comes back at the other. It works in the background.
class SandDunes {
public:
    struct Settings {
        float sand = 1;       // average depth, times the usual
        float direction = 0;  // where the wind blows to, in degrees from the right to the back
        float swing = 0;      // how far the wind turns to either side, in degrees
        bool operator==(const Settings&) const = default;
    };
    // Short, so that dunes move smoothly.
    static constexpr unsigned kUsualGusts = 4800, kGustsAtOnce = 24;

    SandDunes(unsigned columns, unsigned rows, const Settings& settings, unsigned seed);
    ~SandDunes() { m_stop = true; }  // waits for the current gust
    SandDunes(const SandDunes&) = delete;
    SandDunes& operator=(const SandDunes&) = delete;

    // Writes the heights, with 1 for a sample's width, times a scale, if there is something new. Then it lets the wind
    // blow for some more gusts. Returns whether the heights changed.
    bool update(std::vector<float>& heights, float scale, unsigned gusts);
    unsigned gusts() const { return m_shownGusts; }
    unsigned startedGusts() const { return m_startedGusts; }  // with those that are still in progress
    // How much of the ground shows between the dunes, from 0 to 1.
    const std::vector<float>& bare() const { return m_shownBare; }

private:
    static constexpr int kReach = 40;  // samples that the shelter of a dune can be long
    struct Offset { int x, y; };

    void blow();
    void aim(float degrees);
    int moved(int x, int y, Offset by) const;
    bool sheltered(int x, int y) const;
    void take(int i);
    void put(int i);
    void describe();

    int m_columns, m_rows;
    Settings m_settings;
    unsigned m_seed;
    std::vector<float> m_heights;
    std::vector<int> m_around;       // the neighbours of every sample
    Offset m_upwind[kReach], m_hop;  // for the current wind
    struct Place { int at[4]; float weights[4]; };
    std::vector<Place> m_places;     // where the result takes every sample from
    std::vector<float> m_result, m_resultBare, m_partly;
    unsigned m_gusts = 0;

    // Only these are used outside of the job while it runs.
    std::vector<float> m_shownBare;
    unsigned m_shownGusts = 0, m_startedGusts = 0;
    std::atomic<bool> m_stop = false;
    std::future<void> m_job;  // last, so that it ends before the rest is gone
};
