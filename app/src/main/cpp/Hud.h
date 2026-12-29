#pragma once
#include "OverlayRenderer.h"
#include "FrameStats.h"
#include "GrowingTerrain.h"
#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// The control panel. It knows nothing of hands or mice: something points at it with a ray, and
// presses. One page has the usual controls, and others have those of each step in making a terrain.
class Hud {
public:
    // What the panel shows and changes. Null controls are left out.
    struct Model {
        GeneratorSettings* settings = nullptr;
        const GrowingTerrain* terrain = nullptr;
        const FrameStats* stats = nullptr;
        float* width = nullptr;
        float* depth = nullptr;
        bool* wireframe = nullptr;
        bool canChooseSurface = false;
        bool canUndo = false;
    };
    enum class Action { None, Changed, Regrow, Undo, ChooseSurface };

    // Rebuilds the page. Call this first in every frame.
    void layout(const Model& model);
    // Puts the centre of the panel here, facing along the pose's z axis. Scale 1 suits about 1.2 m away.
    void place(const XrPosef& pose, float scale);
    // Stands the panel to the right of the terrain as seen by the viewer, within easy reach of
    // their eyes. It follows when they walk around, but holds still while something points at it.
    // Once it has been moved by its handle, it stays there instead, and only turns to them.
    void standBeside(XrVector3f eye, const XrPosef& base, float width, float depth, double time);
    void leave() { m_placed = m_moving = false; m_own.reset(); }
    // While its handle is held, the panel goes wherever this ray points. It comes closer or goes
    // further away as the ray's origin does.
    bool moving() const { return m_moving; }
    void drag(XrVector3f origin, XrVector3f direction) { m_dragOrigin = origin; m_dragDirection = direction; m_dragged = true; }
    XrVector3f grabbed() const { return toWorld(m_grab); }

    // Where a ray meets the panel, in the panel's own coordinates. While something holds on to the
    // panel, rays that miss it count as meeting its nearest edge.
    std::optional<XrVector2f> hit(XrVector3f origin, XrVector3f direction, bool holding = false) const;
    XrVector3f toWorld(XrVector2f point) const { return transform(m_pose, {point.x * m_scale, point.y * m_scale, 0}); }
    // Buttons act when a press starts. Sliders follow the pointer until it ends, and then report
    // the change once more.
    Action update(std::optional<XrVector2f> pointer, bool pressed);
    bool sliding() const { return m_slider >= 0; }
    void draw(OverlayRenderer& overlay) const;

    float width() const { return kWidth; }
    float height() const { return m_height; }
    enum class Page { Terrain, Generator, Landmarks, Glaciers };
    Page page() const { return m_page; }
    // Not while a slider is held, because it would go on as a different one.
    void show(Page page) { if (!sliding()) { m_page = page; m_choosing = false; } }

    // One step up or down, for keyboard shortcuts.
    static void stepHeight(GeneratorSettings& settings, int direction);
    static void stepSide(float& side, float other, int direction);

private:
    static constexpr float kWidth = 0.34f;
    struct Text { XrVector2f origin; float size, align; std::string text; Color color; };
    struct Button {
        XrVector2f centre;
        float width, height;
        std::string label;
        std::function<Action()> press;
        bool enabled = true;
        std::string value;  // if not empty, this goes on the right and the label on the left
    };
    // One of several things to choose from. The list opens below its row, and covers what is there.
    struct Choice { float y; std::string label; bool chosen; std::function<void()> choose; };
    // A bar as wide as the page, filled up to its value.
    struct Slider {
        float y, fraction;
        std::string label, value;
        std::function<bool(float)> set;  // takes a fraction, and returns whether that changed the value
    };
    const Button* buttonAt(std::optional<XrVector2f> point) const;
    int sliderAt(std::optional<XrVector2f> point) const;  // or -1
    bool overChooser(std::optional<XrVector2f> point) const { return point && m_chooser && std::abs(point->y - *m_chooser) <= 0.026f; }
    const Choice* choiceAt(std::optional<XrVector2f> point) const;
    bool overHandle(std::optional<XrVector2f> point) const;
    void face(XrVector3f eye, float amount);  // 1 turns it all the way
    void move(XrVector3f eye, const XrPosef& base, float elapsed);

    std::vector<Text> m_texts;
    std::vector<Button> m_buttons;
    std::vector<Slider> m_sliders;
    std::vector<Choice> m_choices;  // of the open list
    std::optional<float> m_chooser;  // where the row is that opens it
    std::string m_chosen;
    bool m_choosing = false;
    float m_height = 0;
    std::optional<float> m_progress;  // of the terrain, from 0 to 1
    Page m_page = Page::Terrain;

    bool m_placed = false, m_following = false;
    XrPosef m_pose{};
    float m_scale = 1, m_yaw = 0, m_tilt = 0;
    double m_lastTime = 0;

    bool m_movable = false, m_moving = false, m_turning = false;
    std::optional<XrVector3f> m_own;  // where the user put its lower edge, seen from the terrain
    XrVector2f m_grab{};              // the point of the panel that is held
    bool m_dragged = false;           // there is a ray since it was grabbed
    XrVector3f m_dragOrigin{}, m_dragDirection{};
    XrVector3f m_grabOffset{};        // from the ray to that point, so that it doesn't jump at the start
    float m_grabDistance = 0, m_grabReach = 0;  // from the ray's origin to that point and to the viewer, at the start

    std::optional<XrVector2f> m_pointer;
    bool m_pressed = false;
    int m_slider = -1;   // the one being moved
    bool m_slid = false;  // it has changed since the press
};
