#include "App.h"
#include "Permissions.h"
#include "XrMath.h"
#include "XrVulkanPlatform.h"
#include <sys/system_properties.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <utility>

namespace {
constexpr auto kViewType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
constexpr VkSampleCountFlagBits kSamples = VK_SAMPLE_COUNT_4_BIT;

// Used only if the user doesn't allow surface detection: the terrain floats ahead of and
// below the position their head was in at launch.
constexpr float kFloatingWidth = 1.0f, kFloatingDepth = 0.75f;
constexpr XrPosef kFloatingPose{{0, 0, 0, 1}, {0.0f, -0.45f, -1.2f}};

// Actions take a deliberate gesture, so that typing or resting fingers don't set them off:
// point at the target, pinch, and hold. Separate thresholds stop a loose pinch from flickering.
constexpr float kPinchPress = 0.8f, kPinchRelease = 0.5f;
constexpr float kPinchClosing = 0.25f;               // the hand starts to dip, so the aim from before counts
constexpr XrDuration kMaxClosing = 500'000'000;      // or the fingers are just resting like that
constexpr XrDuration kPinchHold = 500'000'000;       // nanoseconds, to place or regrow the terrain
constexpr XrDuration kPanelHold = 100'000'000;       // to press a button, which takes aim already
constexpr XrDuration kReselectHold = 2'000'000'000;  // keep holding, to choose another surface
// Only the hand aiming nearest to where the user looks is used, so that the other can rest. Its
// target must be within the angle below, and the other hand must be nearer by the margin to take over.
constexpr float kMaxGazeAngle = 0.4f, kSwitchMargin = 0.09f;  // radians, about 23 and 5 degrees
constexpr float kAimMargin = 0.15f;  // metres around the terrain that still count as pointing at it
constexpr uint32_t kMaxPermissionRequests = 5;
constexpr XrDuration kMaxDepthAge = 500'000'000;  // nanoseconds
constexpr double kMeshInterval = 0.5, kMeshLogInterval = 10.0;  // seconds

constexpr Color kSurfaceEdge{0.1f, 0.4f, 1.0f, 0.8f};
constexpr Color kPreviewFill{0.1f, 0.6f, 0.2f, 0.3f}, kPreviewEdge{0.4f, 1.0f, 0.5f, 1.0f};
constexpr Color kLabel{0.012f, 0.035f, 0.075f, 0.92f}, kLabelText{0.9f, 0.95f, 1, 1};
constexpr float kHintDistance = 1.2f, kHintDown = 0.17f;  // metres, and radians below where the user looks
constexpr double kHintDelay = 1.5, kExplainTime = 10;     // seconds
constexpr Color kPointer{0.7f, 0.85f, 1.0f, 0.7f}, kReselect{1.0f, 0.55f, 0.1f, 1.0f};

double now() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

std::pair<float, float> medianAndMax(std::vector<float> values) {
    if (values.empty()) return {0, 0};
    std::sort(values.begin(), values.end());
    return {values[values.size() / 2], values.back()};
}
}

App::App(android_app* app) : m_app(app) {
    createInstance();
    XrVulkanPlatform platform(m_instance, m_system);
    m_vk = std::make_unique<VulkanContext>(platform);
    createSession();
    createActions();
    createSwapchain();
    m_renderPass = m_vk->createRenderPass(m_colorFormat, kSamples, 0b11, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);  // both eyes
    createFramebuffers();

    std::array<VkCommandBuffer, kFramesInFlight> commands;
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool = m_vk->commandPool;
    alloc.commandBufferCount = kFramesInFlight;
    VK_CHECK(vkAllocateCommandBuffers(m_vk->device, &alloc, commands.data()));
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        m_frames[i].cmd = commands[i];
        VK_CHECK(vkCreateFence(m_vk->device, &fence, nullptr, &m_frames[i].fence));
    }

    m_liveDepth = std::make_unique<LiveDepth>(*m_vk);
    m_terrainRenderer = std::make_unique<TerrainRenderer>(*m_vk, readAsset("material-color.txar"), readAsset("material-surface.txar"), m_renderPass, kSamples, m_liveDepth->setLayout());
    m_overlay = std::make_unique<OverlayRenderer>(*m_vk, readAsset("Roboto-Medium.ttf"), m_renderPass, kSamples);
    m_sceneMeshRenderer = std::make_unique<SceneMeshRenderer>(*m_vk, m_renderPass, kSamples, m_liveDepth->setLayout());

    app->userData = this;
    app->onAppCmd = [](android_app* a, int32_t command) { static_cast<App*>(a->userData)->onAppCommand(command); };
    LOGI("Ready");
}

App::~App() {
    m_app->onAppCmd = nullptr;
    vkDeviceWaitIdle(m_vk->device);
    m_terrainRenderer.reset();
    m_overlay.reset();
    m_sceneMeshRenderer.reset();
    m_liveDepth.reset();
    m_depthSensor.reset();
    m_handOccluder.reset();
    if (m_scan.valid()) m_scan.wait();
    m_sceneMesh.reset();
    if (m_terrainAnchor) xrDestroySpace(m_terrainAnchor);
    for (auto& f : m_frames) vkDestroyFence(m_vk->device, f.fence, nullptr);
    for (auto f : m_framebuffers) vkDestroyFramebuffer(m_vk->device, f, nullptr);
    for (auto v : m_swapchainViews) vkDestroyImageView(m_vk->device, v, nullptr);
    m_vk->destroy(m_msaaColor);
    m_vk->destroy(m_msaaDepth);
    vkDestroyRenderPass(m_vk->device, m_renderPass, nullptr);
    xrDestroySwapchain(m_swapchain);
    xrDestroySpace(m_viewSpace);
    xrDestroySpace(m_space);
    xrDestroySession(m_session);
    xrDestroyActionSet(m_actionSet);
    m_vk.reset();
    xrDestroyInstance(m_instance);
    LOGI("Shut down");
}

std::vector<uint8_t> App::readAsset(const char* name) const {
    AAsset* asset = AAssetManager_open(m_app->activity->assetManager, name, AASSET_MODE_BUFFER);
    const auto* bytes = asset ? static_cast<const uint8_t*>(AAsset_getBuffer(asset)) : nullptr;
    if (!bytes) FATAL("%s is missing", name);
    std::vector<uint8_t> result(bytes, bytes + AAsset_getLength(asset));
    AAsset_close(asset);
    return result;
}

