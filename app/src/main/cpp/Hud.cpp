#include "Hud.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace {
// Metres, at a scale of 1.
constexpr float kMargin = 0.014f, kRow = 0.046f, kGap = 0.006f, kText = 0.0165f, kSmallText = 0.0125f, kTitle = 0.02f;
constexpr double kFirstRepeat = 0.45, kRepeat = 0.1;  // seconds

// Black is see-through on an additive display, so the panel can't be too dark.
constexpr Color kBackground{0.012f, 0.035f, 0.075f, 0.92f};
constexpr Color kButton{0.03f, 0.10f, 0.22f, 1}, kHover{0.05f, 0.24f, 0.52f, 1}, kPress{0.10f, 0.50f, 0.28f, 1};
constexpr Color kLight{0.9f, 0.95f, 1, 1}, kDim{0.38f, 0.5f, 0.66f, 1};

constexpr float kMaxSide = 5.0f, kSideStep = 0.05f;

struct Setting {
    const char* label;
    float GeneratorSettings::*value;
    float low, high, step;
    const char* format;
    float shown;  // multiplies the value on the panel
};
constexpr Setting kHeight{"Height", &GeneratorSettings::height, 0.1f, 4, 0.1f, "%.0f%%", 100};
constexpr Setting kSettings[] = {
    {"Steps", &GeneratorSettings::steps, 50, 2000, 50, "%.0f", 1},
    {"Fault levels", &GeneratorSettings::levels, 1, 9, 1, "%.0f", 1},
    {"Fine detail", &GeneratorSettings::detail, 0.1f, 1, 0.05f, "%.0f%%", 100},
    {"Fault angle", &GeneratorSettings::spread, 0, 85, 5, "\u00b1%.0f\u00b0", 1},
    {"Smoothing", &GeneratorSettings::smoothing, 0, 0.6f, 0.02f, "%.0f%%", 100},
    {"Edge slope", &GeneratorSettings::edge, 1, 20, 1, "%.0f", 1},
    {"Growth speed", &GeneratorSettings::speed, 1, 20, 1, "\u00d7%.0f", 1},
};

std::string print(const char* format, auto... values) {
    char text[96];
    snprintf(text, sizeof(text), format, values...);
    return text;
}

float stepped(float value, float step, float low, float high, int direction) {
    return std::clamp((std::round(value / step) + direction) * step, low, high);
}

void change(GeneratorSettings& settings, const Setting& s, int direction) {
    settings.*s.value = stepped(settings.*s.value, s.step, s.low, s.high, direction);
}
}

void Hud::stepHeight(GeneratorSettings& settings, int direction) { change(settings, kHeight, direction); }

void Hud::stepSide(float& side, float other, int direction) {
    const float most = std::floor(std::min(kMaxSide, Terrain::kMaxArea / other) / kSideStep + 0.001f) * kSideStep;
    side = stepped(side, kSideStep, Terrain::kMinSide, most, direction);
}

void Hud::layout(const Model& model) {
    m_texts.clear();
    m_buttons.clear();
    // From the top down, then shifted so that the centre is at 0.
    float y = -kMargin;
    const float left = -kWidth / 2 + kMargin, right = kWidth / 2 - kMargin, inner = right - left;
    auto next = [&] {
        const float centre = y - kRow / 2;
        y -= kRow + kGap;
        return centre;
    };
    auto button = [&](float centreX, float centreY, float width, const char* label, std::function<Action()> press) {
        m_buttons.push_back({{centreX, centreY}, width, kRow, label, false, std::move(press)});
    };
    auto stepper = [&](const Setting& s) {
        GeneratorSettings* settings = model.settings;
        addStepper(next(), s.label, print(s.format, settings->*s.value * s.shown), [settings, &s](int direction) { change(*settings, s, direction); });
    };

    y -= kTitle * 0.8f;
    m_texts.push_back({{left, y}, kTitle, 0, m_generator ? "Generator" : "Terrain", kLight});
    if (model.terrain)
        m_texts.push_back({{right, y}, kSmallText, 1, print("%.2f \u00d7 %.2f m, %.0f cm high", model.terrain->width(), model.terrain->depth(),
                                                            model.terrain->maxHeight() * 100), kDim});
    y -= 0.012f;

    if (m_generator) {
        for (const Setting& s : kSettings) stepper(s);
        const float centre = next(), half = (inner - kGap) / 2;
        button(left + half / 2, centre, half, "Defaults", [settings = model.settings] {
            // The height isn't on this page, so it stays.
            *settings = {.height = settings->height};
            return Action::Changed;
        });
        button(right - half / 2, centre, half, "Back", [this] { m_generator = false; return Action::None; });
    } else {
        button(0, next(), inner, "Regrow", [] { return Action::Regrow; });
        stepper(kHeight);
        if (model.width && model.depth) {
            auto side = [&](const char* label, float* value, const float* other) {
                addStepper(next(), label, print("%.2f m", *value), [value, other](int direction) { stepSide(*value, *other, direction); });
            };
            side("Width", model.width, model.depth);
            side("Depth", model.depth, model.width);
        }
        if (model.wireframe)
            button(0, next(), inner, *model.wireframe ? "Hide room wireframe" : "Show room wireframe", [shown = model.wireframe] {
                *shown = !*shown;
                return Action::Changed;
            });
        if (model.canChooseSurface) button(0, next(), inner, "Choose another surface", [] { return Action::ChooseSurface; });
        button(0, next(), inner, "Generator settings", [this] { m_generator = true; return Action::None; });
    }
    m_height = -y - kGap + kMargin;
    for (Text& t : m_texts) t.origin.y += m_height / 2;
    for (Button& b : m_buttons) b.centre.y += m_height / 2;
}

