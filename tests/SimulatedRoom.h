#pragma once
#include "RoomMesh.h"
#include <functional>
#include <vector>

// Makes the mesh that a headset would have of an invented room. Someone walks around in it with a depth camera, whose
// noisy images are combined in a grid of distances, from which the mesh is taken. That rounds off edges and blurs small
// steps, much like the real one, but only a recording shows what the headset really makes of a room.
class SimulatedRoom {
public:
    using Distance = std::function<float(XrVector3f)>;  // to the nearest thing, negative inside it

    // How well the headset sees.
    struct Sight {
        float voxel = 0.05f;      // metres between the distances in the grid
        float noise = 0.006f;     // of a depth at 1 m, growing with the square of the distance
        float drift = 0.004f;     // how far off its idea of its own position is
        int blur = 1;             // pixels around each that are averaged, unless they are at another depth
        unsigned seed = 1;
    };

    // The floor is at a height of 0.
    static Distance box(XrVector3f centre, XrVector3f size, float degrees = 0, float round = 0);
    static Distance cylinder(XrVector3f base, float radius, float height);
    static Distance ball(XrVector3f centre, float radius);
    // Stands at the origin of a turned and moved space.
    static Distance place(Distance thing, float x, float z, float degrees);
    static Distance cut(Distance thing, Distance hole);
    static Distance together(std::vector<Distance> things);

    SimulatedRoom() = default;
    void add(Distance thing) { m_things.push_back(std::move(thing)); }
    // The room itself, with walls. Without them it goes on.
    void addFloor() { m_things.push_back([](XrVector3f p) { return p.y; }); }

    // Looks from an eye towards a point.
    struct View { XrVector3f eye, target; };
    // Views from a walk around a point, at some distance from a rectangle of this size. Parts of the way go from 0 to 1.
    static std::vector<View> walk(float x, float z, float width, float depth, float degrees, float distance, float from = 0, float to = 1);

    // What there is to see in each view, as perfect depth images. This takes most of the time, and any sight can use it.
    struct Image { View view; std::vector<float> depths; };
    std::vector<Image> look(const std::vector<View>& views) const;
    // The mesh of everything within this many metres of the origin sideways, up to a height.
    static std::vector<Submesh> scan(const std::vector<Image>& images, const Sight& sight, float reach, float height = 2.2f);

private:
    float distance(XrVector3f p) const;
    std::vector<Distance> m_things;
};