void App::createInstance() {
    PFN_xrInitializeLoaderKHR initializeLoader = nullptr;
    XR_CHECK(xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", reinterpret_cast<PFN_xrVoidFunction*>(&initializeLoader)));
    XrLoaderInitInfoAndroidKHR loaderInfo{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
    loaderInfo.applicationVM = m_app->activity->vm;
    loaderInfo.applicationContext = m_app->activity->clazz;
    XR_CHECK(initializeLoader(reinterpret_cast<XrLoaderInitInfoBaseHeaderKHR*>(&loaderInfo)));

    uint32_t count = 0;
    XR_CHECK(xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr));
    std::vector<XrExtensionProperties> offered(count, {XR_TYPE_EXTENSION_PROPERTIES});
    XR_CHECK(xrEnumerateInstanceExtensionProperties(nullptr, count, &count, offered.data()));
    std::vector<const char*> extensions{XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME, XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME};
    // The app can do without the others, though with fewer abilities.
    auto enable = [&](const char* name) {
        const bool found = std::any_of(offered.begin(), offered.end(), [&](const auto& e) { return !strcmp(e.extensionName, name); });
        if (found) extensions.push_back(name);
        else LOGI("The headset has no %s", name);
        return found;
    };
    m_handInteraction = enable(XR_EXT_HAND_INTERACTION_EXTENSION_NAME);
    const bool anchors = enable(XR_ANDROID_TRACKABLES_EXTENSION_NAME);
    const bool meshing = enable(XR_ANDROID_SCENE_MESHING_EXTENSION_NAME);
    const bool depth = enable(XR_ANDROID_DEPTH_TEXTURE_EXTENSION_NAME);
    const bool hands = enable(XR_EXT_HAND_TRACKING_EXTENSION_NAME);

    XrInstanceCreateInfoAndroidKHR androidInfo{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    androidInfo.applicationVM = m_app->activity->vm;
    androidInfo.applicationActivity = m_app->activity->clazz;
    XrInstanceCreateInfo info{XR_TYPE_INSTANCE_CREATE_INFO, &androidInfo};
    strcpy(info.applicationInfo.applicationName, "XRTerrainDemo");
    info.applicationInfo.applicationVersion = 1;
    info.applicationInfo.apiVersion = XR_API_VERSION_1_1;
    info.enabledExtensionCount = uint32_t(extensions.size());
    info.enabledExtensionNames = extensions.data();
    XR_CHECK(xrCreateInstance(&info, &m_instance));

    XrSystemGetInfo systemInfo{XR_TYPE_SYSTEM_GET_INFO};
    systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XR_CHECK(xrGetSystem(m_instance, &systemInfo, &m_system));
    m_meshingSupported = meshing && SceneMesh::isSupported(m_instance, m_system);
    m_depthSupported = depth && DepthSensor::isSupported(m_instance, m_system);
    m_handsSupported = hands && HandOccluder::isSupported(m_instance, m_system);
    if (anchors) m_createAnchor = xrFunction<PFN_xrCreateAnchorSpaceANDROID>(m_instance, "xrCreateAnchorSpaceANDROID");

    // Prefer additive, which is how see-through glasses such as the Aura (and the HoloLens)
    // work. Video passthrough headsets offer alpha blending instead.
    XR_CHECK(xrEnumerateEnvironmentBlendModes(m_instance, m_system, kViewType, 0, &count, nullptr));
    std::vector<XrEnvironmentBlendMode> modes(count);
    XR_CHECK(xrEnumerateEnvironmentBlendModes(m_instance, m_system, kViewType, count, &count, modes.data()));
    m_blendMode = modes.at(0);
    for (auto wanted : {XR_ENVIRONMENT_BLEND_MODE_ADDITIVE, XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND})
        if (std::find(modes.begin(), modes.end(), wanted) != modes.end()) { m_blendMode = wanted; break; }
}

void App::createSession() {
    XrGraphicsBindingVulkan2KHR binding{XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};
    binding.instance = m_vk->instance;
    binding.physicalDevice = m_vk->physicalDevice;
    binding.device = m_vk->device;
    binding.queueFamilyIndex = m_vk->queueFamily;
    binding.queueIndex = 0;
    XrSessionCreateInfo info{XR_TYPE_SESSION_CREATE_INFO, &binding};
    info.systemId = m_system;
    XR_CHECK(xrCreateSession(m_instance, &info, &m_session));

    XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    space.poseInReferenceSpace.orientation.w = 1;
    XR_CHECK(xrCreateReferenceSpace(m_session, &space, &m_space));
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    XR_CHECK(xrCreateReferenceSpace(m_session, &space, &m_viewSpace));
}

void App::createActions() {
    XrActionSetCreateInfo setInfo{XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(setInfo.actionSetName, "terrain");
    strcpy(setInfo.localizedActionSetName, "Terrain");
    XR_CHECK(xrCreateActionSet(m_instance, &setInfo, &m_actionSet));

    auto path = [&](const std::string& text) {
        XrPath p;
        XR_CHECK(xrStringToPath(m_instance, text.c_str(), &p));
        return p;
    };
    const std::array<XrPath, 2> handPaths{path("/user/hand/left"), path("/user/hand/right")};
    auto createAction = [&](XrActionType type, const char* name, const char* label) {
        XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
        info.actionType = type;
        strcpy(info.actionName, name);
        strcpy(info.localizedActionName, label);
        info.countSubactionPaths = handPaths.size();
        info.subactionPaths = handPaths.data();
        XrAction action;
        XR_CHECK(xrCreateAction(m_actionSet, &info, &action));
        return action;
    };
    m_pinch = createAction(XR_ACTION_TYPE_FLOAT_INPUT, "pinch", "Place or regenerate terrain (hold)");
    m_pinchReady = createAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "pinch_ready", "Hand ready to pinch");
    m_aim = createAction(XR_ACTION_TYPE_POSE_INPUT, "aim", "Point");

    auto suggest = [&](const char* profile, const std::vector<std::pair<XrAction, std::string>>& inputs) {
        std::vector<XrActionSuggestedBinding> bindings;
        for (const char* hand : {"/user/hand/left", "/user/hand/right"})
            for (const auto& [action, input] : inputs) bindings.push_back({action, path(hand + input)});
        XrInteractionProfileSuggestedBinding suggested{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        suggested.interactionProfile = path(profile);
        suggested.countSuggestedBindings = uint32_t(bindings.size());
        suggested.suggestedBindings = bindings.data();
        XR_CHECK(xrSuggestInteractionProfileBindings(m_instance, &suggested));
    };
    if (m_handInteraction)
        suggest("/interaction_profiles/ext/hand_interaction_ext",
                {{m_pinch, "/input/pinch_ext/value"}, {m_pinchReady, "/input/pinch_ext/ready_ext"}, {m_aim, "/input/aim/pose"}});
    suggest("/interaction_profiles/khr/simple_controller", {{m_pinch, "/input/select/click"}, {m_aim, "/input/aim/pose"}});

    for (size_t i = 0; i < m_hands.size(); ++i) {
        m_hands[i].path = handPaths[i];
        m_hands[i].name = i == 0 ? "left" : "right";
        XrActionSpaceCreateInfo space{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        space.action = m_aim;
        space.subactionPath = handPaths[i];
        space.poseInActionSpace.orientation.w = 1;
        XR_CHECK(xrCreateActionSpace(m_session, &space, &m_hands[i].aimSpace));
    }

    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &m_actionSet;
    XR_CHECK(xrAttachSessionActionSets(m_session, &attach));
}

void App::createSwapchain() {
    std::array<XrViewConfigurationView, 2> views;
    views.fill({XR_TYPE_VIEW_CONFIGURATION_VIEW});
    uint32_t count = 0;
    XR_CHECK(xrEnumerateViewConfigurationViews(m_instance, m_system, kViewType, 2, &count, views.data()));
    m_extent = {views[0].recommendedImageRectWidth, views[0].recommendedImageRectHeight};

    XR_CHECK(xrEnumerateSwapchainFormats(m_session, 0, &count, nullptr));
    std::vector<int64_t> formats(count);
    XR_CHECK(xrEnumerateSwapchainFormats(m_session, count, &count, formats.data()));
    for (auto wanted : {VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_SRGB})
        if (std::find(formats.begin(), formats.end(), wanted) != formats.end()) { m_colorFormat = wanted; break; }
    if (m_colorFormat == VK_FORMAT_UNDEFINED) FATAL("No sRGB swapchain format");

    XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
    info.format = m_colorFormat;
    info.sampleCount = 1;
    info.width = m_extent.width;
    info.height = m_extent.height;
    info.faceCount = 1;
    info.arraySize = 2;  // one layer per eye
    info.mipCount = 1;
    XR_CHECK(xrCreateSwapchain(m_session, &info, &m_swapchain));
    LOGI("Swapchain %ux%u, format %d, blend mode %d", m_extent.width, m_extent.height, m_colorFormat, m_blendMode);
}

void App::createFramebuffers() {
    ImageDesc desc{m_colorFormat, m_extent.width, m_extent.height};
    desc.layers = 2;
    desc.samples = kSamples;
    desc.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
    m_msaaColor = m_vk->createImage(desc);
    desc.format = kDepthFormat;
    desc.aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
    desc.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
    m_msaaDepth = m_vk->createImage(desc);

    uint32_t count = 0;
    XR_CHECK(xrEnumerateSwapchainImages(m_swapchain, 0, &count, nullptr));
    std::vector<XrSwapchainImageVulkan2KHR> images(count, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR});
    XR_CHECK(xrEnumerateSwapchainImages(m_swapchain, count, &count, reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())));
    for (const auto& image : images) {
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = image.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        view.format = m_colorFormat;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2};
        VK_CHECK(vkCreateImageView(m_vk->device, &view, nullptr, &m_swapchainViews.emplace_back()));

        const VkImageView attachments[] = {m_msaaColor.view, m_msaaDepth.view, m_swapchainViews.back()};
        VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        info.renderPass = m_renderPass;
        info.attachmentCount = 3;
        info.pAttachments = attachments;
        info.width = m_extent.width;
        info.height = m_extent.height;
        info.layers = 1;  // multiview selects the array layer
        VK_CHECK(vkCreateFramebuffer(m_vk->device, &info, nullptr, &m_framebuffers.emplace_back()));
    }
}

void App::run() {
    while (!m_app->destroyRequested) {
        // Don't block while the session runs, since xrWaitFrame paces the loop.
        int timeout = m_running ? 0 : 20;
        android_poll_source* source = nullptr;
        while (ALooper_pollOnce(timeout, nullptr, nullptr, reinterpret_cast<void**>(&source)) >= 0) {
            if (source) source->process(m_app, source);
            if (m_app->destroyRequested) return;
            source = nullptr;
            timeout = 0;
        }
        if (m_finished) continue;  // waiting for Android to destroy the activity
        pollXrEvents();
        if (m_running) renderFrame();
    }
}

void App::pollXrEvents() {
    XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
    while (xrPollEvent(m_instance, &event) == XR_SUCCESS) {
        if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
            onSessionState(reinterpret_cast<XrEventDataSessionStateChanged&>(event).state);
        else if (event.type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED)
            logInteractionProfiles();
        else if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING)
            onSessionState(XR_SESSION_STATE_LOSS_PENDING);
        event = {XR_TYPE_EVENT_DATA_BUFFER};
    }
}

