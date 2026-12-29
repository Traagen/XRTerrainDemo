#include "Hud.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <utility>

namespace {
// Metres, at a scale of 1.
constexpr float kMargin = 0.014f, kRow = 0.046f, kGap = 0.006f, kText = 0.0165f, kSmallText = 0.0125f, kTitle = 0.02f;
constexpr float kInner = 0.312f;  // width inside the margins
constexpr float kCorner = 0.007f;
constexpr float kBar = 0.0025f;  // height of the one that shows how far the terrain has grown
constexpr float kTop = kMargin + kTitle * 0.8f + 0.012f;  // the title and the space around it
// The handle is a bar below the panel, and easier to hit than it looks. The title works too.
constexpr float kHandleWidth = 0.14f, kHandleHeight = 0.012f, kHandleDown = 0.024f, kHandleRoom = kInner / 2, kHandleReach = 0.055f;
constexpr float kNearest = 0.35f, kFurthest = 3;  // that it can be moved to, from the viewer
constexpr float kMostTurned = 0.6f;  // radians away from the viewer, before it turns to them

// Black is see-through on an additive display, so the panel can't be too dark.
constexpr Color kBackground{0.012f, 0.035f, 0.075f, 0.92f};
constexpr Color kButton{0.03f, 0.10f, 0.22f, 1}, kHover{0.05f, 0.24f, 0.52f, 1}, kPress{0.10f, 0.50f, 0.28f, 1};
constexpr Color kTrack{0.018f, 0.055f, 0.12f, 1}, kFill{0.04f, 0.17f, 0.38f, 1}, kFillHover{0.06f, 0.27f, 0.58f, 1};
constexpr Color kList{0.015f, 0.05f, 0.11f, 1};
constexpr Color kHandle{0.30f, 0.42f, 0.58f, 1};
constexpr Color kLight{0.9f, 0.95f, 1, 1}, kDim{0.38f, 0.5f, 0.66f, 1}, kValue{0.55f, 0.75f, 1, 1};

constexpr float kMaxSide = 5.0f, kSideStep = 0.05f;

// A slider for a value of a group of settings.
template <class Group> struct Setting {
    const char* label;
    float Group::*value;
    float low, high, step;
    const char* format;
    float shown;  // multiplies the value on the panel
};
constexpr Setting<GeneratorSettings> kHeight{"Height", &GeneratorSettings::height, 0.1f, 4, 0.1f, "%.0f%%", 100};
constexpr Setting<GeneratorSettings> kBorder{"Border width", &GeneratorSettings::border, 0.08f, 0.6f, 0.02f, "%.0f%%", 100};
constexpr Setting<GeneratorSettings> kErosion{"Erosion", &GeneratorSettings::erosion, 0, 3, 0.1f, "%.0f%%", 100};
constexpr Setting<GeneratorSettings> kSpeed{"Growth speed", &GeneratorSettings::speed, 1, 20, 1, "\u00d7%.0f", 1};
constexpr Setting<GeneratorSettings> kWindSpeed{"Wind speed", &GeneratorSettings::speed, 1, 20, 1, "\u00d7%.0f", 1};
constexpr Setting<GeneratorSettings::Faults> kFaultSettings[] = {
    {"Steps", &GeneratorSettings::Faults::steps, 50, 2000, 50, "%.0f", 1},
    {"Fault levels", &GeneratorSettings::Faults::levels, 1, 9, 1, "%.0f", 1},
    {"Fine detail", &GeneratorSettings::Faults::detail, 0.1f, 1, 0.05f, "%.0f%%", 100},
    {"Fault angle", &GeneratorSettings::Faults::spread, 0, 85, 5, "\u00b1%.0f\u00b0", 1},
    {"Smoothing", &GeneratorSettings::Faults::smoothing, 0, 0.6f, 0.02f, "%.0f%%", 100},
};
constexpr Setting<GeneratorSettings::Noise> kNoiseSettings[] = {
    {"Pink filter", &GeneratorSettings::Noise::slope, 0.5f, 3, 0.1f, "%.1f", 1},
    {"Hill size", &GeneratorSettings::Noise::features, 0.1f, 2, 0.1f, "%.0f%%", 100},
    {"Wide valleys", &GeneratorSettings::Noise::valleys, 0.4f, 4, 0.2f, "%.1f", 1},
};
constexpr Setting<GeneratorSettings::Ridges> kRidgeSettings[] = {
    {"Range size", &GeneratorSettings::Ridges::size, 0.3f, 2.5f, 0.1f, "%.0f%%", 100},
    {"Sharp crests", &GeneratorSettings::Ridges::sharpness, 0, 1, 0.05f, "%.0f%%", 100},
    {"Roughness", &GeneratorSettings::Ridges::roughness, 0.2f, 0.8f, 0.05f, "%.0f%%", 100},
    {"Bending", &GeneratorSettings::Ridges::bend, 0, 3, 0.1f, "%.0f%%", 100},
    {"Wide valleys", &GeneratorSettings::Ridges::valleys, 0.4f, 4, 0.2f, "%.1f", 1},
};
constexpr Setting<GeneratorSettings::Rivers> kRiverSettings[] = {
    {"Uplift", &GeneratorSettings::Rivers::uplift, 0.2f, 3, 0.1f, "%.0f%%", 100},
    {"River strength", &GeneratorSettings::Rivers::rivers, 0.2f, 3, 0.1f, "%.0f%%", 100},
    {"Valley width", &GeneratorSettings::Rivers::valleys, 0, 3, 0.1f, "%.0f%%", 100},
    {"Uneven rock", &GeneratorSettings::Rivers::hardness, 0, 1, 0.05f, "%.0f%%", 100},
    {"Steepest slope", &GeneratorSettings::Rivers::steepest, 15, 60, 1, "%.0f\u00b0", 1},
    {"Age", &GeneratorSettings::Rivers::age, 0.1f, 3, 0.1f, "%.0f%%", 100},
};
constexpr Setting<RidgeGrowth::Settings> kColonizationSettings[] = {
    {"Summits", &RidgeGrowth::Settings::summits, 1, 10, 1, "%.0f", 1},
    {"Ridge spacing", &RidgeGrowth::Settings::spacing, 0.6f, 2.5f, 0.1f, "%.0f%%", 100},
    {"Smaller spurs", &RidgeGrowth::Settings::rounds, 0, 3, 1, "%.0f", 1},
    {"Covered land", &RidgeGrowth::Settings::cover, 0.2f, 1, 0.05f, "%.0f%%", 100},
    {"Winding", &RidgeGrowth::Settings::winding, 0, 1, 0.05f, "%.0f%%", 100},
    {"Slopes", &RidgeGrowth::Settings::steepness, 0.4f, 2, 0.1f, "%.0f%%", 100},
};
constexpr Setting<GeneratorSettings::Dunes> kDuneSettings[] = {
    {"Sand", &GeneratorSettings::Dunes::sand, 0.2f, 3, 0.1f, "%.0f%%", 100},
    {"Wind direction", &GeneratorSettings::Dunes::direction, -180, 180, 5, "%.0f\u00b0", 1},
    {"Wind swings by", &GeneratorSettings::Dunes::swing, 0, 90, 5, "\u00b1%.0f\u00b0", 1},
    {"Age", &GeneratorSettings::Dunes::age, 0.1f, 3, 0.1f, "%.0f%%", 100},
};

using Method = GeneratorSettings::Method;
constexpr struct { Method method; const char* name; } kGenerators[] = {
    {Method::Faults, "Faults"},
    {Method::Noise, "Noise (FFT)"},
    {Method::Ridges, "Ridged noise"},
    {Method::Rivers, "Uplift and rivers"},
    {Method::Colonization, "Space colonization"},
    {Method::Dunes, "Sand dunes"},
};

constexpr Setting<GeneratorSettings::Marks> kLandmarkSettings[] = {
    {"Volcanoes", &GeneratorSettings::Marks::volcanoes, 0, 4, 1, "%.0f", 1},
    {"Volcano size", &GeneratorSettings::Marks::volcanoSize, 0.4f, 1.6f, 0.1f, "%.0f%%", 100},
    {"Lava flows", &GeneratorSettings::Marks::lava, 0, 3, 0.2f, "%.0f%%", 100},
    {"Lava glow", &GeneratorSettings::Marks::glow, 0, 1, 0.05f, "%.0f%%", 100},
    {"Craters", &GeneratorSettings::Marks::craters, 0, 20, 1, "%.0f", 1},
    {"Crater size", &GeneratorSettings::Marks::craterSize, 0.4f, 2, 0.1f, "%.0f%%", 100},
};
constexpr Setting<GeneratorSettings::Ice> kGlacierSettings[] = {
    {"Snow line", &GeneratorSettings::Ice::snowLine, 0.2f, 0.9f, 0.05f, "%.0f%% of peak", 100},
    {"Ice age length", &GeneratorSettings::Ice::length, 0.2f, 3, 0.1f, "%.0f%%", 100},
    {"Plucking", &GeneratorSettings::Ice::quarrying, 0, 3, 0.1f, "%.0f%%", 100},
    {"Grinding", &GeneratorSettings::Ice::abrasion, 0, 3, 0.1f, "%.0f%%", 100},
    {"Sliding", &GeneratorSettings::Ice::sliding, 0.1f, 3, 0.1f, "%.0f%%", 100},
    {"Moraines", &GeneratorSettings::Ice::moraines, 0, 3, 0.1f, "%.0f%%", 100},
    {"Outwash gravel", &GeneratorSettings::Ice::outwash, 0, 3, 0.1f, "%.0f%%", 100},
};

std::string print(const char* format, auto... values) {
    char text[96];
    snprintf(text, sizeof(text), format, values...);
    return text;
}

// With a comma between thousands.
std::string grouped(uint32_t number) {
    std::string text = std::to_string(number);
    for (int at = int(text.size()) - 3; at > 0; at -= 3) text.insert(size_t(at), ",");
    return text;
}

float stepped(float value, float step, float low, float high, int direction) {
    return std::clamp((std::round(value / step) + direction) * step, low, high);
}

float mostFor(float other) { return std::floor(std::min(kMaxSide, Terrain::kMaxArea / other) / kSideStep + 0.001f) * kSideStep; }
}

