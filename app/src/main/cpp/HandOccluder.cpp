#include "HandOccluder.h"
#include <algorithm>
#include <cstring>

namespace {
const uint32_t kVertexShader[] = {
#include "solid.vert.inc"
};
const uint32_t kFragmentShader[] = {
#include "solid.frag.inc"
};
constexpr float kPadding = 0.002f;  // metres added around the joints
// Tracking ends at the wrist, so continue the arm a little way.
constexpr float kForearmLength = 0.25f, kForearmRadius = 0.04f;
constexpr int kSides = 8;
constexpr float kHandMargin = 0.11f, kArmMargin = 0.13f;  // metres, for enclose()
}

HandOccluder::HandOccluder(XrInstance instance, XrSession session, const VulkanContext& vk, VkRenderPass renderPass, VkSampleCountFlagBits samples)
    : m_vk(vk),
      m_destroyTracker(xrFunction<PFN_xrDestroyHandTrackerEXT>(instance, "xrDestroyHandTrackerEXT")),
      m_locate(xrFunction<PFN_xrLocateHandJointsEXT>(instance, "xrLocateHandJointsEXT")) {
    const auto create = xrFunction<PFN_xrCreateHandTrackerEXT>(instance, "xrCreateHandTrackerEXT");
    for (int i = 0; i < 2; ++i) {
        XrHandTrackerCreateInfoEXT info{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
        info.hand = i == 0 ? XR_HAND_LEFT_EXT : XR_HAND_RIGHT_EXT;
        info.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
        XR_CHECK(create(session, &info, &m_trackers[i]));
    }

    for (auto& b : m_vertices) b = vk.createMappedBuffer(kMaxVertices * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Mat4) * 2};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &push;
    VK_CHECK(vkCreatePipelineLayout(vk.device, &layout, nullptr, &m_layout));
    PipelineDesc desc;
    desc.renderPass = renderPass;
    desc.layout = m_layout;
    desc.samples = samples;
    desc.vertexShader = {kVertexShader, sizeof(kVertexShader)};
    desc.fragmentShader = {kFragmentShader, sizeof(kFragmentShader)};
    desc.vertexStride = sizeof(Vertex);
    desc.attributes = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
                       {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, color)}};
    desc.cullMode = VK_CULL_MODE_NONE;
    desc.depthOnly = true;
    m_pipeline = vk.createPipeline(desc);
    LOGI("Tracking hands");
}

HandOccluder::~HandOccluder() {
    for (auto t : m_trackers) m_destroyTracker(t);
    vkDestroyPipeline(m_vk.device, m_pipeline, nullptr);
    vkDestroyPipelineLayout(m_vk.device, m_layout, nullptr);
    for (auto& b : m_vertices) m_vk.destroy(b);
}