void App::onSessionState(XrSessionState state) {
    LOGI("Session state %d", state);
    switch (state) {
    case XR_SESSION_STATE_READY: {
        XrSessionBeginInfo info{XR_TYPE_SESSION_BEGIN_INFO};
        info.primaryViewConfigurationType = kViewType;
        XR_CHECK(xrBeginSession(m_session, &info));
        m_running = true;
        m_lastLogTime = now();
        m_framesSinceLog = 0;
        break;
    }
    case XR_SESSION_STATE_FOCUSED:
        startSensing();
        break;
    case XR_SESSION_STATE_STOPPING:
        m_running = false;
        XR_CHECK(xrEndSession(m_session));
        break;
    case XR_SESSION_STATE_EXITING:
    case XR_SESSION_STATE_LOSS_PENDING:
        m_running = false;
        m_finished = true;
        ANativeActivity_finish(m_app->activity);
        break;
    default:
        break;
    }
}

void App::pollInput(XrTime displayTime) {
    const XrActiveActionSet active{m_actionSet, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    XR_CHECK(xrSyncActions(m_session, &sync));  // without focus this succeeds and actions read as inactive

    if (m_terrain) m_hud.layout(hudModel());
    updateAims(displayTime);
    for (Hand& hand : m_hands) updateHand(hand, displayTime);
    updateHud();
}

Hud::Model App::hudModel() {
    Hud::Model model;
    model.settings = &m_settings;
    model.terrain = m_terrain.get();
    if (m_sceneMesh) model.wireframe = &m_showWireframe;
    model.canChooseSurface = m_sceneMesh != nullptr;
    model.canUndo = m_history.canUndo();
    return model;
}

// Passes the hand that points at the panel on to it, and does what it asks for.
void App::updateHud() {
    if (!m_terrain) return;
    const Hand* pointing = nullptr;
    for (const Hand& hand : m_hands)
        if (hand.aim.target == Target::Panel) pointing = &hand;
    const bool pressed = pointing && pointing->pinching && pointing->ready && pointing->held >= kPanelHold;
    switch (m_hud.update(pointing ? std::optional(pointing->aim.onPanel) : std::nullopt, pressed)) {
    case Hud::Action::Regrow:
        regrow();
        break;
    case Hud::Action::Undo:
        undo();
        break;
    case Hud::Action::ChooseSurface:
        chooseAnotherSurface();
        break;
    case Hud::Action::Changed:
        if (m_hud.sliding() && !m_terrain->appliesAtOnce(m_settings)) break;  // when the slider is let go
        m_growing = m_terrain->apply(m_settings);
        m_heightsChanged = true;
        if (!m_hud.sliding()) remember();
        break;
    case Hud::Action::None:
        break;
    }
}

// Finds what the hands point at, and picks the one in use.
void App::updateAims(XrTime displayTime) {
    // A hand that is pinching a target keeps control until it lets go.
    const bool busy = m_activeHand && m_activeHand->pinching && m_activeHand->aim.target != Target::None;
    XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};
    XR_CHECK(xrLocateSpace(m_viewSpace, m_space, displayTime, &head));
    const XrSpaceLocationFlags valid = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    const bool headValid = (head.locationFlags & valid) == valid;
    const XrVector3f gaze = transformDirection(fromPose(head.pose), {0, 0, -1});

    Hand* best = nullptr;
    float bestAngle = kMaxGazeAngle;
    for (Hand& hand : m_hands) {
        if (hand.pinching) {
            // The target is fixed, but sliders follow the hand. They stop when the fingers start to
            // open, because that moves the hand too. A press counts where it was aimed.
            if (hand.aim.target != Target::Panel || hand.pinch < kPinchPress || hand.held < kPanelHold) continue;
            const auto ray = aimRay(hand, displayTime);
            if (ray && m_hud.moving()) {
                m_hud.drag(ray->origin, ray->direction);
                hand.aim.origin = ray->origin;
                hand.aim.point = m_hud.grabbed();
                continue;
            }
            const auto point = ray ? m_hud.hit(ray->origin, ray->direction, true) : std::nullopt;
            if (!point) continue;
            hand.aim.origin = ray->origin;
            hand.aim.onPanel = *point;
            hand.aim.point = m_hud.toWorld(*point);
            continue;
        }
        if (hand.pinch < kPinchClosing) hand.closing = 0;
        else if (!hand.closing) hand.closing = displayTime;
        const bool closing = m_terrain && hand.aim.target == Target::Panel && hand.closing && displayTime - hand.closing < kMaxClosing;
        if (busy || !headValid) hand.aim = {};
        else if (!closing) hand.aim = findTarget(hand, displayTime);
        if (hand.aim.target == Target::None) continue;
        const float cosine = dot(gaze, normalize(hand.aim.point - head.pose.position));
        const float angle = std::acos(std::clamp(cosine, -1.0f, 1.0f));
        if (angle > kMaxGazeAngle) continue;
        const float score = &hand == m_activeHand ? angle - kSwitchMargin : angle;
        if (score < bestAngle) { bestAngle = score; best = &hand; }
    }
    if (busy) return;
    if (best) m_activeHand = best;
    for (Hand& hand : m_hands)
        if (&hand != best && !hand.pinching) hand.aim = {};
}

