#include "SpectralNoise.h"
#include <algorithm>
#include <cmath>
#include <random>

#define POCKETFFT_NO_MULTITHREADING
#if defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4702 4127)
#endif
#include "third_party/pocketfft_hdronly.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace {
// The white noise always has this many points a side. Taking its longest waves suits any grid.
constexpr int kNoiseSize = 512;
constexpr float kFirstOctave = -1;

using Complex = std::complex<float>;

pocketfft::stride_t strides(size_t rowLength, size_t element) { return {ptrdiff_t(rowLength * element), ptrdiff_t(element)}; }

// Keeps the last result, because only the filter changes while the user adjusts it.
const std::vector<Complex>& transformedWhiteNoise(unsigned seed) {
    static std::vector<Complex> waves;
    static unsigned wavesSeed = 0;
    if (!waves.empty() && wavesSeed == seed) return waves;
    wavesSeed = seed;
    std::mt19937 random(seed);
    std::normal_distribution<float> normal;
    std::vector<float> noise(size_t(kNoiseSize) * kNoiseSize);
    for (float& n : noise) n = normal(random);
    constexpr size_t half = kNoiseSize / 2 + 1;
    waves.resize(half * kNoiseSize);
    pocketfft::r2c<float>({kNoiseSize, kNoiseSize}, strides(kNoiseSize, sizeof(float)), strides(half, sizeof(Complex)), {0, 1},
                          pocketfft::FORWARD, noise.data(), waves.data(), 1.0f / kNoiseSize);
    return waves;
}
}

SpectralNoise::SpectralNoise(unsigned columns, unsigned rows, float width, float depth, const Settings& settings, unsigned seed)
    : m_columns(columns), m_rows(rows), m_allColumns(unsigned(pocketfft::detail::util::good_size_real(columns))),
      m_allRows(unsigned(pocketfft::detail::util::good_size_cmplx(rows))), m_waves(size_t(m_allColumns / 2 + 1) * m_allRows),
      m_faded(m_waves.size()), m_all(size_t(m_allColumns) * m_allRows) {
    const float side = std::min(width, depth);
    width *= float(m_allColumns) / columns;
    depth *= float(m_allRows) / rows;
    const std::vector<Complex>& noise = transformedWhiteNoise(seed);
    const float longest = 1 / settings.features;
    const int limitX = std::min(int(m_allColumns), kNoiseSize), limitY = std::min(int(m_allRows), kNoiseSize);
    for (int row = 0; row < int(m_allRows); ++row) {
        const int y = 2 * row <= int(m_allRows) ? row : row - int(m_allRows);  // the second half holds negative frequencies
        for (int x = 0; 2 * x < limitX; ++x) {
            if ((x == 0 && y == 0) || 2 * std::abs(y) >= limitY) continue;  // the average, or too short for a grid
            // Waves for each shorter side, so that features are as long as they are wide on any rectangle.
            const float frequency = std::hypot(x * side / width, y * side / depth);
            const Complex value = noise[size_t(y < 0 ? y + kNoiseSize : y) * (kNoiseSize / 2 + 1) + x];
            Wave& wave = m_waves[size_t(row) * (m_allColumns / 2 + 1) + x];
            wave = {value * std::pow(std::hypot(frequency, longest), -settings.slope), std::log2(frequency)};
            m_lastOctave = std::max(m_lastOctave, wave.octave);
        }
    }
}

void SpectralNoise::evaluate(float progress, std::vector<float>& grid) {
    // Each wave fades in while the limit passes over the octave above it.
    const float limit = kFirstOctave + (m_lastOctave + 1 - kFirstOctave) * progress;
    for (size_t i = 0; i < m_waves.size(); ++i) m_faded[i] = m_waves[i].value * std::clamp(limit - m_waves[i].octave, 0.0f, 1.0f);
    pocketfft::c2r<float>({m_allRows, m_allColumns}, strides(m_allColumns / 2 + 1, sizeof(Complex)), strides(m_allColumns, sizeof(float)), {0, 1},
                          pocketfft::BACKWARD, m_faded.data(), m_all.data(), 1.0f);
    grid.resize(size_t(m_columns) * m_rows);
    for (size_t row = 0; row < m_rows; ++row) std::copy_n(&m_all[row * m_allColumns], m_columns, &grid[row * m_columns]);
}