void Hud::stepHeight(GeneratorSettings& settings, int direction) {
    settings.height = stepped(settings.height, kHeight.step, kHeight.low, kHeight.high, direction);
}

void Hud::stepSide(float& side, float other, int direction) {
    side = stepped(side, kSideStep, Terrain::kMinSide, mostFor(other), direction);
}

void Hud::layout(const Model& model) {
    m_texts.clear();
    m_buttons.clear();
    m_sliders.clear();
    m_choices.clear();
    m_chooser.reset();
    const bool sandy = model.settings->method == Method::Dunes;
    if (sandy && (m_page == Page::Glaciers || m_page == Page::Landmarks)) m_page = Page::Terrain;  // not in a desert
    // From the top down, then shifted so that the centre is at 0.
    float y = -kMargin;
    const float left = -kWidth / 2 + kMargin, right = kWidth / 2 - kMargin, inner = kInner;
    auto next = [&] {
        const float centre = y - kRow / 2;
        y -= kRow + kGap;
        return centre;
    };
    auto button = [&](float centreX, float centreY, float width, const char* label, std::function<Action()> press) {
        m_buttons.push_back({{centreX, centreY}, width, kRow, label, std::move(press)});
    };
    auto undo = [&](float centreX, float centreY, float width) {
        button(centreX, centreY, width, "Undo", [] { return Action::Undo; });
        m_buttons.back().enabled = model.canUndo;
    };
    auto slider = [&](const char* label, std::string shown, float* value, float low, float high, float step, std::function<float()> most) {
        m_sliders.push_back({next(), (*value - low) / (high - low), label, std::move(shown), [=](float fraction) {
            const float before = *value;
            *value = std::min(stepped(low + fraction * (high - low), step, low, high, 0), most());
            return *value != before;
        }});
    };
    auto setting = [&](const auto& s, auto& group) {
        float& value = group.*s.value;
        slider(s.label, print(s.format, value * s.shown), &value, s.low, s.high, s.step, [high = s.high] { return high; });
    };
    auto settings = [&](const auto& all, auto& group) {
        for (const auto& s : all) setting(s, group);
    };

    y -= kTitle * 0.8f;
    m_texts.push_back({{left, y}, kTitle, 0, m_page == Page::Generator ? "Generator" : m_page == Page::Landmarks ? "Landmarks" : m_page == Page::Glaciers ? "Glaciers" : "Terrain", kLight});
    const auto stage = model.terrain ? model.terrain->stage() : std::nullopt;
    m_progress = stage ? stage->done : std::nullopt;
    if (stage)
        m_texts.push_back({{right, y}, kSmallText, 1, stage->name + (stage->done ? print(", %.0f%%", *stage->done * 100) : "..."), kLight});
    else if (model.terrain)
        m_texts.push_back({{right, y}, kSmallText, 1, print("%.2f \u00d7 %.2f m, %.0f cm high", model.terrain->width(), model.terrain->depth(),
                                                            model.terrain->maps().highest * 100), kDim});
    y -= 0.012f;

    const float third = (inner - 2 * kGap) / 3;
    // The last row of every page but the first.
    auto lastRow = [&](std::function<Action()> defaults) {
        const float centre = next();
        button(left + third / 2, centre, third, "Defaults", std::move(defaults));
        undo(0, centre, third);
        button(right - third / 2, centre, third, "Back", [this] { m_page = Page::Terrain; return Action::None; });
    };
    auto toggle = [&](const char* off, const char* on, bool* value) {
        button(0, next(), inner, *value ? on : off, [value] { *value = !*value; return Action::Changed; });
    };
    if (m_page == Page::Glaciers) {
        GeneratorSettings::Ice& glaciers = model.settings->glaciers;
        toggle("Glaciers: off", "Glaciers: on", &glaciers.on);
        toggle("At the end: ice melts", "At the end: ice stays", &glaciers.keepIce);
        settings(kGlacierSettings, glaciers);
        lastRow([&glaciers] {
            glaciers = {.on = glaciers.on};
            return Action::Changed;
        });
    } else if (m_page == Page::Landmarks) {
        settings(kLandmarkSettings, model.settings->landmarks);
        lastRow([settings = model.settings] {
            settings->landmarks = {};
            return Action::Changed;
        });
    } else if (m_page == Page::Generator) {
        const float row = next();
        m_chooser = row;
        GeneratorSettings& all = *model.settings;
        for (const auto& g : kGenerators) {
            const bool chosen = g.method == all.method;
            if (chosen) m_chosen = g.name;
            if (m_choosing) m_choices.push_back({row - kRow * float(m_choices.size() + 1), g.name, chosen, [settings = model.settings, method = g.method] { settings->method = method; }});
        }
        // Shows the sliders of a group, and lets a button bring back its defaults.
        std::function<void()> restore;
        auto own = [&](const auto& sliders, auto& group) {
            settings(sliders, group);
            restore = [&group] { group = {}; };
        };
        switch (all.method) {
        case Method::Faults: own(kFaultSettings, all.faults); break;
        case Method::Noise: own(kNoiseSettings, all.noise); break;
        case Method::Ridges: own(kRidgeSettings, all.ridges); break;
        case Method::Rivers: own(kRiverSettings, all.rivers); break;
        case Method::Colonization: own(kColonizationSettings, all.colonization); break;
        case Method::Dunes: own(kDuneSettings, all.dunes); break;
        }
        setting(kBorder, all);
        if (!sandy) setting(kErosion, all);
        setting(sandy ? kWindSpeed : kSpeed, all);
        if (sandy) toggle("When grown: wind stops", "When grown: wind keeps blowing", &all.dunes.keepBlowing);
        lastRow([&all, sandy, restore] {
            // What isn't on this page stays.
            const GeneratorSettings usual;
            restore();
            all.border = usual.border;
            all.speed = usual.speed;
            if (!sandy) all.erosion = usual.erosion;
            return Action::Changed;
        });
    } else {
        y -= kSmallText * 1.05f;
        if (const auto stats = model.stats ? model.stats->average() : std::nullopt) {
            m_texts.push_back({{left, y}, kSmallText, 0, print("%.0f fps, %.1f ms", stats->rate, 1000 / stats->rate) + (stats->gpu ? print(" (GPU %.1f)", *stats->gpu) : ""), kDim});
            m_texts.push_back({{right, y}, kSmallText, 1, grouped(stats->triangles) + " triangles", kDim});
        }
        y -= kGap;
        const float first = next();
        button(left + (inner - third - kGap) / 2, first, inner - third - kGap, "Regrow", [] { return Action::Regrow; });
        undo(right - third / 2, first, third);
        setting(kHeight, *model.settings);
        if (model.width && model.depth) {
            auto side = [&](const char* label, float* value, const float* other) {
                slider(label, print("%.2f m", *value), value, Terrain::kMinSide, kMaxSide, kSideStep, [other] { return mostFor(*other); });
            };
            side("Width", model.width, model.depth);
            side("Depth", model.depth, model.width);
        }
        if (model.wireframe)
            button(0, next(), inner, *model.wireframe ? "Hide room wireframe" : "Show room wireframe", [shown = model.wireframe] {
                *shown = !*shown;
                return Action::None;
            });
        if (model.canChooseSurface) button(0, next(), inner, "Choose another surface", [] { return Action::ChooseSurface; });
        // These also tell what the terrain is made with.
        auto open = [&](const char* label, std::string value, Page page) {
            button(0, next(), inner, label, [this, page] { m_page = page; return Action::None; });
            m_buttons.back().value = std::move(value);
        };
        const GeneratorSettings& s = *model.settings;
        open("Generator", std::find_if(std::begin(kGenerators), std::end(kGenerators), [&](const auto& g) { return g.method == s.method; })->name, Page::Generator);
        if (!sandy) {
            auto count = [](float number, const char* one, const char* more) { return number > 0 ? print("%.0f %s", number, number > 1 ? more : one) : std::string(); };
            const std::string volcanoes = count(s.landmarks.volcanoes, "volcano", "volcanoes"), craters = count(s.landmarks.craters, "crater", "craters");
            const std::string both = volcanoes + (volcanoes.empty() || craters.empty() ? "" : ", ") + craters;
            open("Landmarks", both.empty() ? "None" : both, Page::Landmarks);
            open("Glaciers", s.glaciers.on ? "On" : "Off", Page::Glaciers);
        }
    }
    m_height = -y - kGap + kMargin;
    for (Slider& s : m_sliders) s.y += m_height / 2;
    for (Choice& c : m_choices) c.y += m_height / 2;
    if (m_chooser) *m_chooser += m_height / 2;
    for (Text& t : m_texts) t.origin.y += m_height / 2;
    for (Button& b : m_buttons) b.centre.y += m_height / 2;
}

