#include "WindowsApp.h"
#include <windowsx.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>

namespace {
constexpr VkSampleCountFlagBits kSamples = VK_SAMPLE_COUNT_4_BIT;
constexpr float kHalfFov = 0.36f;  // radians up and down
constexpr float kNear = 0.05f, kFar = 50.0f;
constexpr float kHudDistance = 0.1f;  // metres from the camera, nearer than the terrain gets
constexpr float kHudPixels = 330, kHudMargin = 16;  // at 96 dpi
constexpr float kPi = 3.14159265f;
constexpr XrPosef kTerrainPose{{0, 0, 0, 1}, {0, 0, 0}};

constexpr float kBackground[] = {0.016f, 0.019f, 0.024f, 1};
constexpr Color kTableFill{0.045f, 0.04f, 0.036f, 1}, kTableEdge{0.12f, 0.10f, 0.08f, 1}, kHelp{0.35f, 0.42f, 0.5f, 1};
constexpr Color kPointer{0.7f, 0.85f, 1.0f, 0.7f};

double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// Reads a file that the build put beside the program.
std::vector<uint8_t> readAsset(const char* name) {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring folder(path);
    folder.resize(folder.find_last_of(L'\\') + 1);
    std::ifstream file(folder + std::wstring(name, name + strlen(name)), std::ios::binary);
    if (!file) FATAL("%s is missing", name);
    return {std::istreambuf_iterator<char>(file), {}};
}

// Creates the Vulkan objects for drawing in a window.
class WindowPlatform : public VulkanPlatform {
public:
    explicit WindowPlatform(HWND window) : m_window(window) {
        instanceExtensions = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
        deviceExtensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    }

    VkInstance createInstance(const VkInstanceCreateInfo& info) override {
        VkInstance instance = VK_NULL_HANDLE;
        VK_CHECK(vkCreateInstance(&info, nullptr, &instance));
        VkWin32SurfaceCreateInfoKHR surfaceInfo{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
        surfaceInfo.hinstance = GetModuleHandleW(nullptr);
        surfaceInfo.hwnd = m_window;
        VK_CHECK(vkCreateWin32SurfaceKHR(instance, &surfaceInfo, nullptr, &surface));
        return instance;
    }

    // Prefers a separate graphics card over one built into the processor.
    VkPhysicalDevice choosePhysicalDevice(VkInstance instance) override {
        uint32_t count = 0;
        VK_CHECK(vkEnumeratePhysicalDevices(instance, &count, nullptr));
        std::vector<VkPhysicalDevice> devices(count);
        VK_CHECK(vkEnumeratePhysicalDevices(instance, &count, devices.data()));
        VkPhysicalDevice best = VK_NULL_HANDLE;
        VkPhysicalDeviceProperties chosen{};
        for (VkPhysicalDevice device : devices) {
            VkPhysicalDeviceProperties properties;
            vkGetPhysicalDeviceProperties(device, &properties);
            VkBool32 canPresent = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(device, 0, surface, &canPresent);
            if (properties.apiVersion < VK_API_VERSION_1_1 || !canPresent) continue;
            if (best && properties.deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) continue;
            if (best && chosen.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) continue;
            best = device;
            chosen = properties;
        }
        if (!best) FATAL("No graphics card with Vulkan 1.1 can draw in this window");
        LOGI("Drawing with %s", chosen.deviceName);
        return best;
    }

    VkDevice createDevice(VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo& info) override {
        VkDevice device = VK_NULL_HANDLE;
        VK_CHECK(vkCreateDevice(physicalDevice, &info, nullptr, &device));
        return device;
    }

    VkSurfaceKHR surface = VK_NULL_HANDLE;

private:
    HWND m_window;
};
}

WindowsApp::WindowsApp(HINSTANCE instance) {
    createWindow(instance);
    WindowPlatform platform(m_window);
    m_vk = std::make_unique<VulkanContext>(platform);
    m_surface = platform.surface;

    uint32_t count = 0;
    VK_CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(m_vk->physicalDevice, m_surface, &count, nullptr));
    std::vector<VkSurfaceFormatKHR> formats(count);
    VK_CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(m_vk->physicalDevice, m_surface, &count, formats.data()));
    for (const auto& f : formats)
        if ((f.format == VK_FORMAT_B8G8R8A8_SRGB || f.format == VK_FORMAT_R8G8B8A8_SRGB) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { m_format = f; break; }
    if (m_format.format == VK_FORMAT_UNDEFINED) FATAL("No sRGB window format");
    m_renderPass = m_vk->createRenderPass(m_format.format, kSamples, 0b1, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);

    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool = m_vk->commandPool;
    alloc.commandBufferCount = 1;
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    const VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (Frame& f : m_frames) {
        VK_CHECK(vkAllocateCommandBuffers(m_vk->device, &alloc, &f.cmd));
        VK_CHECK(vkCreateFence(m_vk->device, &fence, nullptr, &f.fence));
        VK_CHECK(vkCreateSemaphore(m_vk->device, &semaphore, nullptr, &f.acquired));
    }

    createNoDepth();
    m_terrainRenderer = std::make_unique<TerrainRenderer>(*m_vk, readAsset("material-color.txar"), readAsset("material-surface.txar"), m_renderPass, kSamples, m_noDepthLayout);
    m_overlay = std::make_unique<OverlayRenderer>(*m_vk, readAsset("Roboto-Medium.ttf"), m_renderPass, kSamples);
    newTerrain(std::random_device{}());
    remember();
    resetView();
    ShowWindow(m_window, SW_SHOWDEFAULT);
}

