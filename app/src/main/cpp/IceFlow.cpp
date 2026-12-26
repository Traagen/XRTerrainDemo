#include "IceFlow.h"
#include "Simd.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr float kThin = 5;            // metres of ice that can deform
constexpr float kMargin = 10;         // metres of ice that count as a glacier
constexpr float kLeastSoftness = 0.01f, kMostStress = 1000;
constexpr float kMostSlope = 0.7f;    // for deforming ice, because the approximation doesn't hold for cliffs
constexpr float kSurfaceSpeed = 1.2f; // compared with the average over the depth
constexpr float kSchoof = 0.42f, kLeastBeta = 0.02f;
constexpr float kWaterPressure = 0.8f;  // of the weight of the ice
constexpr float kCourant = 0.1f;

template <class V> V cube(V v) { return v * v * v; }
template <class V> V limit(V v, float most) { return larger(V(-most), smaller(v, V(most))); }
}

IceFlow::IceFlow(int columns, int rows, float cell, std::vector<float> bed) : m_columns(columns), m_rows(rows), m_cell(cell), m_bed(std::move(bed)) {
    const size_t cells = size_t(columns) * rows;
    m_x.stride = columns + 1;
    m_y.stride = columns;
    for (Field* f : {&m_x.slope, &m_x.bedSlope, &m_x.ice, &m_x.creep, &m_x.slip, &m_x.speed}) f->assign(size_t(columns + 1) * rows, 0.0f);
    for (Field* f : {&m_y.slope, &m_y.bedSlope, &m_y.ice, &m_y.creep, &m_y.slip, &m_y.speed}) f->assign(size_t(columns) * (rows + 1), 0.0f);
    m_corner.assign(size_t(columns + 1) * (rows + 1), 0.0f);
    for (Field* f : {&m_inside, &m_ice, &m_slopeX, &m_slopeY, &m_bedX, &m_bedY, &m_strainXX, &m_strainYY, &m_strainXY, &m_xx, &m_yy, &m_xy, &m_flat,
                     &m_xxDx, &m_yyDx, &m_xyDx, &m_xxDy, &m_yyDy, &m_xyDy, &m_total, &m_dragX, &m_dragY, &m_drag, &m_slip, &m_pressure, &m_change, &m_carriedChange, &m_eroded})
        f->assign(cells, 0.0f);
}

void IceFlow::addIce(const std::vector<float>& balance, float years) {
    for (size_t i = 0; i < m_ice.size(); ++i) m_ice[i] = std::max(m_ice[i] + balance[i] * years, 0.0f);
}

void IceFlow::updateSlopes() {
    const int w = m_columns, h = m_rows;
    const float scale = 1 / m_cell;
    auto face = [&](Faces& f, int at, int a, int b) {
        f.bedSlope[at] = (m_bed[b] - m_bed[a]) * scale;
        f.slope[at] = f.bedSlope[at] + (m_ice[b] - m_ice[a]) * scale;
        f.ice[at] = 0.5f * (m_ice[a] + m_ice[b]);
    };
    for (int r = 0; r < h; ++r) {
        const int row = r * m_x.stride;
        for (int c = 1; c < w; ++c) face(m_x, row + c, r * w + c - 1, r * w + c);
        for (Field* f : {&m_x.slope, &m_x.bedSlope}) {
            (*f)[row] = (*f)[row + 1];
            (*f)[row + w] = (*f)[row + w - 1];
        }
    }
    for (int r = 1; r < h; ++r)
        for (int c = 0; c < w; ++c) face(m_y, r * w + c, (r - 1) * w + c, r * w + c);
    for (int r = 0; r < h; ++r)
        for (int c = 0; c < w; ++c) {
            const int i = r * w + c, x = r * m_x.stride + c;
            m_slopeX[i] = 0.5f * (m_x.slope[x] + m_x.slope[x + 1]);
            m_bedX[i] = 0.5f * (m_x.bedSlope[x] + m_x.bedSlope[x + 1]);
            m_slopeY[i] = 0.5f * (m_y.slope[i] + m_y.slope[i + w]);
            m_bedY[i] = 0.5f * (m_y.bedSlope[i] + m_y.bedSlope[i + w]);
            m_inside[i] = float(m_ice[i] >= kMargin && (c == 0 || m_ice[i - 1] >= kMargin) && (c == w - 1 || m_ice[i + 1] >= kMargin) &&
                          (r == 0 || m_ice[i - w] >= kMargin) && (r == h - 1 || m_ice[i + w] >= kMargin));
        }
}

