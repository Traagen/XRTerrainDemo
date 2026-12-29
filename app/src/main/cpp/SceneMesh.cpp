#include "SceneMesh.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace {
constexpr XrExtent3Df kRegion{8, 5, 8};  // metres around the user

// Whether everything that uses the block can rely on its numbers.
bool isSound(const SceneMesh::Submesh& m) {
    return m.indices.size() % 3 == 0 &&
           std::all_of(m.indices.begin(), m.indices.end(), [&](uint32_t i) { return i < m.positions.size(); }) &&
           std::all_of(m.positions.begin(), m.positions.end(), [](XrVector3f p) { return std::isfinite(p.x + p.y + p.z); });
}
}

bool SceneMesh::isSupported(XrInstance instance, XrSystemId system) {
    XrSystemSceneMeshingPropertiesANDROID meshing{XR_TYPE_SYSTEM_SCENE_MESHING_PROPERTIES_ANDROID};
    XrSystemProperties properties{XR_TYPE_SYSTEM_PROPERTIES, &meshing};
    XR_CHECK(xrGetSystemProperties(instance, system, &properties));
    return meshing.supportsSceneMeshing;
}

SceneMesh::SceneMesh(XrInstance instance, XrSystemId system, XrSession session)
    : m_destroyTracker(xrFunction<PFN_xrDestroySceneMeshingTrackerANDROID>(instance, "xrDestroySceneMeshingTrackerANDROID")),
      m_createSnapshot(xrFunction<PFN_xrCreateSceneMeshSnapshotANDROID>(instance, "xrCreateSceneMeshSnapshotANDROID")),
      m_destroySnapshot(xrFunction<PFN_xrDestroySceneMeshSnapshotANDROID>(instance, "xrDestroySceneMeshSnapshotANDROID")),
      m_getStates(xrFunction<PFN_xrGetAllSubmeshStatesANDROID>(instance, "xrGetAllSubmeshStatesANDROID")),
      m_getData(xrFunction<PFN_xrGetSubmeshDataANDROID>(instance, "xrGetSubmeshDataANDROID")) {
    const auto enumerate = xrFunction<PFN_xrEnumerateSupportedSemanticLabelSetsANDROID>(instance, "xrEnumerateSupportedSemanticLabelSetsANDROID");
    uint32_t count = 0;
    XR_CHECK(enumerate(instance, system, 0, &count, nullptr));
    std::vector<XrSceneMeshSemanticLabelSetANDROID> sets(count);
    XR_CHECK(enumerate(instance, system, count, &count, sets.data()));
    m_hasLabels = std::find(sets.begin(), sets.end(), XR_SCENE_MESH_SEMANTIC_LABEL_SET_DEFAULT_ANDROID) != sets.end();

    XrSceneMeshingTrackerCreateInfoANDROID info{XR_TYPE_SCENE_MESHING_TRACKER_CREATE_INFO_ANDROID};
    info.semanticLabelSet = m_hasLabels ? XR_SCENE_MESH_SEMANTIC_LABEL_SET_DEFAULT_ANDROID : XR_SCENE_MESH_SEMANTIC_LABEL_SET_NONE_ANDROID;
    info.enableNormals = XR_TRUE;
    XR_CHECK(xrFunction<PFN_xrCreateSceneMeshingTrackerANDROID>(instance, "xrCreateSceneMeshingTrackerANDROID")(session, &info, &m_tracker));
    LOGI("Reading the room mesh, %s labels", m_hasLabels ? "with" : "without");
}

SceneMesh::~SceneMesh() { m_destroyTracker(m_tracker); }