void Hud::place(const XrPosef& pose, float scale) {
    m_pose = pose;
    m_scale = scale;
    m_placed = true;
    m_following = m_movable = m_moving = false;
}

void Hud::face(XrVector3f eye, float amount) {
    const XrVector3f toEye = eye - m_pose.position;
    m_yaw += std::remainder(std::atan2(toEye.x, toEye.z) - m_yaw, 2 * std::numbers::pi_v<float>) * amount;
    m_tilt += (-std::atan2(toEye.y, std::hypot(toEye.x, toEye.z)) - m_tilt) * amount;
    const float yaw = m_yaw / 2, tilt = m_tilt / 2;
    m_pose.orientation = {std::cos(yaw) * std::sin(tilt), std::sin(yaw) * std::cos(tilt), -std::sin(yaw) * std::sin(tilt), std::cos(yaw) * std::cos(tilt)};
}

void Hud::move(XrVector3f eye, const XrPosef& base, float elapsed) {
    auto length = [](XrVector3f v) { return std::sqrt(dot(v, v)); };
    if (!m_dragged) return;
    const float reach = length(m_dragOrigin - eye);
    if (m_grabDistance == 0) {
        m_grabDistance = length(grabbed() - m_dragOrigin);
        m_grabReach = reach;
        m_grabOffset = grabbed() - (m_dragOrigin + m_dragDirection * m_grabDistance);
    }
    // An arm is short, so stretching it goes a longer way. A mouse has no reach.
    const float stretch = m_grabReach > 0.1f ? reach / m_grabReach : 1;
    XrVector3f target = m_dragOrigin + m_dragDirection * (m_grabDistance * stretch * stretch) + m_grabOffset;
    const XrVector3f fromEye = target - eye;
    const float distance = std::max(length(fromEye), 1e-3f);
    target = eye + fromEye * (std::clamp(distance, kNearest, kFurthest) / distance);
    // Smooths out the shaking of the hand.
    const float amount = 1 - std::exp(-18 * elapsed);
    const XrVector3f held = grabbed() + (target - grabbed()) * amount;
    face(eye, amount);
    m_pose.position = m_pose.position + held - grabbed();
    m_own = transformPoint(rigidInverse(fromPose(base)), toWorld({0, -m_height / 2}));
}