void App::updateHand(Hand& hand, XrTime displayTime) {
    XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
    get.subactionPath = hand.path;
    get.action = m_pinch;
    XrActionStateFloat pinch{XR_TYPE_ACTION_STATE_FLOAT};
    XR_CHECK(xrGetActionStateFloat(m_session, &get, &pinch));
    const float value = hand.pinch = pinch.isActive ? pinch.currentState : 0.0f;

    if (!hand.pinching) {
        hand.held = 0;
        if (value < kPinchPress) return;
        get.action = m_pinchReady;
        XrActionStateBoolean ready{XR_TYPE_ACTION_STATE_BOOLEAN};
        XR_CHECK(xrGetActionStateBoolean(m_session, &get, &ready));
        hand.pinching = true;
        hand.used = false;
        hand.ready = !ready.isActive || ready.currentState;  // controllers don't report readiness
        hand.pinchStart = displayTime;
        return;
    }

    hand.held = displayTime - hand.pinchStart;
    if (value < kPinchRelease) {
        hand.pinching = false;
        if (!hand.used) LOGI("Pinch ignored: %s hand held %.2f s, target %d, ready %d", hand.name, hand.held * 1e-9, int(hand.aim.target), hand.ready);
        return;
    }
    if (!hand.ready) return;
    if (hand.aim.target == Target::Panel) {
        hand.used = true;  // the panel acts on it
        if (!m_terrain) hand.aim.target = Target::None;
        return;
    }
    // The other hand may have placed or removed the terrain since this pinch began.
    const bool targetExists = hand.aim.target == Target::Terrain ? m_terrain != nullptr
                            : hand.aim.target == Target::Surface && m_terrain == nullptr;
    if (!targetExists) {
        hand.aim.target = Target::None;
    } else if (!hand.used && hand.held >= kPinchHold) {
        hand.used = true;
        LOGI("Pinch by %s hand", hand.name);
        if (hand.aim.target == Target::Surface) {
            placeTerrain(hand.aim.placement, displayTime);
            hand.aim.target = Target::None;  // holding on shouldn't act on the new terrain
        } else {
            regrow();
        }
    } else if (hand.used && m_sceneMesh && hand.held >= kReselectHold) {
        chooseAnotherSurface();
        hand.aim.target = Target::None;
    }
}

std::optional<App::Ray> App::aimRay(const Hand& hand, XrTime displayTime) const {
    XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
    XR_CHECK(xrLocateSpace(hand.aimSpace, m_space, displayTime, &location));
    const XrSpaceLocationFlags valid = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if ((location.locationFlags & valid) != valid) return std::nullopt;
    return Ray{location.pose.position, transformDirection(fromPose(location.pose), {0, 0, -1})};
}