// How fast the ice is stretched and sheared sideways, from the differences in speed between neighbours.
void IceFlow::updateStrain() {
    const int w = m_columns, h = m_rows;
    const float scale = 1 / m_cell;
    for (int r = 1; r < h; ++r)
        for (int c = 1; c < w; ++c)
            m_corner[size_t(r) * (w + 1) + c] = 0.5f * scale * (m_x.speed[r * (w + 1) + c] - m_x.speed[(r - 1) * (w + 1) + c] +
                                                                m_y.speed[r * w + c] - m_y.speed[r * w + c - 1]);
    for (int r = 0; r < h; ++r) {
        const int row = r * w, rowX = r * (w + 1);
        const float *speedX = &m_x.speed[rowX], *slipX = &m_x.slip[rowX], *speedY = &m_y.speed[row], *slipY = &m_y.slip[row], *corner = &m_corner[rowX];
        const float *iceAt = &m_ice[row], *slopeX = &m_slopeX[row], *slopeY = &m_slopeY[row], *bedX = &m_bedX[row], *bedY = &m_bedY[row];
        float *xx = &m_strainXX[row], *yy = &m_strainYY[row], *xy = &m_strainXY[row];
        forEach(0, w, [&](auto in, int c) {
            const auto x = in(speedX) + in(speedX + 1), y = in(speedY) + in(speedY + w);
            // Half the sums over the two sides: of the extra speed at the surface, and of that lost at the bed.
            const auto topX = 0.5f * (kSurfaceSpeed - 1) * x, topY = 0.5f * (kSurfaceSpeed - 1) * y;
            const auto lowX = 0.5f * (x - in(slipX) - in(slipX + 1)), lowY = 0.5f * (y - in(slipY) - in(slipY + w));
            const auto ice = in(iceAt), flows = isAbove(ice, kThin);
            store(xx + c, flows * ((in(speedX + 1) - in(speedX)) * scale - (in(slopeX) * topX + in(bedX) * lowX) / (ice + 100)));
            store(yy + c, flows * ((in(speedY + w) - in(speedY)) * scale - (in(slopeY) * topY + in(bedY) * lowY) / (ice + 100)));
            store(xy + c, flows * (0.25f * (in(corner) + in(corner + 1) + in(corner + w + 1) + in(corner + w + 2)) -
                             (in(slopeY) * topX + in(slopeX) * topY + in(bedY) * lowX + in(bedX) * lowY) / (2 * ice + 100)));
        });
    }
}

