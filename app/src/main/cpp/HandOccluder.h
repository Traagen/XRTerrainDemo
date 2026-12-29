#pragma once
#include "DepthSensor.h"
#include "OverlayRenderer.h"

// Invisible hands, built from tracked joints, that hide the terrain behind the user's real ones.
// Live depth shows hands too, but later and less often. Needs the HAND_TRACKING permission.
class HandOccluder {
public:
    static constexpr const char* kPermission = "android.permission.HAND_TRACKING";

    HandOccluder(XrInstance instance, XrSession session, const VulkanContext& vk, VkRenderPass renderPass, VkSampleCountFlagBits samples);
    ~HandOccluder();
    HandOccluder(const HandOccluder&) = delete;
    HandOccluder& operator=(const HandOccluder&) = delete;

    static bool isSupported(XrInstance instance, XrSystemId system);
    void update(XrSpace space, XrTime displayTime);
    // Balls that enclose the hands and forearms, with room to spare. The time can be in the past.
    std::vector<DepthSensor::Ball> enclose(XrSpace space, XrTime time) const;
    uint32_t draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection);

private:
    struct Joint { XrVector3f position; float radius; };
    using Locations = std::array<XrHandJointLocationEXT, XR_HAND_JOINT_COUNT_EXT>;
    struct Vertex { XrVector3f position; Color color; };  // the shaders shared with the room mesh need a colour, but none is written
    static constexpr size_t kMaxVertices = 16384;

    void addTriangle(XrVector3f a, XrVector3f b, XrVector3f c);
    void addSphere(const Joint& joint);
    void addTube(const Joint& from, const Joint& to);
    void addHand(const Locations& locations);
    bool locate(XrHandTrackerEXT tracker, XrSpace space, XrTime time, Locations& locations) const;

    const VulkanContext& m_vk;
    std::array<XrHandTrackerEXT, 2> m_trackers{};
    PFN_xrDestroyHandTrackerEXT m_destroyTracker;
    PFN_xrLocateHandJointsEXT m_locate;
    std::vector<Vertex> m_triangles;
    std::array<Buffer, kFramesInFlight> m_vertices;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
};