App::Aim App::findTarget(const Hand& hand, XrTime displayTime) const {
    Aim aim;
    const auto ray = aimRay(hand, displayTime);
    if (!ray) return aim;
    aim.origin = ray->origin;
    const XrVector3f forward = ray->direction;

    if (m_terrain) {
        if (const auto point = m_hud.hit(aim.origin, forward)) {
            aim.target = Target::Panel;
            aim.onPanel = *point;
            aim.point = m_hud.toWorld(*point);
            return aim;
        }
        // Clip the ray to a box around the terrain, in terrain space.
        const Mat4 toTerrain = rigidInverse(terrainToWorld());
        const XrVector3f origin = transformPoint(toTerrain, aim.origin), direction = transformDirection(toTerrain, forward);
        const float o[3] = {origin.x, origin.y, origin.z}, d[3] = {direction.x, direction.y, direction.z};
        const float high[3] = {m_terrain->width() + kAimMargin, m_terrain->depth() + kAimMargin, m_terrain->maxHeight() + kAimMargin};
        float enter = 0, leave = INFINITY;
        for (int axis = 0; axis < 3; ++axis) {
            if (std::abs(d[axis]) < 1e-6f) {
                if (o[axis] < -kAimMargin || o[axis] > high[axis]) return aim;
                continue;
            }
            const float a = (-kAimMargin - o[axis]) / d[axis], b = (high[axis] - o[axis]) / d[axis];
            enter = std::max(enter, std::min(a, b));
            leave = std::min(leave, std::max(a, b));
        }
        if (enter > leave) return aim;
        aim.target = Target::Terrain;
        // Put the reticle on the ground if the ray reaches it, or where it enters the box if not.
        aim.point = aim.origin + forward * enter;
        for (float t = enter; t < leave; t += 0.01f) {
            const XrVector3f p = origin + direction * t;
            const bool above = p.x >= 0 && p.y >= 0 && p.x <= m_terrain->width() && p.y <= m_terrain->depth();
            if (above && p.z <= m_terrain->heightAt(p.x, p.y)) {
                aim.point = aim.origin + forward * t;
                break;
            }
        }
        return aim;
    }

    float nearest = INFINITY;
    for (const Surface& surface : m_surfaces) {
        const Mat4 toSurface = rigidInverse(fromPose(surface.pose()));
        const XrVector3f origin = transformPoint(toSurface, aim.origin), direction = transformDirection(toSurface, forward);
        if (origin.y <= 0 || direction.y >= -1e-4f) continue;  // only from above
        const float t = -origin.y / direction.y;
        const XrVector3f hit = origin + direction * t;
        if (t >= nearest || !surface.contains(hit.x, hit.z)) continue;
        // This surface hides any behind it, even if there is no room for a terrain here.
        nearest = t;
        aim.target = Target::TooSmall;
        aim.point = aim.origin + forward * t;
        const Surface::Rectangle fit = surface.fitRectangle(hit.x, hit.z, Terrain::kMaxArea);
        if (fit.width < Terrain::kMinSide || fit.depth < Terrain::kMinSide) continue;
        aim.target = Target::Surface;
        Placement& p = aim.placement;
        p.width = fit.width;
        p.depth = fit.depth;
        p.pose = surface.pose();
        p.pose.position = transform(surface.pose(), {fit.x, 0, fit.z});
    }
    return aim;
}

void App::onAppCommand(int32_t command) {
    // A permission prompt pauses the app, so coming back means that the prompt has closed.
    if (command != APP_CMD_RESUME || !m_prompting) return;
    m_prompting = false;
    startSensing();
}

// Starts whatever the user has allowed, and asks for one missing permission at a time.
void App::startSensing() {
    if (m_prompting) return;
    // The user can also allow it later, in the settings.
    if (!m_sceneMesh && m_meshingSupported && hasPermission(m_app->activity, SceneMesh::kPermission)) {
        m_sceneMesh = std::make_unique<SceneMesh>(m_instance, m_session);
        startDepthSensor();
    }
    if (!m_sceneMesh && !m_terrain) {
        if (m_meshingSupported && ask(SceneMesh::kPermission, m_roomRequests)) return;
        LOGI("Surface detection isn't available");
        placeFloatingTerrain();
    }
    if (m_handOccluder || !m_handsSupported) return;
    if (hasPermission(m_app->activity, HandOccluder::kPermission))
        m_handOccluder = std::make_unique<HandOccluder>(m_instance, m_session, *m_vk, m_renderPass, kSamples);
    else if (!ask(HandOccluder::kPermission, m_handRequests))
        LOGI("Hand tracking not allowed");
}

// Shows a permission prompt, unless the user has already answered it. Reopening the app from
// the launcher closes the prompt without an answer, so that case asks again.
bool App::ask(const char* permission, uint32_t& requests) {
    if (requests >= kMaxPermissionRequests || (requests > 0 && wasPermissionDeclined(m_app->activity, permission))) return false;
    ++requests;
    LOGI("Asking for %s (%u)", permission, requests);
    m_prompting = true;
    requestPermission(m_app->activity, permission);
    return true;
}

// Reads the room and finds surfaces in the background, because that can take longer than a frame.
void App::updateSurfaces(XrTime displayTime) {
    const double time = now();
    if (m_scan.valid()) {
        if (m_scan.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        Scan scan = m_scan.get();
        if (!scan.valid) return;
        m_sceneMeshRenderer->setTriangles(std::move(scan.triangles));
        updateOccluderBase();
        if (scan.surfaces) {
            keepUnchanged(*scan.surfaces, m_surfaces);
            m_surfaces = std::move(*scan.surfaces);
        }
        m_meshTiming.ages.insert(m_meshTiming.ages.end(), scan.timing.ages.begin(), scan.timing.ages.end());
        m_meshTiming.gaps.insert(m_meshTiming.gaps.end(), scan.timing.gaps.begin(), scan.timing.gaps.end());
        if (time - m_lastMeshLog < kMeshLogInterval) return;
        m_lastMeshLog = time;
        LOGI("Room mesh read in %.1f ms; %zu surfaces found in %.1f ms", scan.readTime * 1e3, m_surfaces.size(), scan.findTime * 1e3);
        const auto [age, oldest] = medianAndMax(m_meshTiming.ages);
        const auto [gap, longest] = medianAndMax(m_meshTiming.gaps);
        LOGI("  %zu block changes, %.2f s old when read (at most %.2f); %.2f s between changes to a block (at most %.2f)",
             m_meshTiming.ages.size(), age, oldest, gap, longest);
        m_meshTiming = {};
        return;
    }

    if (!m_sceneMesh || time - m_lastMeshTime < kMeshInterval) return;
    XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};
    XR_CHECK(xrLocateSpace(m_viewSpace, m_space, displayTime, &head));
    if (!(head.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)) return;
    m_lastMeshTime = time;
    m_scan = std::async(std::launch::async, [mesh = m_sceneMesh.get(), choosing = m_terrain == nullptr, space = m_space, displayTime, centre = head.pose.position] {
        Scan scan;
        const double start = now();
        scan.valid = mesh->update(space, displayTime, centre);
        if (!scan.valid) return scan;
        const double read = now();
        scan.triangles = SceneMeshRenderer::buildTriangles(mesh->submeshes());
        if (choosing) scan.surfaces = findSurfaces(mesh->submeshes());
        scan.timing = mesh->timing();
        scan.readTime = read - start;
        scan.findTime = now() - read;
        return scan;
    });
}

