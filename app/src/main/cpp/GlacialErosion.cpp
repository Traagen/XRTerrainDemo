#include "GlacialErosion.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <queue>
#include <utility>

namespace {
constexpr float kResultEvery = 0.012f; // seconds, for about one new result each frame
// The model's measures, in metres. Together they make the usual terrain as steep in the model as it looks.
constexpr float kShortSide = 15000, kUsualPeak = 2571;
constexpr float kCellsAcross = 60, kMostCells = 8000;
constexpr float kCooling = 60, kCold = 240, kLastMelt = 100;  // years
// The ice retreats in stages, and builds moraines during the pauses. How far the snow line has gone up to the peak by then.
struct Stage { float years, risen; };
constexpr Stage kWarming[] = {{8, 0.3f}, {30, 0.3f}, {38, 0.6f}, {60, 0.6f}, {75, 1}};
constexpr float kWarmingTime = 75;
constexpr float kBalance = 0.015f;    // metres of ice a year, for each metre above or below the snow line
constexpr float kMostSnow = 2.5f, kMostMelt = 12;
constexpr float kErosionSpeed = 13;   // stands in for the many thousands of years that real glaciers take
constexpr float kDeepest = 200;       // metres that the ice digs a hollow below its outlet
constexpr float kLookEvery = 1;       // years
constexpr int kIterations = 2;
constexpr float kSnowHolds = 0.7f, kLooseSnow = 30;  // steepest slope, and metres of ice that can still avalanche
constexpr float kRockHolds = 1.2f;
constexpr float kLooseRockHolds = 0.6f;
constexpr float kKept = 0.15f;        // meltwater gets the rest of the rock
constexpr float kGravel = 0.15f;      // part of that which is gravel. Finer rock leaves with the rivers
constexpr float kRunEvery = 2;        // years
constexpr float kPlainSlope = 0.04f;  // of the plains that rivers build
constexpr int kSpreads = 6;           // times that a river shifts sideways in between
constexpr float kSettles = 0.15f;     // most of its gravel that a river leaves in one cell
constexpr float kCuts = 0.25f, kFullRiver = 1000;  // how much loose rock a river takes from its bed, and metres of water from one cell for that
constexpr float kCarries = 25;        // metres of ice. Thinner ice drops its rock
constexpr float kDropTime = 4, kMeltsOut = 0.3f;  // years, and the part of the rock in melting ice that ends up on the ground
constexpr float kPolish = 60;         // metres of erosion that remove the small bumps

uint32_t toByte(float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); }

float cellSize(unsigned columns, float width, float depth) {
    const float side = std::min(width, depth);
    return std::max({side / kCellsAcross, std::sqrt(width * depth / kMostCells), width / (columns - 1)});
}

int cells(float length, float cell) { return std::max(int(std::lround(length / cell)) + 1, 8); }

// Averages the fine samples around every coarse one.
std::vector<float> coarsen(const std::vector<float>& fine, unsigned columns, unsigned rows, int w, int h, float scale) {
    std::vector<float> sums(size_t(w) * h, 0.0f), weights(sums.size(), 0.0f);
    for (unsigned y = 0; y < rows; ++y)
        for (unsigned x = 0; x < columns; ++x) {
            const float cx = float(x) * (w - 1) / (columns - 1), cy = float(y) * (h - 1) / (rows - 1);
            const int c = std::min(int(cx), w - 2), r = std::min(int(cy), h - 2);
            const float fx = cx - c, fy = cy - r;
            for (int i = 0; i < 4; ++i) {
                const float weight = (i & 1 ? fx : 1 - fx) * (i & 2 ? fy : 1 - fy);
                const size_t at = size_t(r + (i >> 1)) * w + c + (i & 1);
                sums[at] += weight * fine[size_t(y) * columns + x] * scale;
                weights[at] += weight;
            }
        }
    for (size_t i = 0; i < sums.size(); ++i) sums[i] /= std::max(weights[i], 1e-6f);
    return sums;
}
}

