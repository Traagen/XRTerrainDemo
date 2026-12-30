#pragma once
#include "Common.h"
#include <string>
#include <vector>

// One block of the headset's 3D mesh of the room. Positions and normals are in the space of the pose.
struct Submesh {
    XrUuid id{};
    XrTime updated = 0;
    XrPosef pose{};
    std::vector<XrVector3f> positions, normals;
    std::vector<uint32_t> indices;
};

// Recordings of a room, to try the surface detection on without the headset. They leave out the normals.
// Both return false if that fails, and a file that was already there only changes once the new one is complete.
bool saveRoom(const std::string& path, const std::vector<Submesh>& room);
bool loadRoom(const std::string& path, std::vector<Submesh>& room);