bool SceneMesh::update(XrSpace space, XrTime time, XrVector3f centre) {
    XrSceneMeshSnapshotCreateInfoANDROID info{XR_TYPE_SCENE_MESH_SNAPSHOT_CREATE_INFO_ANDROID};
    info.baseSpace = space;
    info.time = time;
    info.boundingBox = {{{0, 0, 0, 1}, centre}, kRegion};
    XrSceneMeshSnapshotCreationResultANDROID snapshot{XR_TYPE_SCENE_MESH_SNAPSHOT_CREATION_RESULT_ANDROID};
    XrResult result = m_createSnapshot(m_tracker, &info, &snapshot);
    const int state = XR_FAILED(result) ? int(result) : int(snapshot.trackingState);
    if (state != m_lastState) LOGI("Room mesh state %d", state);
    m_lastState = state;
    if (XR_FAILED(result) || !snapshot.snapshot) return false;

    uint32_t count = 0;
    std::vector<XrSceneSubmeshStateANDROID> states;
    result = m_getStates(snapshot.snapshot, 0, &count, nullptr);
    if (XR_SUCCEEDED(result) && count) {
        states.resize(count, {XR_TYPE_SCENE_SUBMESH_STATE_ANDROID});
        result = m_getStates(snapshot.snapshot, count, &count, states.data());
    }

    // Reuse blocks that haven't changed, and read the rest.
    std::vector<Submesh> submeshes(states.size());
    std::vector<XrSceneSubmeshDataANDROID> data;
    std::vector<size_t> changed;
    for (size_t i = 0; i < states.size(); ++i) {
        const auto& s = states[i];
        const auto old = std::find_if(m_submeshes.begin(), m_submeshes.end(),
                                      [&](const Submesh& m) { return !memcmp(&m.id, &s.submeshId, sizeof(XrUuid)); });
        if (old != m_submeshes.end() && old->updated == s.lastUpdatedTime) {
            submeshes[i] = *old;
        } else {
            changed.push_back(i);
            data.push_back({XR_TYPE_SCENE_SUBMESH_DATA_ANDROID});
            data.back().submeshId = s.submeshId;
        }
        submeshes[i].id = s.submeshId;
        submeshes[i].updated = s.lastUpdatedTime;
        submeshes[i].pose = s.submeshPoseInBaseSpace;
        submeshes[i].bounds = s.bounds;
    }
    if (XR_SUCCEEDED(result) && !data.empty()) {
        result = m_getData(snapshot.snapshot, uint32_t(data.size()), data.data());
        if (XR_SUCCEEDED(result) || result == XR_ERROR_SIZE_INSUFFICIENT) {
            for (size_t i = 0; i < data.size(); ++i) {
                Submesh& m = submeshes[changed[i]];
                XrSceneSubmeshDataANDROID& d = data[i];
                m.positions.resize(d.vertexCountOutput);
                m.normals.resize(d.vertexCountOutput);
                m.labels.resize(m_hasLabels ? d.vertexCountOutput : 0);
                m.indices.resize(d.indexCountOutput);
                d.vertexCapacityInput = d.vertexCountOutput;
                d.indexCapacityInput = d.indexCountOutput;
                d.vertexPositions = m.positions.data();
                d.vertexNormals = m.normals.data();
                d.vertexSemantics = m_hasLabels ? m.labels.data() : nullptr;
                d.indices = m.indices.data();
            }
            result = m_getData(snapshot.snapshot, uint32_t(data.size()), data.data());
        }
    }
    m_destroySnapshot(snapshot.snapshot);
    if (XR_FAILED(result)) {
        LOGE("Could not read the room mesh (%d)", result);
        return false;
    }
    m_timing = {};
    for (size_t i : changed) {
        Submesh& m = submeshes[i];
        if (!isSound(m)) {
            LOGE("Left out a damaged block of the room mesh");
            m.positions.clear();
            m.normals.clear();
            m.labels.clear();
            m.indices.clear();
        }
        const auto old = std::find_if(m_submeshes.begin(), m_submeshes.end(),
                                      [&](const Submesh& o) { return !memcmp(&o.id, &m.id, sizeof(XrUuid)); });
        const bool isNew = old == m_submeshes.end();
        if (!isNew && old->positions.size() == m.positions.size() &&
            !memcmp(old->positions.data(), m.positions.data(), m.positions.size() * sizeof(XrVector3f))) continue;
        m_timing.ages.push_back((time - m.updated) * 1e-9f);
        if (!isNew) m_timing.gaps.push_back((m.updated - old->updated) * 1e-9f);
    }
    m_submeshes = std::move(submeshes);
    return true;
}