// Glen's law turns the strain rates into stresses. The softness of the ice depends on the stress itself, so repeat.
void IceFlow::updateStress(float ice, float relax) {
    const int w = m_columns, h = m_rows, cells = w * h;
    {
        const float *strainXX = m_strainXX.data(), *strainYY = m_strainYY.data(), *strainXY = m_strainXY.data(), *total = m_total.data();
        float *xx = m_xx.data(), *yy = m_yy.data(), *xy = m_xy.data(), *flat = m_flat.data();
        forEach(0, cells, [&](auto in, int i) {
            const auto stiffness = 1 / larger(ice * in(total), kLeastSoftness);
            const auto a = limit(in(strainXX) * stiffness, kMostStress), b = limit(in(strainYY) * stiffness, kMostStress);
            const auto ab = limit(in(strainXY) * stiffness, kMostStress);
            store(xx + i, a);
            store(yy + i, b);
            store(xy + i, ab);
            store(flat + i, a * a + b * b + a * b + ab * ab);
        });
    }
    // Differences across the border count as 0.
    const float half = 0.5f / m_cell;
    auto gradients = [&](const Field& from, Field& dx, Field& dy) {
        for (int r = 0; r < h; ++r) {
            const float *row = &from[size_t(r) * w], *down = &from[size_t(std::max(r - 1, 0)) * w], *up = &from[size_t(std::min(r + 1, h - 1)) * w];
            float *x = &dx[size_t(r) * w], *y = &dy[size_t(r) * w];
            forEach(1, w - 1, [&](auto in, int c) { store(x + c, (in(row + 1) - in(row - 1)) * half); });
            x[0] = (row[1] - row[0]) * half;
            x[w - 1] = (row[w - 1] - row[w - 2]) * half;
            forEach(0, w, [&](auto in, int c) { store(y + c, (in(up) - in(down)) * half); });
        }
    };
    gradients(m_xx, m_xxDx, m_xxDy);
    gradients(m_yy, m_yyDx, m_yyDy);
    gradients(m_xy, m_xyDx, m_xyDy);
    const float *xx = m_xx.data(), *yy = m_yy.data(), *xy = m_xy.data(), *flat = m_flat.data(), *slopeX = m_slopeX.data(), *slopeY = m_slopeY.data(), *iceAt = m_ice.data();
    const float *xxDx = m_xxDx.data(), *yyDx = m_yyDx.data(), *xyDx = m_xyDx.data(), *xxDy = m_xxDy.data(), *yyDy = m_yyDy.data(), *xyDy = m_xyDy.data();
    float *total = m_total.data(), *dragX = m_dragX.data(), *dragY = m_dragY.data();
    forEach(0, cells, [&](auto in, int i) {
        // The shear stress over the depth is a + b z, with z from 0 at the surface to the thickness at the bed.
        const auto sx = in(slopeX), sy = in(slopeY), thick = in(iceAt);
        const auto ax = (2 * in(xx) + in(yy)) * sx + in(xy) * sy, bx = -sx + 2 * in(xxDx) + in(yyDx) + in(xyDy);
        const auto ay = (in(xx) + 2 * in(yy)) * sy + in(xy) * sx, by = -sy + in(xxDy) + 2 * in(yyDy) + in(xyDx);
        const auto mean = ax * ax + ay * ay + in(flat) + (ax * bx + ay * by) * thick + (bx * bx + by * by) * thick * thick * (1 / 3.0f);
        store(total + i, in(total) + relax * (mean - in(total)));
        store(dragX + i, ax + bx * thick);
        store(dragY + i, ay + by * thick);
    });
}

// Average speed of the ice over its depth, from deforming alone.
void IceFlow::updateCreep(const Settings& s) {
    // Both directions work the same way: "a" is along the direction of the faces, and "b" across it.
    auto direction = [&](Faces& f, int step, int firstRow, int firstColumn, const Field& acrossSlope, const Field& aaCells, const Field& bbCells,
                         const Field& abDbCells, const Field& aaDbCells, const Field& bbDbCells) {
        const float scale = 1 / m_cell, relax = s.relaxFlow, softness = 2 * s.ice;
        const int w = m_columns;
        for (int r = firstRow; r < m_rows; ++r) {
            const size_t row = size_t(r) * w, faces = size_t(r) * f.stride;
            const float *along = &f.slope[faces], *thickness = &f.ice[faces];
            // The cells on the two sides of every face: "0" before it, and "1" after it.
            auto before = [&](const Field& field) { return field.data() + row - step; };
            auto after = [&](const Field& field) { return field.data() + row; };
            const float *across0 = before(acrossSlope), *across1 = after(acrossSlope), *aa0 = before(aaCells), *aa1 = after(aaCells), *bb0 = before(bbCells), *bb1 = after(bbCells);
            const float *ab0 = before(m_xy), *ab1 = after(m_xy), *flat0 = before(m_flat), *flat1 = after(m_flat), *abDb0 = before(abDbCells), *abDb1 = after(abDbCells);
            const float *aaDb0 = before(aaDbCells), *aaDb1 = after(aaDbCells), *bbDb0 = before(bbDbCells), *bbDb1 = after(bbDbCells);
            float *creep = &f.creep[faces];
            forEach(firstColumn, w, [&](auto in, int c) {
                const auto sa = limit(in(along), kMostSlope), sb = limit(0.5f * (in(across0) + in(across1)), kMostSlope);
                const auto xa = 0.5f * (in(aa0) + in(aa1)), xb = 0.5f * (in(bb0) + in(bb1)), xab = 0.5f * (in(ab0) + in(ab1));
                const auto a0 = (2 * xa + xb) * sa + xab * sb;
                const auto a1 = -sa + (2 * (in(aa1) - in(aa0)) + in(bb1) - in(bb0)) * scale + 0.5f * (in(abDb0) + in(abDb1));
                const auto b0 = (xa + 2 * xb) * sb + xab * sa;
                const auto b1 = -sb + 0.5f * (in(aaDb0) + in(aaDb1)) + in(bbDb0) + in(bbDb1) + (in(ab1) - in(ab0)) * scale;
                const auto k0 = a0 * a0 + b0 * b0 + 0.5f * (in(flat0) + in(flat1)), k1 = 2 * (a0 * a1 + b0 * b1), k2 = a1 * a1 + b1 * b1;
                const auto t = in(thickness);
                const auto speed = softness * t * (a0 * k0 * (1 / 2.0f) + t * ((a0 * k1 + a1 * k0) * (1 / 3.0f) + t * ((a0 * k2 + a1 * k1) * (1 / 4.0f) + t * a1 * k2 * (1 / 5.0f))));
                const auto next = in(creep) + relax * (limit(speed, s.mostSpeed) - in(creep));
                store(creep + c, next * isAbove(t, kThin));
            });
        }
    };
    direction(m_x, 1, 0, 1, m_slopeY, m_xx, m_yy, m_xyDy, m_xxDy, m_yyDy);
    direction(m_y, m_columns, 1, 0, m_slopeX, m_yy, m_xx, m_xyDx, m_yyDx, m_xxDx);
}