GlacialErosion::GlacialErosion(const std::vector<float>& heights, unsigned columns, unsigned rows, float width, float depth, float unit, const Settings& settings)
    : m_columns(columns), m_rows(rows), m_settings(settings), m_scale(unit / kUsualPeak),
      m_cell(cellSize(columns, width, depth) * kShortSide / std::min(width, depth)),
      m_flow([&] {
          const int w = cells(width, cellSize(columns, width, depth)), h = cells(depth, cellSize(columns, width, depth));
          return IceFlow(w, h, m_cell, coarsen(heights, columns, rows, w, h, 1 / m_scale));
      }()),
      m_before(m_flow.bed()), m_balance(m_before.size()), m_moved(m_before.size()), m_wear(m_before.size()), m_debris(m_before.size()), m_till(m_before.size()),
      m_kept(std::min(kKept * settings.moraines, 1.0f)), m_gravelly(std::min(kGravel * settings.outwash, 1.0f)),
      m_gravel(m_before.size()), m_water(m_before.size()), m_level(m_before.size()), m_plains(m_before.size()), m_next(m_before.size()),
      m_acrossX(blends(columns, m_flow.columns())), m_acrossY(blends(rows, m_flow.rows())),
      m_ground(heights), m_marks(heights.size(), 0) {
    m_peak = std::max(*std::max_element(m_before.begin(), m_before.end()), 1.0f);
    for (float& h : m_ground) h /= m_scale;
    m_result = m_ground;
    m_resultMarks = m_marks;
    refine(m_before, m_detail, &Blend::sharp);
    for (size_t i = 0; i < m_ground.size(); ++i) m_detail[i] = m_ground[i] - m_detail[i];

    const float finer = m_cell / 500;
    m_flowSettings.relaxFlow = std::min(0.2f * finer * finer, 0.1f);
    m_flowSettings.relaxSliding = m_flowSettings.relaxFlow / 2;
    m_flowSettings.mostSpeed = 250;
    m_flowSettings.sliding *= settings.sliding;
    m_flowSettings.quarrying *= settings.quarrying;
    m_flowSettings.abrasion *= settings.abrasion;
}

GlacialErosion::~GlacialErosion() {
    m_stop = true;
    m_ready = false;  // in case the job waits for this
    m_ready.notify_one();
}

std::vector<GlacialErosion::Blend> GlacialErosion::blends(unsigned fine, int coarse) {
    std::vector<Blend> result(fine);
    for (unsigned i = 0; i < fine; ++i) {
        const float position = float(i) * (coarse - 1) / (fine - 1);
        const int first = std::min(int(position), coarse - 2);
        const float t = position - first, u = 1 - t;
        Blend& b = result[i];
        for (int k = 0; k < 4; ++k) b.at[k] = std::clamp(first + k - 1, 0, coarse - 1);
        b.smooth[0] = u * u * u / 6;
        b.smooth[1] = (4 - 6 * t * t + 3 * t * t * t) / 6;
        b.smooth[2] = (4 - 6 * u * u + 3 * u * u * u) / 6;
        b.smooth[3] = t * t * t / 6;
        b.sharp[0] = -t * u * u / 2;
        b.sharp[1] = (2 - 5 * t * t + 3 * t * t * t) / 2;
        b.sharp[2] = (2 - 5 * u * u + 3 * u * u * u) / 2;
        b.sharp[3] = -u * t * t / 2;
    }
    return result;
}

void GlacialErosion::refine(const std::vector<float>& coarse, std::vector<float>& fine, float (Blend::*weights)[4]) {
    const size_t w = m_columns;
    m_partly.resize(w * m_flow.rows());
    for (int r = 0; r < m_flow.rows(); ++r) {
        const float* from = &coarse[size_t(r) * m_flow.columns()];
        for (size_t x = 0; x < w; ++x) {
            const Blend& b = m_acrossX[x];
            const auto& weight = b.*weights;
            m_partly[r * w + x] = weight[0] * from[b.at[0]] + weight[1] * from[b.at[1]] + weight[2] * from[b.at[2]] + weight[3] * from[b.at[3]];
        }
    }
    fine.resize(w * m_rows);
    for (size_t y = 0; y < m_rows; ++y) {
        const Blend& b = m_acrossY[y];
        const auto& weight = b.*weights;
        const float *r0 = &m_partly[b.at[0] * w], *r1 = &m_partly[b.at[1] * w], *r2 = &m_partly[b.at[2] * w], *r3 = &m_partly[b.at[3] * w];
        float* to = &fine[y * w];
        for (size_t x = 0; x < w; ++x) to[x] = weight[0] * r0[x] + weight[1] * r1[x] + weight[2] * r2[x] + weight[3] * r3[x];
    }
}

// Comes down from the peak, stays, and goes back up to well above it.
float GlacialErosion::snowLine() const {
    const float cold = m_peak * m_settings.snowLine;
    const float end = kCooling + kCold * m_settings.length;
    if (m_years < kCooling) return m_peak + (cold - m_peak) * m_years / kCooling;
    if (m_years < end) return cold;
    Stage before{0, 0};
    for (const Stage& next : kWarming) {
        const float years = m_years - end;
        if (years < next.years) return cold + (m_peak - cold) * (before.risen + (next.risen - before.risen) * (years - before.years) / (next.years - before.years));
        before = next;
    }
    return m_peak + 500;
}