WindowsApp::~WindowsApp() {
    vkDeviceWaitIdle(m_vk->device);
    m_terrainRenderer.reset();
    m_overlay.reset();
    vkDestroyDescriptorPool(m_vk->device, m_noDepthPool, nullptr);
    vkDestroyDescriptorSetLayout(m_vk->device, m_noDepthLayout, nullptr);
    for (Buffer& b : m_noDepth) m_vk->destroy(b);
    for (Frame& f : m_frames) {
        vkDestroyFence(m_vk->device, f.fence, nullptr);
        vkDestroySemaphore(m_vk->device, f.acquired, nullptr);
    }
    destroySwapchain();
    vkDestroySwapchainKHR(m_vk->device, m_swapchain, nullptr);
    vkDestroyRenderPass(m_vk->device, m_renderPass, nullptr);
    vkDestroySurfaceKHR(m_vk->instance, m_surface, nullptr);
}

void WindowsApp::createWindow(HINSTANCE instance) {
    WNDCLASSW type{};
    type.lpfnWndProc = onMessage;
    type.hInstance = instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    type.lpszClassName = L"TerrainDemo";
    RegisterClassW(&type);
    const float scale = GetDpiForSystem() / 96.0f;
    m_window = CreateWindowW(type.lpszClassName, L"Terrain Demo", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             int(1280 * scale), int(800 * scale), nullptr, nullptr, instance, this);
    if (!m_window) FATAL("Could not open a window (%lu)", GetLastError());
}

void WindowsApp::createSwapchain() {
    VK_CHECK(vkDeviceWaitIdle(m_vk->device));
    destroySwapchain();
    m_resized = false;
    VkSurfaceCapabilitiesKHR surface;
    VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_vk->physicalDevice, m_surface, &surface));
    m_extent = surface.currentExtent;
    if (m_extent.width == 0 || m_extent.height == 0) return;  // minimised

    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = m_surface;
    info.minImageCount = surface.maxImageCount ? std::min(surface.minImageCount + 1, surface.maxImageCount) : surface.minImageCount + 1;
    info.imageFormat = m_format.format;
    info.imageColorSpace = m_format.colorSpace;
    info.imageExtent = m_extent;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    info.preTransform = surface.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    info.clipped = VK_TRUE;
    info.oldSwapchain = m_swapchain;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VK_CHECK(vkCreateSwapchainKHR(m_vk->device, &info, nullptr, &swapchain));
    vkDestroySwapchainKHR(m_vk->device, m_swapchain, nullptr);
    m_swapchain = swapchain;

    ImageDesc desc{m_format.format, m_extent.width, m_extent.height};
    desc.samples = kSamples;
    desc.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
    m_msaaColor = m_vk->createImage(desc);
    desc.format = kDepthFormat;
    desc.aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
    desc.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
    m_msaaDepth = m_vk->createImage(desc);

    uint32_t count = 0;
    VK_CHECK(vkGetSwapchainImagesKHR(m_vk->device, m_swapchain, &count, nullptr));
    std::vector<VkImage> images(count);
    VK_CHECK(vkGetSwapchainImagesKHR(m_vk->device, m_swapchain, &count, images.data()));
    for (VkImage image : images) {
        Target target;
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        view.format = m_format.format;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_CHECK(vkCreateImageView(m_vk->device, &view, nullptr, &target.view));
        const VkImageView attachments[] = {m_msaaColor.view, m_msaaDepth.view, target.view};
        VkFramebufferCreateInfo framebuffer{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        framebuffer.renderPass = m_renderPass;
        framebuffer.attachmentCount = 3;
        framebuffer.pAttachments = attachments;
        framebuffer.width = m_extent.width;
        framebuffer.height = m_extent.height;
        framebuffer.layers = 1;
        VK_CHECK(vkCreateFramebuffer(m_vk->device, &framebuffer, nullptr, &target.framebuffer));
        const VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(m_vk->device, &semaphore, nullptr, &target.rendered));
        m_targets.push_back(target);
    }
}