void Hud::standBeside(XrVector3f eye, const XrPosef& base, float width, float depth, double time) {
    const float elapsed = float(std::min(time - std::exchange(m_lastTime, time), 0.1));
    m_movable = true;
    if (m_placed && m_moving) return move(eye, base, elapsed);
    if (m_placed && m_own) {
        // Taller pages reach further up, so that they stay out of the terrain and the handle stays put.
        m_pose.position = m_pose.position + transform(base, *m_own) - toWorld({0, -m_height / 2});
        const XrVector3f front = transformDirection(fromPose(m_pose), {0, 0, 1});
        const float turned = std::acos(std::clamp(dot(front, normalize(eye - m_pose.position)), -1.0f, 1.0f));
        if (turned > kMostTurned) m_turning = true;
        if (turned < 0.02f || m_pointer) m_turning = false;
        if (m_turning) face(eye, 1 - std::exp(-5 * elapsed));
        return;
    }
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
        m_pose.position = m_pose.position + away * (1 - std::exp(-5 * elapsed));
    }
    face(eye, 1);
    m_scale = 1;
}

std::optional<XrVector2f> Hud::hit(XrVector3f origin, XrVector3f direction, bool holding) const {
    if (!m_placed) return std::nullopt;
    const Mat4 toPanel = rigidInverse(fromPose(m_pose));
    const XrVector3f o = transformPoint(toPanel, origin), d = transformDirection(toPanel, direction);
    if (o.z <= 0 || d.z >= -1e-4f) return std::nullopt;  // only from the front
    const XrVector3f p = (o + d * (-o.z / d.z)) * (1 / m_scale);
    const XrVector2f point{p.x, p.y};
    if (overHandle(point)) return point;
    if (holding) return XrVector2f{std::clamp(p.x, -kWidth / 2, kWidth / 2), std::clamp(p.y, -m_height / 2, m_height / 2)};
    if (std::abs(p.x) > kWidth / 2 || std::abs(p.y) > m_height / 2) return std::nullopt;
    return point;
}