void App::startDepthSensor() {
    m_depthSensor.reset();
    if (m_depthSupported && m_useDepth) m_depthSensor = std::make_unique<DepthSensor>(m_instance, m_session);
    else LOGI("Live depth off, using only the room mesh");
}

// Compares the newest depth image with the room mesh.
void App::updateLiveDepth(XrTime displayTime) {
    DepthSensor::Image image;
    if (m_depthSensor) {
        const double start = now();
        image = m_depthSensor->acquire(m_space, displayTime);
        if (image.depths && displayTime - image.captured > kMaxDepthAge) image = {};
        if (!image.depths) {
            ++m_depthStats.missing;
        } else if (image.captured != m_depthStats.last) {
            m_depthStats.last = image.captured;
            // The tracked hands do a better job of hiding the terrain, so leave them out of the depth.
            m_liveDepth->add(image, m_handOccluder ? m_handOccluder->enclose(m_space, image.captured) : std::vector<DepthSensor::Ball>{}, m_sceneMeshRenderer->occluder(), terrainBase());
            m_depthStats.ages.push_back((displayTime - image.captured) * 1e-6f);
            uint32_t known = 0;
            const uint32_t count = 2 * image.resolution * image.resolution;
            for (uint32_t i = 0; i < count; i += 64) known += image.depths[i] > 0;
            m_depthStats.known += float(known) / (count / 64);
            ++m_depthStats.images;
        }
        m_depthStats.costs.push_back(float(now() - start) * 1e3f);
    }
    m_liveDepth->update(m_frameIndex, now(), terrainBase());
}

LiveDepth::Base App::terrainBase() const { return {rigidInverse(terrainToWorld()), m_terrain->width(), m_terrain->depth()}; }

void App::updateOccluderBase() {
    if (m_terrain) m_sceneMeshRenderer->setBase(terrainBase());
    else m_sceneMeshRenderer->setBase(std::nullopt);
}

// Follows the anchor, which stays fixed to the room as tracking improves.
void App::updateAnchor(XrTime displayTime) {
    if (!m_terrainAnchor) return;
    XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
    XR_CHECK(xrLocateSpace(m_terrainAnchor, m_space, displayTime, &location));
    const XrSpaceLocationFlags valid = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if ((location.locationFlags & valid) == valid) m_terrainPose = location.pose;  // otherwise keep the last one
}

void App::setTerrain(float width, float depth, const XrPosef& pose) {
    m_terrain = std::make_unique<Terrain>(width, depth, m_settings);
    m_terrainRenderer->setTerrain(*m_terrain);
    m_terrainPose = pose;
    m_growing = true;
    remember();
    if (!std::exchange(m_explained, true)) m_explainUntil = now() + kExplainTime;
    updateOccluderBase();
    LOGI("Growing a %.2f x %.2f m terrain", width, depth);
}

void App::regrow() {
    LOGI("Regenerating terrain");
    m_terrain->reset();
    m_growing = m_heightsChanged = true;  // some generators take a while to show anything new
    remember();
}

// Goes back to the terrain from before the last change.
void App::undo() {
    LOGI("Undoing the last change");
    const History::Version& before = m_history.undo();
    m_settings = before.settings;
    m_growing = m_terrain->restore(m_settings, before.seed);
    m_heightsChanged = true;
}

void App::placeTerrain(const Placement& placement, XrTime displayTime) {
    setTerrain(placement.width, placement.depth, placement.pose);
    if (!m_createAnchor) return;  // it may drift
    XrAnchorSpaceCreateInfoANDROID info{XR_TYPE_ANCHOR_SPACE_CREATE_INFO_ANDROID};
    info.space = m_space;
    info.time = displayTime;
    info.pose = placement.pose;
    info.trackable = XR_NULL_TRACKABLE_ANDROID;
    const XrResult result = m_createAnchor(m_session, &info, &m_terrainAnchor);
    if (XR_SUCCEEDED(result)) return;
    LOGE("Could not anchor the terrain (%d), so it may drift", result);
    m_terrainAnchor = XR_NULL_HANDLE;
}

void App::placeFloatingTerrain() { setTerrain(kFloatingWidth, kFloatingDepth, kFloatingPose); }

void App::chooseAnotherSurface() {
    LOGI("Choosing another surface");
    m_terrain.reset();
    m_hud.leave();
    m_showWireframe = false;
    m_liveDepth->clear();
    m_growing = false;
    updateOccluderBase();
    if (m_terrainAnchor) XR_CHECK(xrDestroySpace(m_terrainAnchor));
    m_terrainAnchor = XR_NULL_HANDLE;
    m_lastMeshTime = 0;
}

// Text that faces the user, on a dark background. The position is the middle of its lower edge.
void App::addLabel(XrVector3f position, XrVector3f eye, float size, const std::string& text, Color color) {
    const XrPosef pose = facing(position, eye);
    const float height = size * 1.9f;
    m_overlay->addPanel(pose, {0, height / 2}, m_overlay->textWidth(text, size) + size * 1.4f, height, size * 0.5f, kLabel);
    m_overlay->addText(pose, {0, height / 2 - size * 0.36f}, size, 0.5f, text, color);
}

