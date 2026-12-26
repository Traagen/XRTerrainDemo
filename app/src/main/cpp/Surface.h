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

    const XrPosef& pose() const { return m_pose; }
    float area() const;
    // Smoothed for display: they can stray from the cells by about the size of one.
    const std::vector<Outline>& outlines() const { return m_outlines; }
    bool contains(float x, float z) const;
    // The largest rectangle around a point that stays inside the surface, up to maxArea in square metres.
    // Empty (zero width) if the point is outside.
    Rectangle fitRectangle(float x, float z, float maxArea) const;

private:
    bool cell(int column, int row) const {
        return column >= 0 && row >= 0 && column < m_columns && row < m_rows && m_cells[size_t(row) * m_columns + column];
    }
    void findOutlines();

    XrPosef m_pose;
    float m_left, m_top;
    int m_columns, m_rows;
    std::vector<bool> m_cells;
    std::vector<Outline> m_outlines;
};