bool GlacialErosion::update(std::vector<float>& heights) {
    if (m_finished) return false;
    if (!m_job.valid()) m_job = std::async(std::launch::async, [this] { work(); });
    if (!m_ready) return false;
    for (unsigned y = 1; y + 1 < m_rows; ++y)
        for (size_t i = size_t(y) * m_columns + 1; i + 1 < size_t(y + 1) * m_columns; ++i) heights[i] = m_result[i] * m_scale;
    std::swap(m_marks, m_resultMarks);
    m_finished = m_isLast;
    m_progress = m_resultProgress;
    m_ready = false;
    m_ready.notify_one();
    return true;
}

// Goes through the whole ice age without waiting for anyone, and shows how far it is whenever the last result was taken.
void GlacialErosion::work() {
    using Clock = std::chrono::steady_clock;
    auto last = Clock::now();
    while (!m_stop) {
        const bool more = step();
        if (more && (m_ready || std::chrono::duration<float>(Clock::now() - last).count() < kResultEvery)) continue;
        while (m_ready && !m_stop) m_ready.wait(true);  // only the last result has to be seen
        if (m_stop) return;
        describeResult();
        m_isLast = !more;
        m_resultProgress = std::min(m_years / (kCooling + kCold * m_settings.length + (m_settings.keepIce ? 0 : kWarmingTime + kLastMelt)), 1.0f);
        m_ready = true;
        if (!more) return;
        last = Clock::now();
    }
}

bool GlacialErosion::step() {
    auto &ice = m_flow.ice(), &bed = m_flow.bed();
    const int w = m_flow.columns(), h = m_flow.rows();
    m_flow.updateFlow(m_flowSettings, kIterations);
    const float years = std::min(m_flow.longestStep(), 1.0f);
    m_flow.move(years, m_debris);
    if (m_years - m_lastLook >= kLookEvery) findHollows();
    m_flow.erode(m_flowSettings, years, m_wear);
    for (size_t i = 0; i < m_debris.size(); ++i) {
        // Loose rock goes first, and none of it is lost this time.
        const float eroded = m_flow.eroded()[i], loose = std::min(eroded, m_till[i]);
        m_till[i] -= loose;
        m_plains[i] = std::min(m_plains[i], m_till[i]);
        m_debris[i] += loose + (eroded - loose) * m_kept;
        m_gravel[i] += (eroded - loose) * (1 - m_kept) * m_gravelly;
    }
    const float line = snowLine();
    for (size_t i = 0; i < ice.size(); ++i) m_balance[i] = std::clamp((bed[i] + ice[i] - line) * kBalance, -kMostMelt, kMostSnow);
    for (size_t i = 0; i < ice.size(); ++i) m_water[i] += std::min(std::max(-m_balance[i], 0.0f) * years, ice[i]);
    m_flow.addIce(m_balance, years);
    weather(years);
    deposit(years);
    // Ice that reaches the border falls off the edge of the world.
    for (std::vector<float>* layer : {&ice, &m_debris}) {
        for (int c = 0; c < w; ++c) (*layer)[c] = (*layer)[size_t(h - 1) * w + c] = 0;
        for (int r = 0; r < h; ++r) (*layer)[size_t(r) * w] = (*layer)[size_t(r) * w + w - 1] = 0;
    }
    m_years += years;

    const float coldest = kCooling + kCold * m_settings.length;
    if (m_settings.keepIce) {
        m_over = m_years >= coldest;
    } else if (m_years >= coldest + kWarmingTime) {
        m_over = m_years >= coldest + kWarmingTime + kLastMelt || *std::max_element(ice.begin(), ice.end()) < 1;
        if (m_over) {
            std::fill(ice.begin(), ice.end(), 0.0f);
            deposit(1000);
        }
    }
    if (m_settings.outwash > 0 && (m_over || m_years - m_lastRun >= kRunEvery)) runMeltwater();
    return !m_over;
}