// What to do next, as long as that isn't clear. Labels at the pointer take over once the user points at a surface.
const char* App::hint(XrVector3f eye) const {
    if (m_terrain) return now() < m_explainUntil ? "Point at the terrain, then pinch and hold for a new one" : nullptr;
    if (!m_sceneMesh || now() - m_lastAimed < kHintDelay) return nullptr;
    const bool found = std::any_of(m_surfaces.begin(), m_surfaces.end(), [&](const Surface& s) { return s.pose().position.y < eye.y; });
    return found ? "Point at an outlined surface, then pinch and hold" : "Look around slowly to find a table or the floor";
}

void App::updateHint(const XrPosef& head) {
    const float elapsed = float(std::min(now() - std::exchange(m_lastHintTime, now()), 0.1));
    for (const Hand& hand : m_hands)
        if (hand.aim.target == Target::Surface || hand.aim.target == Target::TooSmall) m_lastAimed = now();
    const char* text = hint(head.position);
    if (!text) {
        m_hintPlace.reset();
        return;
    }
    const XrVector3f gaze = transformDirection(fromPose(head), {0, 0, -1});
    const float yaw = std::atan2(gaze.x, gaze.z), pitch = std::clamp(std::asin(std::clamp(gaze.y, -1.0f, 1.0f)) - kHintDown, -1.0f, 0.3f);
    const XrVector3f wanted{std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
    // Stays put while it is about in view, so that it doesn't swim along with every movement of the head.
    if (!m_hintPlace) m_hintPlace = head.position + wanted * kHintDistance;
    XrVector3f direction = normalize(*m_hintPlace - head.position);
    const float away = std::acos(std::clamp(dot(direction, wanted), -1.0f, 1.0f));
    if (away > 0.3f) m_hintFollows = true;
    if (away < 0.03f) m_hintFollows = false;
    if (m_hintFollows) direction = normalize(direction + (wanted - direction) * (1 - std::exp(-5 * elapsed)));
    m_hintPlace = head.position + direction * kHintDistance;
    addLabel(*m_hintPlace, head.position, 0.026f, text, kLabelText);
}

void App::buildOverlay(const XrPosef& head) {
    const XrVector3f eye = head.position;
    m_overlay->clear();
    if (!m_terrain)
        for (const Surface& s : m_surfaces)
            if (s.pose().position.y < eye.y) m_overlay->addOutline(s, 0.008f, kSurfaceEdge);  // higher ones can't be chosen
    if (m_terrain) {
        m_hud.standBeside(eye, m_terrainPose, m_terrain->width(), m_terrain->depth(), now());
        m_hud.draw(*m_overlay);
    }

    for (const Hand& hand : m_hands) {
        const Aim& aim = hand.aim;
        if (aim.target == Target::None) continue;
        if (aim.target == Target::Surface) {
            XrPosef pose = aim.placement.pose;
            pose.position = transform(pose, {0, 0.004f, 0});  // clear of the surface's own outline
            m_overlay->addRectangle(pose, aim.placement.width, aim.placement.depth, 0.015f, kPreviewFill, kPreviewEdge);
        }
        // Lift the reticle off the ground so that it isn't half buried.
        const XrVector3f point = aim.point + normalize(eye - aim.point) * 0.02f;
        const Color color = aim.target == Target::TooSmall ? kReselect : kPointer;
        m_overlay->addLine(aim.origin, point, eye, 0.003f, color);
        m_overlay->addRing(point, eye, 0.018f, 0.003f, 1, color);
        // Above the ring, and as easy to read from any distance.
        auto label = [&](const std::string& text, Color textColor) {
            const float distance = std::sqrt(dot(eye - point, eye - point));
            addLabel(point + XrVector3f{0, 0.036f, 0}, eye, std::max(0.017f * distance, 0.01f), text, textColor);
        };
        if (aim.target == Target::TooSmall) label("Too small here", kReselect);
        if (aim.target == Target::Surface && !hand.pinching) {
            char size[64];
            snprintf(size, sizeof(size), "%.2f \u00d7 %.2f m, pinch and hold", aim.placement.width, aim.placement.depth);
            label(size, kLabelText);
        }
        if (!hand.pinching || !hand.ready || aim.target == Target::Panel || aim.target == Target::TooSmall) continue;
        if (!hand.used) {
            m_overlay->addRing(point, eye, 0.028f, 0.007f, float(hand.held) / kPinchHold, kPreviewEdge);
            label(aim.target == Target::Surface ? "Hold to place" : "Hold for a new terrain", kPreviewEdge);
        } else if (m_sceneMesh) {
            m_overlay->addRing(point, eye, 0.028f, 0.007f, float(hand.held - kPinchHold) / (kReselectHold - kPinchHold), kReselect);
            label("Keep holding to remove it", kReselect);
        }
    }
    updateHint(head);
}

void App::logInteractionProfiles() {
    for (const char* hand : {"/user/hand/left", "/user/hand/right"}) {
        XrPath path;
        XR_CHECK(xrStringToPath(m_instance, hand, &path));
        XrInteractionProfileState profile{XR_TYPE_INTERACTION_PROFILE_STATE};
        XR_CHECK(xrGetCurrentInteractionProfile(m_session, path, &profile));
        char name[XR_MAX_PATH_LENGTH] = "none";
        uint32_t length = 0;
        if (profile.interactionProfile != XR_NULL_PATH)
            XR_CHECK(xrPathToString(m_instance, profile.interactionProfile, sizeof(name), &length, name));
        LOGI("%s: %s", hand, name);
    }
}

void App::renderFrame() {
    XrFrameState state{XR_TYPE_FRAME_STATE};
    XR_CHECK(xrWaitFrame(m_session, nullptr, &state));
    XR_CHECK(xrBeginFrame(m_session, nullptr));
    updateSurfaces(state.predictedDisplayTime);
    updateAnchor(state.predictedDisplayTime);
    pollInput(state.predictedDisplayTime);

    std::array<XrCompositionLayerProjectionView, 2> views;
    XrCompositionLayerProjection projectionLayer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    projectionLayer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    projectionLayer.space = m_space;
    projectionLayer.viewCount = 2;
    projectionLayer.views = views.data();
    const auto* layer = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projectionLayer);
    const bool rendered = state.shouldRender && renderViews(state.predictedDisplayTime, views);

    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
    end.displayTime = state.predictedDisplayTime;
    end.environmentBlendMode = m_blendMode;
    end.layerCount = rendered ? 1 : 0;
    end.layers = rendered ? &layer : nullptr;
    XR_CHECK(xrEndFrame(m_session, &end));
    if (rendered) logFrameRate();
}