bool Hud::overHandle(std::optional<XrVector2f> point) const {
    if (!point || !m_movable) return false;
    const float below = -m_height / 2 - point->y;
    return (below > 0 && below <= kHandleReach && std::abs(point->x) <= kHandleRoom) ||
           (point->y <= m_height / 2 && point->y > m_height / 2 - kTop && std::abs(point->x) <= kWidth / 2);
}

const Hud::Button* Hud::buttonAt(std::optional<XrVector2f> point) const {
    if (point)
        for (const Button& b : m_buttons)
            if (b.enabled && std::abs(point->x - b.centre.x) <= b.width / 2 && std::abs(point->y - b.centre.y) <= (b.height + kGap) / 2) return &b;
    return nullptr;
}

int Hud::sliderAt(std::optional<XrVector2f> point) const {
    if (point)
        for (size_t i = 0; i < m_sliders.size(); ++i)
            if (std::abs(point->y - m_sliders[i].y) <= (kRow + kGap) / 2) return int(i);
    return -1;
}

const Hud::Choice* Hud::choiceAt(std::optional<XrVector2f> point) const {
    if (point && std::abs(point->x) <= kInner / 2)
        for (const Choice& c : m_choices)
            if (std::abs(point->y - c.y) <= kRow / 2) return &c;
    return nullptr;
}

