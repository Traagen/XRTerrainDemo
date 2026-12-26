#pragma once
#include <vector>

// Flowing ice on a grid, in metres and years: the integrated second-order shallow ice approximation (iSOSIA) of
// Egholm et al. (2011), "Modeling the flow of glaciers in steep terrains", doi:10.1029/2010JF001900.
//
// Unlike the plain shallow ice approximation, slow ice at the valley walls holds back the fast ice between them,
// and ice pushes and pulls on the ice further along. That is what carves U-shaped valleys and hollows. Those
// horizontal stresses are taken as the same at every depth, so that the flow can be summed up over the depth.
//
// Follows the authors' own model, spm, which is under the MIT licence: see third_party/isosia-LICENSE.txt.
class IceFlow {
public:
    struct Settings {
        float ice = 7.11e-5f;     // how easily ice deforms: A (rho g)^3, with stress in metres of ice
        float sliding = 4e-4f;    // how easily it slides over its bed, by Schoof's law
        float quarrying = 1;      // erosion by plucking rocks from the bed, mostly from steps facing uphill
        float abrasion = 1e-3f;   // erosion by grinding, which grows with the square of the speed
        float mostErosion = 0.1f; // metres a year, for each of the two
        float mostSpeed = 1000;   // metres a year. Lower limits allow longer steps where ice falls off cliffs
        // How far each iteration moves towards its result. Finer grids need less; spm suggests at most
        // 0.2 (cell / 500 m)^2 for the first and half of that for the second.
        float relaxFlow = 0.1f, relaxSliding = 0.1f, relaxStress = 0.3f;
    };

    IceFlow(int columns, int rows, float cell, std::vector<float> bed);

    // Adds or melts ice, at a rate for every cell in metres a year.
    void addIce(const std::vector<float>& balance, float years);
    // Updates the velocities. They carry over from step to step, so a few iterations each time are enough.
    void updateFlow(const Settings& settings, int iterations, int stressIterations);
    // The longest step that the current velocities allow, in years.
    float longestStep() const;
    // The ice takes along its share of what it carries, in every cell.
    void move(float years, std::vector<float>* carried = nullptr);
    // Wears down the bed. The factor speeds up erosion only, which is far slower than the ice. It can be different in
    // every cell.
    void erode(const Settings& settings, float years, const std::vector<float>& factor);

    int columns() const { return m_columns; }
    int rows() const { return m_rows; }
    std::vector<float>& ice() { return m_ice; }
    std::vector<float>& bed() { return m_bed; }
    const std::vector<float>& ice() const { return m_ice; }
    const std::vector<float>& bed() const { return m_bed; }
    // Metres that the last call of erode took from the bed.
    const std::vector<float>& eroded() const { return m_eroded; }
    float fastest() const { return m_fastest; }

private:
    using Field = std::vector<float>;
    // Values at the borders between neighbouring cells, for one of the two directions.
    struct Faces {
        Field slope, bedSlope, ice;   // along this direction
        Field creep, slip, speed;     // by deforming, by sliding, and both
        int stride;                   // from a face to the next one along the other direction
    };

    void updateSlopes();
    void updateStrain();
    void updateStress(float ice, float relax);
    void updateCreep(const Settings& settings);
    void updateSliding(const Settings& settings);

    int m_columns, m_rows;
    float m_cell, m_fastest = 0;
    Field m_bed, m_ice;
    Faces m_x, m_y;
    Field m_inside;                       // 1 in cells with ice all around, 0 elsewhere
    // In every cell: slopes of the surface and the bed, strain rates, and stresses in metres of ice.
    Field m_slopeX, m_slopeY, m_bedX, m_bedY;
    Field m_strainXX, m_strainYY, m_strainXY, m_corner;
    Field m_xx, m_yy, m_xy, m_flat;  // the last is the square of the horizontal stresses together
    Field m_xxDx, m_yyDx, m_xyDx, m_xxDy, m_yyDy, m_xyDy;
    Field m_total;                    // the square of the effective stress, averaged over the depth
    Field m_dragX, m_dragY, m_drag, m_slip, m_pressure, m_change, m_carriedChange, m_eroded;
};