bool HandOccluder::isSupported(XrInstance instance, XrSystemId system) {
    XrSystemHandTrackingPropertiesEXT hands{XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
    XrSystemProperties properties{XR_TYPE_SYSTEM_PROPERTIES, &hands};
    XR_CHECK(xrGetSystemProperties(instance, system, &properties));
    return hands.supportsHandTracking;
}

bool HandOccluder::locate(XrHandTrackerEXT tracker, XrSpace space, XrTime time, Locations& joints) const {
    XrHandJointsLocateInfoEXT info{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
    info.baseSpace = space;
    info.time = time;
    XrHandJointLocationsEXT locations{XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
    locations.jointCount = uint32_t(joints.size());
    locations.jointLocations = joints.data();
    if (XR_FAILED(m_locate(tracker, &info, &locations)) || !locations.isActive) return false;
    const XrSpaceLocationFlags valid = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    return std::all_of(joints.begin(), joints.end(), [&](auto& j) { return (j.locationFlags & valid) == valid; });
}

void HandOccluder::update(XrSpace space, XrTime displayTime) {
    m_triangles.clear();
    Locations joints{};
    for (XrHandTrackerEXT tracker : m_trackers)
        if (locate(tracker, space, displayTime, joints)) addHand(joints);
}

std::vector<DepthSensor::Ball> HandOccluder::enclose(XrSpace space, XrTime time) const {
    std::vector<DepthSensor::Ball> balls;
    Locations joints{};
    for (XrHandTrackerEXT tracker : m_trackers) {
        if (!locate(tracker, space, time, joints)) continue;
        for (const auto& j : joints) balls.push_back({j.pose.position, kHandMargin});
        for (float along = 0; along <= kForearmLength; along += 0.05f)
            balls.push_back({transform(joints[XR_HAND_JOINT_WRIST_EXT].pose, {0, 0, along}), kArmMargin});
    }
    return balls;
}

void HandOccluder::addHand(const Locations& locations) {
    std::array<Joint, XR_HAND_JOINT_COUNT_EXT> joints;
    for (size_t i = 0; i < joints.size(); ++i) joints[i] = {locations[i].pose.position, locations[i].radius + kPadding};
    for (int i = XR_HAND_JOINT_WRIST_EXT; i < XR_HAND_JOINT_COUNT_EXT; ++i) addSphere(joints[i]);

    // Each finger's joints are numbered in order from its metacarpal to its tip.
    constexpr int kFirst[] = {XR_HAND_JOINT_THUMB_METACARPAL_EXT, XR_HAND_JOINT_INDEX_METACARPAL_EXT, XR_HAND_JOINT_MIDDLE_METACARPAL_EXT,
                              XR_HAND_JOINT_RING_METACARPAL_EXT, XR_HAND_JOINT_LITTLE_METACARPAL_EXT};
    constexpr int kLast[] = {XR_HAND_JOINT_THUMB_TIP_EXT, XR_HAND_JOINT_INDEX_TIP_EXT, XR_HAND_JOINT_MIDDLE_TIP_EXT,
                             XR_HAND_JOINT_RING_TIP_EXT, XR_HAND_JOINT_LITTLE_TIP_EXT};
    for (int finger = 0; finger < 5; ++finger) {
        addTube(joints[XR_HAND_JOINT_WRIST_EXT], joints[kFirst[finger]]);
        for (int i = kFirst[finger]; i < kLast[finger]; ++i) addTube(joints[i], joints[i + 1]);
        if (finger == 4) break;
        // Fill the palm between this finger and the next.
        const XrVector3f wrist = joints[XR_HAND_JOINT_WRIST_EXT].position;
        const XrVector3f a = joints[kFirst[finger]].position, b = joints[kFirst[finger] + 1].position;
        const XrVector3f c = joints[kFirst[finger + 1]].position, d = joints[kFirst[finger + 1] + 1].position;
        addTriangle(wrist, a, c);
        addTriangle(a, b, d);
        addTriangle(a, d, c);
    }

    // The wrist's -z points towards the fingers.
    const XrVector3f elbow = transform(locations[XR_HAND_JOINT_WRIST_EXT].pose, {0, 0, kForearmLength});
    addTube(joints[XR_HAND_JOINT_WRIST_EXT], {elbow, kForearmRadius});
}

void HandOccluder::addTriangle(XrVector3f a, XrVector3f b, XrVector3f c) {
    if (m_triangles.size() + 3 > kMaxVertices) return;
    for (XrVector3f p : {a, b, c}) m_triangles.push_back({p, {}});
}

void HandOccluder::addSphere(const Joint& joint) {
    constexpr int kRings = 4;
    auto at = [&](int ring, int side) {
        const float a = float(M_PI) * ring / kRings, b = 2 * float(M_PI) * side / kSides;
        return joint.position + XrVector3f{std::sin(a) * std::cos(b), std::cos(a), std::sin(a) * std::sin(b)} * joint.radius;
    };
    for (int ring = 0; ring < kRings; ++ring)
        for (int side = 0; side < kSides; ++side) {
            addTriangle(at(ring, side), at(ring + 1, side), at(ring + 1, side + 1));
            addTriangle(at(ring, side), at(ring + 1, side + 1), at(ring, side + 1));
        }
}

void HandOccluder::addTube(const Joint& from, const Joint& to) {
    const XrVector3f along = normalize(to.position - from.position);
    const XrVector3f u = normalize(cross(along, std::abs(along.y) < 0.9f ? XrVector3f{0, 1, 0} : XrVector3f{1, 0, 0})), v = cross(along, u);
    auto at = [&](const Joint& j, int side) {
        const float a = 2 * float(M_PI) * side / kSides;
        return j.position + (u * std::cos(a) + v * std::sin(a)) * j.radius;
    };
    for (int side = 0; side < kSides; ++side) {
        addTriangle(at(from, side), at(to, side), at(to, side + 1));
        addTriangle(at(from, side), at(to, side + 1), at(from, side + 1));
    }
}

uint32_t HandOccluder::draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection) {
    if (m_triangles.empty()) return 0;
    memcpy(m_vertices[frame].mapped, m_triangles.data(), m_triangles.size() * sizeof(Vertex));
    const VkDeviceSize offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(viewProjection), viewProjection.data());
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_vertices[frame].handle, &offset);
    vkCmdDraw(cmd, uint32_t(m_triangles.size()), 1, 0, 0);
    return uint32_t(m_triangles.size() / 3);
}