Hud::Action Hud::update(std::optional<XrVector2f> pointer, bool pressed) {
    m_pointer = pointer;
    const bool started = !std::exchange(m_pressed, pressed) && pressed;
    if (!pressed) {
        m_slider = -1;
        m_moving = false;
        return std::exchange(m_slid, false) ? Action::Changed : Action::None;
    }
    if (started && overHandle(pointer)) {
        m_moving = true;
        m_grab = *pointer;
        m_grabDistance = 0;
        m_dragged = false;
    }
    if (m_moving) return Action::None;
    if (started && m_choosing) {
        // Only the list can be used while it is open. Pressing anything else closes it.
        m_choosing = false;
        const Choice* choice = choiceAt(pointer);
        if (!choice || choice->chosen) return Action::None;
        choice->choose();
        return Action::Changed;
    }
    if (started && overChooser(pointer)) {
        m_choosing = true;
        return Action::None;
    }
    if (started) m_slider = sliderAt(pointer);
    if (m_slider >= 0 && m_slider < int(m_sliders.size()) && pointer) {
        // Rounded corners make the very ends hard to hit, so they count as the ends already.
        const float fraction = (pointer->x + kInner / 2 - kCorner) / (kInner - 2 * kCorner);
        if (!m_sliders[m_slider].set(std::clamp(fraction, 0.0f, 1.0f))) return Action::None;
        m_slid = true;
        return Action::Changed;
    }
    const Button* button = started ? buttonAt(pointer) : nullptr;
    return button ? std::function(button->press)() : Action::None;  // a copy, in case it rebuilds the page
}

