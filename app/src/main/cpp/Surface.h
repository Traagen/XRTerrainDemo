#pragma once
#include "Common.h"
#include <vector>

// A level area to put a terrain on, such as a table top or the floor. It is a grid of square
// cells in the xz plane of its pose, with the grid's first corner at (left, top) and +y up.
class Surface {
public:
    static constexpr float kCell = 0.04f;  // metres
    struct Rectangle { float x = 0, z = 0, width = 0, depth = 0; };  // centre and size
    using Outline = std::vector<XrVector2f>;  // a closed loop of (x, z) points

    Surface(const XrPosef& pose, float left, float top, int columns, int rows, std::vector<bool> cells);
    // A rectangle around the pose, which a terrain has to cover completely, such as a pool table.
    Surface(const XrPosef& pose, float width, float depth);

    const XrPosef& pose() const { return m_pose; }
    float area() const;
    bool isWhole() const { return m_whole; }
    // The smallest rectangle around all of it.
    Rectangle bounds() const;
    // Smoothed for display: they can stray from the cells by about the size of one.
    const std::vector<Outline>& outlines() const { return m_outlines; }
    bool contains(float x, float z) const;
    // The largest rectangle around a point that stays inside the surface, up to maxArea in square metres.
    // Empty (zero width) if the point is outside. All of a whole surface, if maxArea allows it.
    Rectangle fitRectangle(float x, float z, float maxArea) const;

private:
    bool cell(int column, int row) const {
        return column >= 0 && row >= 0 && column < m_columns && row < m_rows && m_cells[size_t(row) * m_columns + column];
    }
    void findOutlines();

    XrPosef m_pose;
    float m_left, m_top;
    int m_columns, m_rows;
    float m_width, m_depth;  // of the grid, or of a whole surface, whose cells may stick out a little
    bool m_whole = false;
    std::vector<bool> m_cells;
    std::vector<Outline> m_outlines;
};
