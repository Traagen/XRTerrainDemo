#pragma once
#include "OverlayRenderer.h"
#include "Terrain.h"
#include <functional>
#include <optional>
#include <string>
#include <vector>

// The control panel. It knows nothing of hands or mice: something points at it with a ray, and
// presses. One page has the usual controls, and another has the generator's.
class Hud {
public:
    // What the panel shows and changes. Null controls are left out.
    struct Model {
        GeneratorSettings* settings = nullptr;
        const Terrain* terrain = nullptr;
        float* width = nullptr;
        float* depth = nullptr;
        bool* wireframe = nullptr;
        bool canChooseSurface = false;
    };
    enum class Action { None, Changed, Regrow, ChooseSurface };

    // Rebuilds the page. Call this first in every frame.
    void layout(const Model& model);
    // Puts the centre of the panel here, facing along the pose's z axis. Scale 1 suits about 1.2 m away.
    void place(const XrPosef& pose, float scale);
    // Stands the panel to the right of the terrain as seen by the viewer, within easy reach of
    // their eyes. It follows when they walk around, but holds still while something points at it.
    void standBeside(XrVector3f eye, const XrPosef& base, float width, float depth, double time);
    void leave() { m_placed = false; }

    // Where a ray meets the panel, in the panel's own coordinates.
    std::optional<XrVector2f> hit(XrVector3f origin, XrVector3f direction) const;
    XrVector3f toWorld(XrVector2f point) const { return transform(m_pose, {point.x * m_scale, point.y * m_scale, 0}); }
    // Acts when a press starts, and repeatedly while a plus or minus is held.
    Action update(std::optional<XrVector2f> pointer, bool pressed, double time);
    void draw(OverlayRenderer& overlay) const;

    float width() const { return kWidth; }
    float height() const { return m_height; }
    bool showsGenerator() const { return m_generator; }
    void showGenerator(bool show) { m_generator = show; }

    // One press of plus or minus, for keyboard shortcuts.
    static void stepHeight(GeneratorSettings& settings, int direction);
    static void stepSide(float& side, float other, int direction);

private:
    static constexpr float kWidth = 0.34f;
    struct Text { XrVector2f origin; float size, align; std::string text; Color color; };
    struct Button {
        XrVector2f centre;
        float width, height;
        std::string label;
        bool repeats;
        std::function<Action()> press;
    };
    void addStepper(float y, const char* label, const std::string& value, std::function<void(int)> step);
    const Button* buttonAt(std::optional<XrVector2f> point) const;

    std::vector<Text> m_texts;
    std::vector<Button> m_buttons;
    float m_height = 0;
    bool m_generator = false;

    bool m_placed = false, m_following = false;
    XrPosef m_pose{};
    float m_scale = 1;
    double m_lastTime = 0;

    std::optional<XrVector2f> m_pointer;
    bool m_pressed = false;
    std::string m_held;  // which button, by its page and position
    double m_nextRepeat = 0;
};