void Hud::addStepper(float y, const char* label, const std::string& value, std::function<void(int)> step) {
    const float right = kWidth / 2 - kMargin, size = kRow * 1.15f, valueWidth = 0.07f;
    m_texts.push_back({{-kWidth / 2 + kMargin, y - kText * 0.36f}, kText, 0, label, kLight});
    m_texts.push_back({{right - size - valueWidth / 2, y - kText * 0.36f}, kText, 0.5f, value, kLight});
    m_buttons.push_back({{right - size * 1.5f - valueWidth, y}, size, kRow, "\u2212", true, [step] { step(-1); return Action::Changed; }});
    m_buttons.push_back({{right - size / 2, y}, size, kRow, "+", true, [step] { step(1); return Action::Changed; }});
}

void Hud::place(const XrPosef& pose, float scale) {
    m_pose = pose;
    m_scale = scale;
    m_placed = true;
    m_following = false;
}

void Hud::standBeside(XrVector3f eye, const XrPosef& base, float width, float depth, double time) {
    const XrVector3f offset = base.position - eye;
    const float distance = std::hypot(offset.x, offset.z);
    if (distance < 0.05f) return;  // straight above it, where right could be anywhere
    const XrVector3f ahead{offset.x / distance, 0, offset.z / distance}, side{-ahead.z, 0, ahead.x};
    // How far the terrain reaches that way. Large ones reach too far, so stay near the viewer there.
    const Mat4 toWorld = fromPose(base);
    const float reach = std::abs(dot(side, transformDirection(toWorld, {1, 0, 0}))) * width / 2 +
                        std::abs(dot(side, transformDirection(toWorld, {0, 0, 1}))) * depth / 2;
    XrVector3f target = eye + ahead * std::min(distance, 1.1f) + side * std::min(reach + 0.25f, 0.6f);
    target.y = std::clamp(base.position.y + 0.3f, eye.y - 0.6f, std::max(eye.y - 0.1f, eye.y - 0.6f));

    const double elapsed = std::exchange(m_lastTime, time);
    const XrVector3f away = target - m_pose.position;
    const float error = std::sqrt(dot(away, away));
    if (!m_placed) {
        m_pose.position = target;
        m_placed = true;
    } else if (m_pointer) {
        m_following = false;
        return;
    } else {
        if (error > 0.2f) m_following = true;
        if (error < 0.01f) m_following = false;
        if (!m_following) return;
        m_pose.position = m_pose.position + away * (1 - std::exp(-5 * float(std::min(time - elapsed, 0.1))));
    }
    const XrVector3f toEye = eye - m_pose.position;
    const float yaw = std::atan2(toEye.x, toEye.z) / 2, tilt = -std::atan2(toEye.y, std::hypot(toEye.x, toEye.z)) / 2;
    m_pose.orientation = {std::cos(yaw) * std::sin(tilt), std::sin(yaw) * std::cos(tilt), -std::sin(yaw) * std::sin(tilt), std::cos(yaw) * std::cos(tilt)};
    m_scale = 1;
}

std::optional<XrVector2f> Hud::hit(XrVector3f origin, XrVector3f direction) const {
    if (!m_placed) return std::nullopt;
    const Mat4 toPanel = rigidInverse(fromPose(m_pose));
    const XrVector3f o = transformPoint(toPanel, origin), d = transformDirection(toPanel, direction);
    if (o.z <= 0 || d.z >= -1e-4f) return std::nullopt;  // only from the front
    const XrVector3f p = (o + d * (-o.z / d.z)) * (1 / m_scale);
    if (std::abs(p.x) > kWidth / 2 || std::abs(p.y) > m_height / 2) return std::nullopt;
    return XrVector2f{p.x, p.y};
}

const Hud::Button* Hud::buttonAt(std::optional<XrVector2f> point) const {
    if (point)
        for (const Button& b : m_buttons)
            if (std::abs(point->x - b.centre.x) <= b.width / 2 && std::abs(point->y - b.centre.y) <= (b.height + kGap) / 2) return &b;
    return nullptr;
}

Hud::Action Hud::update(std::optional<XrVector2f> pointer, bool pressed, double time) {
    m_pointer = pointer;
    const bool started = !std::exchange(m_pressed, pressed) && pressed;
    if (!pressed) m_held.clear();
    const Button* button = buttonAt(pointer);
    if (!button || !pressed) return Action::None;
    const std::string id = print("%d %.3f %.3f", int(m_generator), button->centre.x, button->centre.y);
    if (started) {
        m_held = id;
        m_nextRepeat = time + kFirstRepeat;
    } else {
        // Sliding onto another button doesn't press that one.
        if (id != m_held || !button->repeats || time < m_nextRepeat) return Action::None;
        m_nextRepeat = time + kRepeat;
    }
    return std::function(button->press)();  // a copy, in case it rebuilds the page
}

void Hud::draw(OverlayRenderer& overlay) const {
    if (!m_placed) return;
    auto scaled = [&](XrVector2f p) { return XrVector2f{p.x * m_scale, p.y * m_scale}; };
    overlay.addPanel(m_pose, {0, 0}, kWidth * m_scale, m_height * m_scale, 0.012f * m_scale, kBackground);
    const Button* under = buttonAt(m_pointer);
    for (const Button& b : m_buttons) {
        const Color color = &b != under ? kButton : m_pressed ? kPress : kHover;
        overlay.addPanel(m_pose, scaled(b.centre), b.width * m_scale, b.height * m_scale, 0.007f * m_scale, color);
        overlay.addText(m_pose, scaled({b.centre.x, b.centre.y - kText * 0.36f}), kText * m_scale, 0.5f, b.label, kLight);
    }
    for (const Text& t : m_texts) overlay.addText(m_pose, scaled(t.origin), t.size * m_scale, t.align, t.text, t.color);
}
