#pragma once
#include "Common.h"
#include <vector>

// The headset's 3D mesh of the room, from XR_ANDROID_scene_meshing. It plays the part of the
// original's spatial mapping. Needs the SCENE_UNDERSTANDING_FINE permission.
class SceneMesh {
public:
    static constexpr const char* kPermission = "android.permission.SCENE_UNDERSTANDING_FINE";

    // One block of the room. Positions and normals are in the space of the pose.
    struct Submesh {
        XrUuid id{};
        XrTime updated = 0;
        XrPosef pose{};
        XrExtent3Df bounds{};
        std::vector<XrVector3f> positions, normals;
        std::vector<uint8_t> labels;  // XrSceneMeshSemanticLabelANDROID, if supported
        std::vector<uint32_t> indices;
    };

    // How promptly the headset revises its mesh, for blocks whose shape changed. In seconds.
    struct Timing {
        std::vector<float> ages;  // from the headset's update to when we read it
        std::vector<float> gaps;  // between the headset's updates of the same block
    };

    SceneMesh(XrInstance instance, XrSystemId system, XrSession session);
    ~SceneMesh();
    SceneMesh(const SceneMesh&) = delete;
    SceneMesh& operator=(const SceneMesh&) = delete;

    static bool isSupported(XrInstance instance, XrSystemId system);
    // Refreshes the mesh around a point. False if it could not be read, leaving the old one.
    bool update(XrSpace space, XrTime time, XrVector3f centre);
    const std::vector<Submesh>& submeshes() const { return m_submeshes; }
    const Timing& timing() const { return m_timing; }  // of the last update

private:
    XrSceneMeshingTrackerANDROID m_tracker = XR_NULL_HANDLE;
    PFN_xrDestroySceneMeshingTrackerANDROID m_destroyTracker;
    PFN_xrCreateSceneMeshSnapshotANDROID m_createSnapshot;
    PFN_xrDestroySceneMeshSnapshotANDROID m_destroySnapshot;
    PFN_xrGetAllSubmeshStatesANDROID m_getStates;
    PFN_xrGetSubmeshDataANDROID m_getData;
    std::vector<Submesh> m_submeshes;
    Timing m_timing;
    bool m_hasLabels = false;
    int m_lastState = -1;
};