// Destroys what depends on the size. The swapchain itself is handed over to the next one.
void WindowsApp::destroySwapchain() {
    for (Target& t : m_targets) {
        vkDestroyFramebuffer(m_vk->device, t.framebuffer, nullptr);
        vkDestroyImageView(m_vk->device, t.view, nullptr);
        vkDestroySemaphore(m_vk->device, t.rendered, nullptr);
    }
    m_targets.clear();
    m_vk->destroy(m_msaaColor);
    m_vk->destroy(m_msaaDepth);
}

void WindowsApp::createNoDepth() {
    constexpr VkDeviceSize kSizes[] = {4096, 256};  // the first holds at least the header in depth.glsl
    VkDescriptorSetLayoutBinding bindings[2];
    VkDescriptorBufferInfo buffers[2];
    for (uint32_t i = 0; i < 2; ++i) {
        m_noDepth[i] = m_vk->createMappedBuffer(kSizes[i], VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        memset(m_noDepth[i].mapped, 0, size_t(kSizes[i]));
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
        buffers[i] = {m_noDepth[i].handle, 0, VK_WHOLE_SIZE};
    }
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.bindingCount = 2;
    layout.pBindings = bindings;
    VK_CHECK(vkCreateDescriptorSetLayout(m_vk->device, &layout, nullptr, &m_noDepthLayout));
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = 1;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &size;
    VK_CHECK(vkCreateDescriptorPool(m_vk->device, &pool, nullptr, &m_noDepthPool));
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = m_noDepthPool;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &m_noDepthLayout;
    VK_CHECK(vkAllocateDescriptorSets(m_vk->device, &alloc, &m_noDepthSet));
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = m_noDepthSet;
    write.descriptorCount = 2;  // continues into binding 1
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = buffers;
    vkUpdateDescriptorSets(m_vk->device, 1, &write, 0, nullptr);
}

void WindowsApp::run() {
    while (!m_quit) {
        MSG message;
        if (IsIconic(m_window)) WaitMessage();
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) m_quit = true;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (!m_quit) renderFrame();
    }
}

LRESULT CALLBACK WindowsApp::onMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE)
        SetWindowLongPtrW(window, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams));
    auto* app = reinterpret_cast<WindowsApp*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!app || !app->m_overlay) return DefWindowProcW(window, message, wParam, lParam);  // still starting
    app->m_window = window;
    return app->handle(message, wParam, lParam);
}