void IceFlow::updateSliding(const Settings& s) {
    const int w = m_columns, cells = w * m_rows;
    {
        const float *bedX = m_bedX.data(), *bedY = m_bedY.data(), *iceAt = m_ice.data(), *inside = m_inside.data(), *xx = m_xx.data(), *yy = m_yy.data(), *xy = m_xy.data();
        float *dragX = m_dragX.data(), *dragY = m_dragY.data(), *drags = m_drag.data(), *slips = m_slip.data(), *pressures = m_pressure.data();
        const float ease = s.sliding;
        forEach(0, cells, [&](auto in, int i) {
            const auto bx = in(bedX), by = in(bedY), scale2 = 1 / (1 + bx * bx + by * by), scale = root(scale2);
            const auto zz = -(in(xx) + in(yy)), weight = in(iceAt) + zz;
            const auto tx = in(dragX), ty = in(dragY);
            const auto pressure = larger(0.0f, weight + (2 * (bx * tx + by * ty) - bx * bx * in(xx) - by * by * in(yy) - zz - 2 * bx * by * in(xy)) * scale2);
            const auto dx = (bx * (weight - in(xx) - pressure) - by * in(xy) + tx) * scale;
            const auto dy = (by * (weight - in(yy) - pressure) - bx * in(xy) + ty) * scale;
            const auto dz = (-bx * tx - by * ty - weight + zz + pressure) * scale;
            const auto drag = root(dx * dx + dy * dy + dz * dz);
            const auto grip = cube(kSchoof) - cube(drag / ((1 - kWaterPressure) * in(iceAt) + 1));
            store(pressures + i, pressure);
            store(dragX + i, dx);
            store(dragY + i, dy);
            store(drags + i, drag);
            store(slips + i, in(inside) * smaller(ease * cube(drag) / larger(grip, kLeastBeta), s.mostSpeed));
        });
    }
    auto direction = [&](Faces& f, int step, int firstRow, int firstColumn, const Field& drag) {
        const float relax = s.relaxSliding;
        for (int r = firstRow; r < m_rows; ++r) {
            const size_t row = size_t(r) * w, faces = size_t(r) * f.stride;
            const float *drag0 = drag.data() + row - step, *drag1 = &drag[row], *whole0 = m_drag.data() + row - step, *whole1 = &m_drag[row];
            const float *slip0 = m_slip.data() + row - step, *slip1 = &m_slip[row], *thickness = &f.ice[faces];
            float *slips = &f.slip[faces];
            forEach(firstColumn, w, [&](auto in, int c) {
                const auto slip = 0.5f * (in(slip0) + in(slip1)) * (in(drag0) + in(drag1)) / (in(whole0) + in(whole1) + 1e-6f);
                const auto next = in(slips) + relax * (slip - in(slips));
                store(slips + c, next * isAbove(in(thickness), 1));
            });
        }
    };
    direction(m_x, 1, 0, 1, m_dragX);
    direction(m_y, w, 1, 0, m_dragY);
}