// Water can't wash the rock out of a deep hollow, so it covers the bed there and protects it. The deeper a hollow is
// below the lowest way out, the slower the ice digs on.
void GlacialErosion::findHollows() {
    m_lastLook = m_years;
    const auto& bed = m_flow.bed();
    const int w = m_flow.columns(), h = m_flow.rows();
    // Works inwards from the border, always from the lowest cell so far, to find the level that water would stand at.
    using Entry = std::pair<float, int>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
    std::fill(m_wear.begin(), m_wear.end(), -1.0f);
    auto reach = [&](int i, float level) {
        m_wear[i] = kErosionSpeed * std::clamp(1 - (level - bed[i]) / kDeepest, 0.0f, 1.0f);
        open.push({level, i});
    };
    for (int r = 0; r < h; ++r)
        for (int c = 0; c < w; ++c)
            if (r == 0 || c == 0 || r == h - 1 || c == w - 1) reach(r * w + c, bed[r * w + c]);
    while (!open.empty()) {
        const auto [level, i] = open.top();
        open.pop();
        const int c = i % w, r = i / w;
        for (int y = std::max(r - 1, 0); y <= std::min(r + 1, h - 1); ++y)
            for (int x = std::max(c - 1, 0); x <= std::min(c + 1, w - 1); ++x)
                if (const int to = y * w + x; m_wear[to] < 0) reach(to, std::max(bed[to], level));
    }
}

// Leaves rock behind where the ice gets thin, which is along its sides and at its end, and some where it melts.
void GlacialErosion::deposit(float years) {
    const auto& ice = m_flow.ice();
    for (size_t i = 0; i < m_debris.size(); ++i) {
        if (m_debris[i] <= 0) continue;
        const float thin = std::max(1 - ice[i] / kCarries, 0.0f) / kDropTime;
        const float melted = std::max(-m_balance[i], 0.0f) * kMeltsOut / (ice[i] + kCarries);
        const float dropped = ice[i] > 0 ? m_debris[i] * std::min((thin + melted) * years, 1.0f) : m_debris[i];
        m_debris[i] -= dropped;
        m_till[i] += dropped;
        m_flow.bed()[i] += dropped;
    }
}

template <class Surface, class Amount>
void GlacialErosion::slide(std::vector<float>& layer, float holds, Surface surface, Amount amount) {
    const int w = m_flow.columns(), h = m_flow.rows();
    std::fill(m_moved.begin(), m_moved.end(), 0.0f);
    for (int r = 1; r + 1 < h; ++r)
        for (int c = 1; c + 1 < w; ++c) {
            const int i = r * w + c;
            int lowest = i;
            float slope = holds;
            const float here = surface(i);
            for (int to : {i - 1, i + 1, i - w, i + w})
                if (const float s = (here - surface(to)) / m_cell; s > slope) { slope = s; lowest = to; }
            if (lowest == i) continue;
            const float moved = amount(i, (slope - holds) * m_cell);
            m_moved[i] -= moved;
            m_moved[lowest] += moved;
        }
    for (size_t i = 0; i < layer.size(); ++i) layer[i] += m_moved[i];
}

// Snow slides off steep slopes, and rock that the ice has undercut comes down.
void GlacialErosion::weather(float years) {
    auto &ice = m_flow.ice(), &bed = m_flow.bed();
    slide(ice, kSnowHolds, [&](int i) { return bed[i] + ice[i]; }, [&](int i, float excess) {
        return ice[i] < kLooseSnow ? std::min(ice[i], excess * 0.5f) * std::min(years, 1.0f) : 0.0f;
    });
    slide(m_till, kLooseRockHolds, [&](int i) { return bed[i]; }, [&](int i, float excess) { return std::min(m_till[i], excess * std::min(years * 0.2f, 0.2f)); });
    for (size_t i = 0; i < bed.size(); ++i) {
        bed[i] += m_moved[i];
        m_plains[i] = std::min(m_plains[i], m_till[i]);
    }
    slide(bed, kRockHolds, [&](int i) { return bed[i]; }, [&](int, float excess) { return excess * std::min(years * 0.02f, 0.2f); });
    for (size_t i = 0; i < bed.size(); ++i) {
        if (m_moved[i] < 0) {
            m_till[i] = std::max(m_till[i] + m_moved[i], 0.0f);
            m_plains[i] = std::min(m_plains[i], m_till[i]);
        }
        if (m_moved[i] <= 0 || ice[i] < kLooseSnow) continue;
        // It landed on a glacier, which carries it along.
        bed[i] -= m_moved[i];
        m_debris[i] += m_moved[i] * m_kept;
    }
    // The surface that the terrain stands on is as low as it goes.
    for (float& b : bed) b = std::max(b, 0.0f);
}