bool App::renderViews(XrTime displayTime, std::array<XrCompositionLayerProjectionView, 2>& layerViews) {
    XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
    locate.viewConfigurationType = kViewType;
    locate.displayTime = displayTime;
    locate.space = m_space;
    XrViewState viewState{XR_TYPE_VIEW_STATE};
    std::array<XrView, 2> views;
    views.fill({XR_TYPE_VIEW});
    uint32_t count = 0;
    XR_CHECK(xrLocateViews(m_session, &locate, &viewState, 2, &count, views.data()));
    const XrViewStateFlags valid = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
    if ((viewState.viewStateFlags & valid) != valid) return false;  // can't lock anything to the world yet

    uint32_t imageIndex = 0;
    XR_CHECK(xrAcquireSwapchainImage(m_swapchain, nullptr, &imageIndex));
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout = XR_INFINITE_DURATION;
    XR_CHECK(xrWaitSwapchainImage(m_swapchain, &wait));

    const Frame& frame = m_frames[m_frameIndex];
    VK_CHECK(vkWaitForFences(m_vk->device, 1, &frame.fence, VK_TRUE, UINT64_MAX));
    VK_CHECK(vkResetFences(m_vk->device, 1, &frame.fence));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(frame.cmd, &begin));

    if (m_growing) {
        m_growing = m_terrain->update();
        if (!m_growing) LOGI("Terrain finished, highest point %.3f m", m_terrain->maxHeight());
        m_heightsChanged |= m_terrain->changed();
    }
    if (m_terrain && std::exchange(m_heightsChanged, false)) m_terrainRenderer->upload(frame.cmd, m_frameIndex, *m_terrain);

    std::array<Mat4, 2> viewProjection;
    for (uint32_t eye = 0; eye < 2; ++eye) {
        viewProjection[eye] = projection(views[eye].fov, 0.05f, 50.0f) * rigidInverse(fromPose(views[eye].pose));
        layerViews[eye] = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
        layerViews[eye].pose = views[eye].pose;
        layerViews[eye].fov = views[eye].fov;
        layerViews[eye].subImage.swapchain = m_swapchain;
        layerViews[eye].subImage.imageRect.extent = {int32_t(m_extent.width), int32_t(m_extent.height)};
        layerViews[eye].subImage.imageArrayIndex = eye;
    }

    VkClearValue clear[2]{};  // transparent black: shows the real world
    clear[1].depthStencil.depth = 1.0f;
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass = m_renderPass;
    pass.framebuffer = m_framebuffers[imageIndex];
    pass.renderArea.extent = m_extent;
    pass.clearValueCount = 2;
    pass.pClearValues = clear;
    vkCmdBeginRenderPass(frame.cmd, &pass, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport{0, 0, float(m_extent.width), float(m_extent.height), 0, 1};
    const VkRect2D scissor{{0, 0}, m_extent};
    vkCmdSetViewport(frame.cmd, 0, 1, &viewport);
    vkCmdSetScissor(frame.cmd, 0, 1, &scissor);
    // The real room goes first, so that its depth hides the parts of the terrain behind it.
    if (m_terrain) {
        updateLiveDepth(displayTime);
        if (m_showWireframe) m_sceneMeshRenderer->drawWireframe(frame.cmd, m_frameIndex, viewProjection);
        m_sceneMeshRenderer->drawOccluder(frame.cmd, m_frameIndex, viewProjection, m_liveDepth->set(m_frameIndex));
    } else {
        m_sceneMeshRenderer->drawWireframe(frame.cmd, m_frameIndex, viewProjection);
    }
    if (m_terrain && m_handOccluder) {
        m_handOccluder->update(m_space, displayTime);
        m_handOccluder->draw(frame.cmd, m_frameIndex, viewProjection);
    }
    if (m_terrain) {
        const Mat4 model = terrainToWorld();
        m_terrainRenderer->draw(frame.cmd, m_frameIndex, {viewProjection[0] * model, viewProjection[1] * model}, m_liveDepth->set(m_frameIndex));
    }
    buildOverlay({views[0].pose.orientation, (views[0].pose.position + views[1].pose.position) * 0.5f});
    m_overlay->draw(frame.cmd, m_frameIndex, viewProjection);
    vkCmdEndRenderPass(frame.cmd);
    VK_CHECK(vkEndCommandBuffer(frame.cmd));

    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &frame.cmd;
    VK_CHECK(vkQueueSubmit(m_vk->queue, 1, &submit, frame.fence));
    XR_CHECK(xrReleaseSwapchainImage(m_swapchain, nullptr));
    m_frameIndex = (m_frameIndex + 1) % kFramesInFlight;
    return true;
}

void App::logFrameRate() {
    ++m_framesSinceLog;
    const double t = now();
    if (t - m_lastLogTime < 5) return;
    LOGI("%.1f fps", m_framesSinceLog / (t - m_lastLogTime));
    m_framesSinceLog = 0;
    m_lastLogTime = t;

    auto& stats = m_depthStats;
    if (!stats.costs.empty()) {
        const auto [age, oldest] = medianAndMax(stats.ages);
        const auto [cost, slowest] = medianAndMax(stats.costs);
        LOGI("  live depth: %u images, %.0f ms old when shown (at most %.0f), %.0f%% known; read in %.2f ms (at most %.2f); missing in %u frames",
             stats.images, age, oldest, stats.images ? 100 * stats.known / stats.images : 0, cost, slowest, stats.missing);
    }
    stats = {.last = stats.last};
    const LiveDepth::Stats compared = m_liveDepth->takeStats();
    if (!compared.times.empty()) {
        const auto [time, slowest] = medianAndMax(compared.times);
        const float n = float(compared.times.size());
        LOGI("  compared %.0f with the mesh in %.1f ms (at most %.1f), skipped %u; mesh lacks %.2f%% of the view, still has %.2f%% that is gone; movement at most %u pixels, quick for %u",
             n, time, slowest, compared.skipped, 100 * compared.added / n, 100 * compared.gone / n, compared.movement, compared.quick);
    }

    // For comparing: adb shell setprop debug.xrterrain.occlusion both|mesh
    char value[PROP_VALUE_MAX] = "";
    __system_property_get("debug.xrterrain.occlusion", value);
    const bool wanted = strcmp(value, "mesh") != 0;
    if (wanted == m_useDepth) return;
    m_useDepth = wanted;
    if (m_sceneMesh) startDepthSensor();
}