LRESULT WindowsApp::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    const POINT mouse{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (message) {
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_SIZE:
        m_resized = true;
        renderFrame();  // Windows runs its own message loop while the user drags the border
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        const float dx = float(mouse.x - m_mouse.x), dy = float(mouse.y - m_mouse.y);
        if (m_drag == Drag::Orbit) {
            m_yaw -= dx * 0.006f;
            m_pitch = std::clamp(m_pitch + dy * 0.006f, 0.03f, kPi / 2 - 0.01f);
        } else if (m_drag == Drag::Pan) {
            const float metres = 2 * std::tan(kHalfFov) * viewDistance() / float(std::max(1u, m_extent.height));
            const Mat4 camera = fromPose(cameraPose());
            const XrVector3f right = transformDirection(camera, {1, 0, 0}), ahead{-std::sin(m_yaw), 0, -std::cos(m_yaw)};
            m_centre = m_centre - right * (dx * metres) + ahead * (dy * metres);
            m_centre.x = std::clamp(m_centre.x, -m_width, m_width);
            m_centre.z = std::clamp(m_centre.z, -m_depth, m_depth);
        }
        m_mouse = mouse;
        if (!m_mouseInside) {
            TRACKMOUSEEVENT leave{sizeof(leave), TME_LEAVE, m_window, 0};
            m_mouseInside = TrackMouseEvent(&leave);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        m_mouseInside = false;
        return 0;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN: {
        m_mouse = mouse;
        m_mouseInside = true;
        SetCapture(m_window);
        m_drag = message != WM_LBUTTONDOWN ? Drag::Pan : Drag::Orbit;
        // The panel works out for itself what is under the mouse, so only see whether it is.
        const auto [origin, direction] = mouseRay();
        if (m_drag == Drag::Orbit && m_hud.hit(origin, direction)) {
            m_drag = Drag::Panel;
            updateHud(now());  // now, because the button may be up again before the next frame
        }
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
        ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        if (std::exchange(m_drag, Drag::None) == Drag::Panel) updateHud(now());  // lets go
        return 0;
    case WM_MOUSEWHEEL:
        m_zoom = std::clamp(m_zoom * std::pow(0.9f, float(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA), 0.15f, 3.0f);
        return 0;
    case WM_KEYDOWN:
        onKey(wParam, lParam & (1 << 30));
        return 0;
    default:
        return DefWindowProcW(m_window, message, wParam, lParam);
    }
}

void WindowsApp::onKey(WPARAM key, bool repeated) {
    switch (key) {
    case VK_RIGHT: Hud::stepSide(m_width, m_depth, 1); act(Hud::Action::Changed); break;
    case VK_LEFT: Hud::stepSide(m_width, m_depth, -1); act(Hud::Action::Changed); break;
    case VK_UP: Hud::stepSide(m_depth, m_width, 1); act(Hud::Action::Changed); break;
    case VK_DOWN: Hud::stepSide(m_depth, m_width, -1); act(Hud::Action::Changed); break;
    case VK_PRIOR: Hud::stepHeight(m_settings, 1); act(Hud::Action::Changed); break;
    case VK_NEXT: Hud::stepHeight(m_settings, -1); act(Hud::Action::Changed); break;
    case VK_SPACE:
    case 'R':
        if (!repeated) act(Hud::Action::Regrow);  // holding it down would only throw away terrains
        break;
    case 'Z':
        if (GetKeyState(VK_CONTROL) < 0) act(Hud::Action::Undo);
        break;
    case 'G': togglePage(Hud::Page::Generator); break;
    case 'L': togglePage(Hud::Page::Landmarks); break;
    case 'I': togglePage(Hud::Page::Glaciers); break;
    case 'P': m_hudInRoom = !m_hudInRoom; m_hud.leave(); break;
    case VK_HOME: resetView(); break;
    }
}

// Shows a page of the panel, or the first one if it is open already.
void WindowsApp::togglePage(Hud::Page page) { m_hud.show(m_hud.page() == page ? Hud::Page::Terrain : page); }

void WindowsApp::act(Hud::Action action) {
    if (action == Hud::Action::Regrow) {
        m_terrain->reset();
        m_growing = m_heightsChanged = true;
    } else if (action == Hud::Action::Undo) {
        if (!m_history.canUndo() || m_hud.sliding()) return;
        const History::Version& before = m_history.undo();
        m_settings = before.settings;
        if (m_width != before.width || m_depth != before.depth) {
            m_width = before.width;
            m_depth = before.depth;
            newTerrain(before.seed);
            m_growing = m_terrain->finishNoise();
        } else {
            m_growing = m_terrain->restore(m_settings, before.seed);
        }
        m_heightsChanged = true;
    } else if (action == Hud::Action::Changed) {
        if (m_width != m_terrain->width() || m_depth != m_terrain->depth()) {
            newTerrain(m_terrain->seed());
            m_growing = m_terrain->finishNoise();
            m_heightsChanged = true;
        } else if (!m_hud.sliding() || m_terrain->appliesAtOnce(m_settings)) {  // otherwise when the slider is let go
            m_growing = m_terrain->apply(m_settings);
            m_heightsChanged = true;
        }
    }
    if (action != Hud::Action::None && !m_hud.sliding()) remember();
}

void WindowsApp::newTerrain(unsigned seed) {
    m_terrain = std::make_unique<Terrain>(m_width, m_depth, m_settings, seed);
    m_terrainRenderer->setTerrain(*m_terrain);
    m_growing = true;
}

void WindowsApp::resetView() {
    m_centre = {};
    m_yaw = 0.45f;
    m_pitch = 0.55f;
    m_zoom = 1;
}

// Follows the size of the terrain, so that it always fits the window.
float WindowsApp::viewDistance() const { return 1.4f * std::hypot(m_width, m_depth) * m_zoom + 0.1f; }

XrPosef WindowsApp::cameraPose() const {
    const float yaw = m_yaw / 2, tilt = -m_pitch / 2;
    XrPosef pose;
    pose.orientation = {std::cos(yaw) * std::sin(tilt), std::sin(yaw) * std::cos(tilt), -std::sin(yaw) * std::sin(tilt), std::cos(yaw) * std::cos(tilt)};
    pose.position = {0, 0, 0};
    pose.position = m_centre + transform(pose, {0, 0, viewDistance()});
    return pose;
}

XrFovf WindowsApp::cameraFov() const {
    const float side = std::atan(std::tan(kHalfFov) * float(m_extent.width) / float(std::max(1u, m_extent.height)));
    return {-side, side, kHalfFov, -kHalfFov};
}

std::pair<XrVector3f, XrVector3f> WindowsApp::mouseRay() const {
    const float up = std::tan(kHalfFov), pixel = 2 * up / float(std::max(1u, m_extent.height));
    const Mat4 camera = fromPose(cameraPose());
    const XrVector3f direction{(float(m_mouse.x) + 0.5f - float(m_extent.width) / 2) * pixel, up - (float(m_mouse.y) + 0.5f) * pixel, -1};
    return {transformPoint(camera, {0, 0, 0}), normalize(transformDirection(camera, direction))};
}

void WindowsApp::updateHud(double time) {
    Hud::Model model;
    model.settings = &m_settings;
    model.terrain = m_terrain.get();
    model.width = &m_width;
    model.depth = &m_depth;
    model.canUndo = m_history.canUndo();
    m_hud.layout(model);

    const XrPosef camera = cameraPose();
    const auto [origin, direction] = mouseRay();
    if (m_hudInRoom) {
        m_hud.drag(origin, direction);
        m_hud.standBeside(camera.position, kTerrainPose, m_width, m_depth, time);
    } else {
        // Fixed to the top left of the window, at a constant size unless the window is too small.
        const float pixel = 2 * std::tan(kHalfFov) * kHudDistance / float(m_extent.height), dpi = float(GetDpiForWindow(m_window)) / 96;
        const float margin = kHudMargin * dpi, wanted = kHudPixels * dpi / m_hud.width();  // pixels per unit
        const float scale = std::min({wanted, (float(m_extent.height) - 2 * margin) / m_hud.height(), (float(m_extent.width) - 2 * margin) / m_hud.width()});
        XrPosef pose = camera;
        pose.position = transform(camera, {(margin + scale * m_hud.width() / 2 - float(m_extent.width) / 2) * pixel,
                                           (float(m_extent.height) / 2 - margin - scale * m_hud.height() / 2) * pixel, -kHudDistance});
        m_hud.place(pose, std::max(scale, 1.0f) * pixel);
    }
    const bool usable = m_drag == Drag::Panel || (m_drag == Drag::None && m_mouseInside);
    act(m_hud.update(usable ? m_hud.hit(origin, direction, m_drag == Drag::Panel) : std::nullopt, m_drag == Drag::Panel));
}

void WindowsApp::buildOverlay() {
    m_overlay->clear();
    // A plain table, just below the terrain so that the two don't flicker.
    XrPosef table = kTerrainPose;
    table.position.y = -0.002f;
    const float diagonal = std::hypot(m_width, m_depth);
    m_overlay->addRectangle(table, m_width + 0.08f * diagonal, m_depth + 0.08f * diagonal, 0.005f * diagonal, kTableFill, kTableEdge);
    m_hud.draw(*m_overlay);

    const XrPosef camera = cameraPose();
    if (m_hudInRoom && m_mouseInside) {
        const auto [origin, direction] = mouseRay();
        if (const auto point = m_hud.hit(origin, direction))
            m_overlay->addRing(m_hud.toWorld(*point), camera.position, 0.006f, 0.0015f, 1, kPointer);
    }
    const float pixel = 2 * std::tan(kHalfFov) * kHudDistance / float(m_extent.height), dpi = float(GetDpiForWindow(m_window)) / 96;
    XrPosef screen = camera;
    screen.position = transform(camera, {0, 0, -kHudDistance});
    // On one line if there is room beside the panel, or else on two.
    const std::string first = "Drag: turn   Right drag: move   Wheel: zoom   Arrows: size   PgUp/PgDn: height   Home: reset view";
    const std::string second = "R: regrow   Ctrl+Z: undo   G: generator   L: landmarks   I: glaciers   P: panel in room";
    const float size = 13 * dpi, room = float(m_extent.width) - (kHudPixels + 3 * kHudMargin) * dpi;
    auto write = [&](const std::string& text, float line) {
        if (m_overlay->textWidth(text, size) > room) return;
        m_overlay->addText(screen, {(float(m_extent.width) / 2 - kHudMargin * dpi) * pixel, (kHudMargin * dpi + line * size * 1.5f - float(m_extent.height) / 2) * pixel}, size * pixel, 1, text, kHelp);
    };
    if (const std::string both = first + "   " + second; m_overlay->textWidth(both, size) <= room) {
        write(both, 0);
    } else {
        write(first, 1);
        write(second, 0);
    }
}

void WindowsApp::renderFrame() {
    if (m_rendering) return;  // a message arrived while drawing
    if (m_resized || !m_swapchain) createSwapchain();
    if (m_targets.empty()) return;
    m_rendering = true;

    const Frame& frame = m_frames[m_frameIndex];
    VK_CHECK(vkWaitForFences(m_vk->device, 1, &frame.fence, VK_TRUE, UINT64_MAX));
    uint32_t imageIndex = 0;
    const VkResult acquired = vkAcquireNextImageKHR(m_vk->device, m_swapchain, UINT64_MAX, frame.acquired, VK_NULL_HANDLE, &imageIndex);
    if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
        m_resized = true;
        m_rendering = false;
        return;
    }
    if (acquired != VK_SUBOPTIMAL_KHR) VK_CHECK(acquired);
    VK_CHECK(vkResetFences(m_vk->device, 1, &frame.fence));

    // This can replace the terrain, so it comes before recording anything about it.
    updateHud(now());
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(frame.cmd, &begin));
    if (m_growing) {
        m_growing = m_terrain->update();
        m_heightsChanged |= m_terrain->changed();
        if (!m_growing) LOGI("Finished %.2f x %.2f m, highest point %.3f m", m_width, m_depth, m_terrain->maxHeight());
    }
    if (std::exchange(m_heightsChanged, false)) m_terrainRenderer->upload(frame.cmd, m_frameIndex, *m_terrain);

    VkClearValue clear[2]{};
    memcpy(clear[0].color.float32, kBackground, sizeof(kBackground));
    clear[1].depthStencil.depth = 1.0f;
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass = m_renderPass;
    pass.framebuffer = m_targets[imageIndex].framebuffer;
    pass.renderArea.extent = m_extent;
    pass.clearValueCount = 2;
    pass.pClearValues = clear;
    vkCmdBeginRenderPass(frame.cmd, &pass, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport{0, 0, float(m_extent.width), float(m_extent.height), 0, 1};
    const VkRect2D scissor{{0, 0}, m_extent};
    vkCmdSetViewport(frame.cmd, 0, 1, &viewport);
    vkCmdSetScissor(frame.cmd, 0, 1, &scissor);

    // The shaders draw to two eyes, but only the first is on here.
    const Mat4 viewProjection = projection(cameraFov(), kNear, kFar) * rigidInverse(fromPose(cameraPose()));
    const Mat4 terrain = viewProjection * terrainToWorld(kTerrainPose, *m_terrain);
    m_terrainRenderer->draw(frame.cmd, m_frameIndex, {terrain, terrain}, m_noDepthSet);
    buildOverlay();
    m_overlay->draw(frame.cmd, m_frameIndex, {viewProjection, viewProjection});
    vkCmdEndRenderPass(frame.cmd);
    VK_CHECK(vkEndCommandBuffer(frame.cmd));

    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &frame.acquired;
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &frame.cmd;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &m_targets[imageIndex].rendered;
    VK_CHECK(vkQueueSubmit(m_vk->queue, 1, &submit, frame.fence));
    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &m_targets[imageIndex].rendered;
    present.swapchainCount = 1;
    present.pSwapchains = &m_swapchain;
    present.pImageIndices = &imageIndex;
    const VkResult presented = vkQueuePresentKHR(m_vk->queue, &present);
    if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) m_resized = true;
    else VK_CHECK(presented);
    m_frameIndex = (m_frameIndex + 1) % kFramesInFlight;
    m_rendering = false;
}