// Sends the water and gravel of the last years down to the border, along and under the ice, and then over the ground.
void GlacialErosion::runMeltwater() {
    m_lastRun = m_years;
    const auto& ice = m_flow.ice();
    auto& bed = m_flow.bed();
    const int w = m_flow.columns(), h = m_flow.rows();
    // Works inwards from the border, always from the lowest cell so far. Every cell flows to the one that it was reached
    // from. Hollows and flat ground get a level with just enough slope for a river, up to which it can fill them.
    using Entry = std::pair<float, int>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
    std::fill(m_next.begin(), m_next.end(), -2);
    m_order.clear();
    for (int r = 0; r < h; ++r)
        for (int c = 0; c < w; ++c) {
            if (r > 0 && c > 0 && r < h - 1 && c < w - 1) continue;
            const int i = r * w + c;
            m_next[i] = -1;
            m_level[i] = bed[i];
            open.push({m_level[i], i});
        }
    while (!open.empty()) {
        const int i = open.top().second;
        open.pop();
        m_order.push_back(i);
        const int c = i % w, r = i / w;
        for (int y = std::max(r - 1, 0); y <= std::min(r + 1, h - 1); ++y)
            for (int x = std::max(c - 1, 0); x <= std::min(c + 1, w - 1); ++x) {
                const int to = y * w + x;
                if (m_next[to] != -2) continue;
                const float distance = m_cell * (x != c && y != r ? 1.414f : 1);
                m_next[to] = i;
                m_level[to] = std::max(bed[to] + ice[to], m_level[i] + kPlainSlope * distance);
                open.push({m_level[to], to});
            }
    }
    // Then the other way, so that everything upstream of a cell comes before it.
    for (auto at = m_order.rbegin(); at != m_order.rend(); ++at) {
        const int i = *at, next = m_next[i];
        if (next >= 0) {
            if (ice[i] <= 0) {
                const float room = m_level[i] - bed[i];
                float change = std::min(m_gravel[i] * kSettles, room);
                // Where it is steeper, the river cuts into loose rock instead, such as moraines in its way.
                if (room <= 0) change = -std::min(m_till[i], (bed[i] - m_level[next]) * kCuts * std::min(m_water[i] / kFullRiver, 1.0f));
                bed[i] += change;
                m_till[i] += change;
                m_gravel[i] -= change;
                m_plains[i] = std::clamp(m_plains[i] + change, 0.0f, m_till[i]);
            }
            m_gravel[next] += m_gravel[i];
            m_water[next] += m_water[i];
        }
        m_gravel[i] = m_water[i] = 0;
    }
    for (int k = 0; k < kSpreads; ++k) {
        slide(m_plains, kPlainSlope, [&](int i) { return bed[i] + ice[i]; }, [&](int i, float excess) { return ice[i] > 0 ? 0.0f : std::min(m_plains[i], excess * 0.3f); });
        for (size_t i = 0; i < bed.size(); ++i) {
            bed[i] += m_moved[i];
            m_till[i] = std::max(m_till[i] + m_moved[i], 0.0f);
        }
    }
}

void GlacialErosion::describeResult() {
    for (size_t i = 0; i < m_moved.size(); ++i) m_moved[i] = m_flow.bed()[i] - m_before[i];
    refine(m_moved, m_worn, &Blend::sharp);
    refine(m_flow.ice(), m_ice, &Blend::smooth);
    refine(m_debris, m_load, &Blend::smooth);
    refine(m_till, m_loose, &Blend::smooth);
    const float line = snowLine();
    // Fades out over the last two cells before the border.
    const float fadeX = (m_flow.columns() - 1) / (2.0f * (m_columns - 1)), fadeY = (m_flow.rows() - 1) / (2.0f * (m_rows - 1));
    for (unsigned y = 1; y + 1 < m_rows; ++y)
        for (unsigned x = 1; x + 1 < m_columns; ++x) {
            const size_t i = size_t(y) * m_columns + x;
            const float fade = std::min({1.0f, std::min(x, m_columns - 1 - x) * fadeX, std::min(y, m_rows - 1 - y) * fadeY});
            const float change = m_worn[i] * fade, loose = m_loose[i] * fade;
            // The change has the loose rock in it, but it also buries the small bumps.
            const float scoured = std::max(loose - change, 0.0f), polish = std::min((scoured + loose * 3) / kPolish, 1.0f);
            const float ground = std::max(m_ground[i] + change - m_detail[i] * polish, 0.0f);
            // The surface of the ice is smooth, so it fills the hollows and leaves the crags sticking out.
            const float surface = m_ground[i] - m_detail[i] + change + m_ice[i] * fade;
            const float ice = std::clamp(surface - ground, 0.0f, 2 * m_ice[i] * fade);
            m_result[i] = ground + ice;
            m_resultMarks[i] = toByte(ice / 60) | toByte((ground + ice - line) / 300 + 0.5f) << 8 | toByte(scoured / 200) << 16 |
                               toByte(ice > kCarries ? m_load[i] * fade / 150 : loose / 100) << 24;
        }
}