void IceFlow::updateFlow(const Settings& s, int iterations, int stressIterations) {
    updateSlopes();
    for (int i = 0; i < iterations; ++i) {
        updateStrain();
        for (int j = 0; j < stressIterations; ++j) updateStress(s.ice, s.relaxStress);
        updateCreep(s);
        updateSliding(s);
        for (Faces* f : {&m_x, &m_y}) {
            const float *creep = f->creep.data(), *slip = f->slip.data();
            float *speed = f->speed.data();
            forEach(0, int(f->speed.size()), [&](auto in, int k) { store(speed + k, in(creep) + in(slip)); });
        }
    }
    m_fastest = 0;
    for (const Faces* f : {&m_x, &m_y})
        for (float v : f->speed) m_fastest = std::max(m_fastest, std::abs(v));
}

float IceFlow::longestStep() const { return kCourant * m_cell / (m_fastest + 1); }

void IceFlow::move(float years, std::vector<float>* carried) {
    const int w = m_columns, h = m_rows;
    const float scale = years / m_cell;
    std::fill(m_change.begin(), m_change.end(), 0.0f);
    std::fill(m_carriedChange.begin(), m_carriedChange.end(), 0.0f);
    auto direction = [&](const Faces& f, int step, int firstRow, int firstColumn) {
        for (int r = firstRow; r < h; ++r)
            for (int c = firstColumn; c < w; ++c) {
                const int q = r * w + c, p = q - step, at = r * f.stride + c;
                // No more than a quarter of the ice can leave through each side.
                const float moved = std::clamp(f.speed[at] * f.ice[at] * scale, -0.25f * m_ice[q], 0.25f * m_ice[p]);
                m_change[p] -= moved;
                m_change[q] += moved;
                if (!carried || moved == 0) continue;
                const int from = moved > 0 ? p : q;
                const float load = (*carried)[from] * moved / m_ice[from];
                m_carriedChange[p] -= load;
                m_carriedChange[q] += load;
            }
    };
    direction(m_x, 1, 0, 1);
    direction(m_y, w, 1, 0);
    for (size_t i = 0; i < m_ice.size(); ++i) m_ice[i] = std::max(m_ice[i] + m_change[i], 0.0f);
    if (carried)
        for (size_t i = 0; i < m_ice.size(); ++i) (*carried)[i] = std::max((*carried)[i] + m_carriedChange[i], 0.0f);
}

void IceFlow::erode(const Settings& s, float years, const std::vector<float>& factor) {
    const int w = m_columns;
    std::fill(m_eroded.begin(), m_eroded.end(), 0.0f);
    for (int r = 0; r < m_rows; ++r)
        for (int c = 0; c < w; ++c) {
            const int i = r * w + c, x = r * m_x.stride + c;
            const float u = 0.5f * (m_x.slip[x] + m_x.slip[x + 1]), v = 0.5f * (m_y.slip[i] + m_y.slip[i + w]), speed = std::sqrt(u * u + v * v);
            if (speed <= 0.01f || !m_inside[i]) continue;
            const float steepness = std::sqrt(1 + m_bedX[i] * m_bedX[i] + m_bedY[i] * m_bedY[i]);
            const float along = std::clamp(-(m_bedX[i] * u + m_bedY[i] * v) / speed + 0.55f, 0.0f, 1.55f);
            const float load = std::clamp(0.01f * (m_pressure[i] - 0.25f * kWaterPressure * m_ice[i]), 0.0f, 3.0f);
            const float plucked = std::min(s.quarrying * load * speed * along * steepness, s.mostErosion);
            const float ground = std::min(s.abrasion * m_drag[i] * speed * speed * steepness, s.mostErosion);
            m_eroded[i] = std::min((plucked + ground) * years * factor[i], std::max(m_bed[i], 0.0f));
            m_bed[i] -= m_eroded[i];
        }
}
