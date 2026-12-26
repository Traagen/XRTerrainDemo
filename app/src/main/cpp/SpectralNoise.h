#pragma once
#include <complex>
#include <vector>

// Terrain-like noise made with Fourier transforms. White noise is split into its waves, the short
// waves are weakened as in pink noise, and what is left is turned back into a grid.
class SpectralNoise {
public:
    // Slope is how fast waves weaken: their strength is 1 / frequency^slope. 0 leaves white noise.
    // Waves longer than the feature size, in shorter sides of the area, don't get any stronger.
    // Changing the size of the area keeps the general shape for the same seed.
    SpectralNoise(unsigned columns, unsigned rows, float width, float depth, float slope, float featureSize, unsigned seed);

    // Fills a grid of columns x rows. Progress from 0 to 1 adds the waves, from long to short.
    void evaluate(float progress, std::vector<float>& grid);

private:
    struct Wave { std::complex<float> value; float octave; };  // log2 of the frequency

    unsigned m_columns, m_rows;          // of the caller's grid
    unsigned m_allColumns, m_allRows;    // a little larger, because transforms of some sizes are slow
    float m_lastOctave = 0;
    std::vector<Wave> m_waves;  // half of them, since the other half mirrors it
    std::vector<std::complex<float>> m_faded;
    std::vector<float> m_all;
};