void Hud::draw(OverlayRenderer& overlay) const {
    if (!m_placed) return;
    auto scaled = [&](XrVector2f p) { return XrVector2f{p.x * m_scale, p.y * m_scale}; };
    overlay.addPanel(m_pose, {0, 0}, kWidth * m_scale, m_height * m_scale, 0.012f * m_scale, kBackground);
    if (m_movable)
        overlay.addPanel(m_pose, scaled({0, -m_height / 2 - kHandleDown}), kHandleWidth * m_scale, kHandleHeight * m_scale, kHandleHeight / 2 * m_scale,
                         m_moving ? kPress : overHandle(m_pointer) ? kLight : kHandle);
    const Button* under = m_choosing ? nullptr : buttonAt(m_pointer);
    for (const Button& b : m_buttons) {
        const Color color = !b.enabled ? kTrack : &b != under ? kButton : m_pressed ? kPress : kHover;
        overlay.addPanel(m_pose, scaled(b.centre), b.width * m_scale, b.height * m_scale, 0.007f * m_scale, color);
        const float baseline = b.centre.y - kText * 0.36f;
        if (b.value.empty()) {
            overlay.addText(m_pose, scaled({b.centre.x, baseline}), kText * m_scale, 0.5f, b.label, b.enabled ? kLight : kDim);
        } else {
            overlay.addText(m_pose, scaled({b.centre.x - b.width / 2 + 0.012f, baseline}), kText * m_scale, 0, b.label, kLight);
            overlay.addText(m_pose, scaled({b.centre.x + b.width / 2 - 0.012f, baseline}), kText * m_scale, 1, b.value, kValue);
        }
    }
    const int active = m_choosing ? -1 : m_pressed ? m_slider : sliderAt(m_pointer);
    for (int i = 0; i < int(m_sliders.size()); ++i) {
        const Slider& s = m_sliders[i];
        const float corner = kCorner * m_scale, height = kRow * m_scale;
        overlay.addPanel(m_pose, scaled({0, s.y}), kInner * m_scale, height, corner, kTrack);
        const float filled = kCorner * 2 + (kInner - kCorner * 2) * std::clamp(s.fraction, 0.0f, 1.0f);
        overlay.addPanel(m_pose, scaled({(filled - kInner) / 2, s.y}), filled * m_scale, height, corner, i != active ? kFill : m_pressed ? kPress : kFillHover);
        const float baseline = s.y - kText * 0.36f;
        overlay.addText(m_pose, scaled({0.012f - kInner / 2, baseline}), kText * m_scale, 0, s.label, kLight);
        overlay.addText(m_pose, scaled({kInner / 2 - 0.012f, baseline}), kText * m_scale, 1, s.value, kLight);
    }
    if (m_progress) {
        const float length = kInner * std::clamp(*m_progress, 0.0f, 1.0f), y = m_height / 2 - kTop + kGap * 0.6f;
        overlay.addPanel(m_pose, scaled({0, y}), kInner * m_scale, kBar * m_scale, kBar / 2 * m_scale, kTrack);
        if (length > kBar) overlay.addPanel(m_pose, scaled({(length - kInner) / 2, y}), length * m_scale, kBar * m_scale, kBar / 2 * m_scale, kHandle);
    }
    for (const Text& t : m_texts) overlay.addText(m_pose, scaled(t.origin), t.size * m_scale, t.align, t.text, t.color);
    if (!m_chooser) return;
    const float textLeft = 0.012f - kInner / 2, down = kText * 0.36f;
    overlay.addPanel(m_pose, scaled({0, *m_chooser}), kInner * m_scale, kRow * m_scale, kCorner * m_scale, m_choosing || overChooser(m_pointer) ? kHover : kButton);
    overlay.addText(m_pose, scaled({textLeft, *m_chooser - down}), kText * m_scale, 0, m_chosen, kLight);
    overlay.addArrow(m_pose, scaled({kInner / 2 - 0.02f, *m_chooser}), 0.013f * m_scale, m_choosing, kLight);
    if (m_choices.empty()) return;
    // The list goes last, on top of the rest of the page.
    const float edge = 0.0015f, tall = kRow * float(m_choices.size());
    const XrVector2f middle{0, (m_choices.front().y + m_choices.back().y) / 2};
    overlay.addPanel(m_pose, scaled(middle), (kInner + 2 * edge) * m_scale, (tall + 2 * edge) * m_scale, (kCorner + edge) * m_scale, kDim);
    overlay.addPanel(m_pose, scaled(middle), kInner * m_scale, tall * m_scale, kCorner * m_scale, kList);
    const Choice* over = choiceAt(m_pointer);
    for (const Choice& c : m_choices) {
        if (&c == over || c.chosen) overlay.addPanel(m_pose, scaled({0, c.y}), kInner * m_scale, kRow * m_scale, kCorner * m_scale, &c == over ? kHover : kFill);
        overlay.addText(m_pose, scaled({textLeft, c.y - down}), kText * m_scale, 0, c.label, kLight);
    }
}
