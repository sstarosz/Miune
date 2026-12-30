// Miune — Vulkan canvas backend implementation.
#include "miune/backend/vulkan/vulkan_canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include <vulkan/vulkan.h>

#include "shaders/miune2d.vert.spv.h"
#include "shaders/miune_mesh.vert.spv.h"
#include "shaders/miune2d.frag.spv.h"
#include "shaders/miune2d.frag.dual.spv.h"

#include "text_engine.hpp"
#include "window_surface.hpp"

namespace miune { inline namespace v1 {

namespace {

#define VK_CHECK(expr, msg)                                        \
    do {                                                           \
        const VkResult r_ = (expr);                                \
        if (r_ != VK_SUCCESS) {                                    \
            std::fprintf(stderr, "[vulkan] %s: %d\n", msg, (int)r_); \
            return false;                                          \
        }                                                          \
    } while (0)

constexpr std::uint32_t kShapeFlagTextured = 1u;
constexpr std::uint32_t kShapeFlagStroke = 2u;
constexpr std::uint32_t kShapeFlagClearType = 4u;   // glyph with R,G,B coverage
constexpr std::uint32_t kShapeFlagSolid = 8u;
constexpr std::uint32_t kShapeFlagMask = 16u;       // a piece of a line (see miune2d.frag)

// Glyph atlas pages hold 4 bytes per pixel: R,G,B coverage (equal for
// grayscale glyphs) + max coverage in A.
constexpr int kGlyphBpp = 4;

// Push constants shared by both shader stages (see miune2d.vert/.frag).
struct PushConstants {
    float scale[2];
    float fbSize[2];
    float gammaRatios[4];
    float contrast[2];   // grayscale, ClearType
    float pad[2];
};
// Follows them, for one mesh draw.
struct MeshConstants {
    float matrix[4];
    float move[2];
    float pad[2];
    float color[4];
};
static_assert(sizeof(PushConstants) == 48 && sizeof(MeshConstants) == 48);

// DirectWrite's gamma-correction ratios for a display gamma (the same table
// Direct2D uses; via Microsoft Terminal, MIT license).
void gammaRatios(float gamma, float out[4]) {
    static const float kRatios[13][4] = {
        {0.0000f, 0.0000f, 0.0000f, 0.0000f},  {0.0166f, -0.0807f, 0.2227f, -0.0751f},
        {0.0350f, -0.1760f, 0.4325f, -0.1370f}, {0.0543f, -0.2821f, 0.6302f, -0.1876f},
        {0.0739f, -0.3963f, 0.8167f, -0.2287f}, {0.0933f, -0.5161f, 0.9926f, -0.2616f},
        {0.1121f, -0.6395f, 1.1588f, -0.2877f}, {0.1300f, -0.7649f, 1.3159f, -0.3080f},
        {0.1469f, -0.8911f, 1.4644f, -0.3234f}, {0.1627f, -1.0170f, 1.6051f, -0.3347f},
        {0.1773f, -1.1420f, 1.7385f, -0.3426f}, {0.1908f, -1.2652f, 1.8650f, -0.3476f},
        {0.2031f, -1.3864f, 1.9851f, -0.3501f},
    };
    const float norm13 = static_cast<float>(65536.0 / (255.0 * 255.0) * 4.0);
    const float norm24 = static_cast<float>(256.0 / 255.0 * 4.0);
    const int i = std::clamp(static_cast<int>(std::lround(gamma * 10.f)), 10, 22) - 10;
    out[0] = kRatios[i][0] / 4.f * norm13;
    out[1] = kRatios[i][1] / 4.f * norm24;
    out[2] = kRatios[i][2] / 4.f * norm13;
    out[3] = kRatios[i][3] / 4.f * norm24;
}

constexpr int kMaxGlyphPages = 16;
constexpr int kGlyphPageSize = 256;
constexpr int kMaxImagePages = 16;      // RGBA pages for drawImage
constexpr int kImagePageSize = 256;
constexpr float kImagePageBase = 256.f; // page ids >= this = the image array
// Images larger than a page get a texture of their own. Up to this many at
// once, and while they take less GPU memory than the budget (an image that
// is drawn always gets one; older ones make room).
constexpr std::uint32_t kMaxBigImages = 256;
constexpr VkDeviceSize kBigImageBudget = 512u * 1024 * 1024;
constexpr VkDeviceSize kVertexBufferSize = 4u * 1024 * 1024;   // ~65k vertices; grows
constexpr int kFramesInFlight = 2;
constexpr VkSampleCountFlagBits kSamples = VK_SAMPLE_COUNT_4_BIT;   // every GPU has 4
constexpr VkDeviceSize kMeshBlockSize = 4u * 1024 * 1024;   // ~200k triangles
constexpr std::size_t kMaxStreamedIndices = 3000;   // of fillPolygon
// Glyphs are rasterized up to this em size (they must fit a page) and drawn
// enlarged beyond it.
constexpr float kMaxGlyphEm = 160.f;

// One batched vertex (64 bytes). Every primitive fills the same layout;
// the fragment shader picks the code path from the shape flags.
struct alignas(4) Vertex {
    float posX, posY;        // corner position on the canvas, DIP
    float localX, localY;    // the same corner relative to the rect's origin
    float rectW, rectH;      // rect size (textured quads: u0, v0)
    float u, v;              // atlas UV (textured quads)
    float r, g, b, a;        // color
    float radius;            // corner radius (textured quads: u1)
    float stroke;            // stroke width (textured quads: v1)
    float flags;             // kShapeFlag*
    float page;              // atlas page (textured quads)
};

// What to draw for one quad. The rect, radius and stroke are in the quad's own
// coordinates, which toCanvas maps to the canvas (DIPs).
struct Quad {
    RectF rect;
    Affine2D toCanvas;
    float radius = 0.f;
    float stroke = 0.f;
    std::uint32_t flags = 0;
    float u0 = 0.f, v0 = 0.f, u1 = 1.f, v1 = 1.f;
    float page = 0.f;
};

// One draw call: quads and polygons from the frame's vertex buffer, or a mesh.
struct Batch {
    std::uint32_t firstVertex = 0;
    std::uint32_t vertexCount = 0;   // of a mesh: its indices
    VkRect2D scissor{};
    VkPipeline pipeline = VK_NULL_HANDLE;   // unless it is the one for shapes
    VkDescriptorSet set = VK_NULL_HANDLE;   // unless it is the shared one
    VkBuffer meshBuf = VK_NULL_HANDLE;   // set for a mesh
    VkDeviceSize meshVertices = 0;       // offsets into meshBuf
    VkDeviceSize meshIndices = 0;
    MeshConstants mesh{};
};

// A part of GPU memory that meshes are placed in one after another. It is
// emptied as a whole once none of them is alive.
struct MeshBlock {
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkDeviceSize size = 0, used = 0;
    int live = 0;
};
struct GpuMesh {
    std::weak_ptr<const void> lifetime;   // of the app's Mesh
    MeshBlock* block = nullptr;
    VkDeviceSize vertices = 0, indices = 0;   // offsets into the block
    std::uint32_t indexCount = 0;
    std::uint64_t lastUsed = 0;   // submit
};
// Mesh data on its way to the GPU.
struct Upload {
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    VkBuffer dst = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    std::uint64_t submit = 0;   // that copies it
};

// An image too large for the image pages: a texture of its own, with a
// descriptor set that has it in place of the pages (as layer 0).
struct BigImage {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkDeviceSize bytes = 0;
    std::uint32_t w = 0, h = 0;               // of the texture
    std::weak_ptr<const void> lifetime;        // of the Bitmap's pixels
    std::uint64_t lastUsed = 0;                // submit
    Upload upload;                             // its pixels, until copied
    bool uploaded = false;
};

// A unit of draw state for the current frame.
struct FrameResources {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore acquireSem = VK_NULL_HANDLE;   // signaled when THIS frame's
                                               // swapchain image is available
    VkBuffer vertexBuf = VK_NULL_HANDLE;
    VkDeviceMemory vertexMem = VK_NULL_HANDLE;
    void* vertexPtr = nullptr;      // mapped
    VkDeviceSize vertexSize = 0;
};

std::uint32_t findMemoryType(VkPhysicalDevice gpu, std::uint32_t typeBits,
                             VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(gpu, &mp);
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props)
            return i;
    }
    return 0;
}

// Validation-layer messenger: routes driver diagnostics to stderr.
VkBool32 VKAPI_PTR debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT,
                                 VkDebugUtilsMessageTypeFlagsEXT,
                                 const VkDebugUtilsMessengerCallbackDataEXT* data,
                                 void*) {
    std::fprintf(stderr, "[vulkan validation] %s\n", data->pMessage);
    return VK_FALSE;
}

bool g_validationAvailable = false;

// Null when the instance cannot report.
VkDebugUtilsMessengerEXT createDebugMessenger(VkInstance instance) {
    auto createMessenger =
        reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
    if (!createMessenger) return VK_NULL_HANDLE;
    VkDebugUtilsMessengerCreateInfoEXT mi{};
    mi.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                         VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                     VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                     VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    mi.pfnUserCallback = debugCallback;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    if (createMessenger(instance, &mi, nullptr, &messenger) != VK_SUCCESS) return VK_NULL_HANDLE;
    return messenger;
}

} // namespace

struct VulkanCanvas::Impl {
    void* window = nullptr;   // the native handle; null when offscreen
    bool initialized = false;
    bool failed = false;
    float dpiScale = 1.f;

    // instance / device
    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger = VK_NULL_HANDLE;
    VkPhysicalDevice gpu = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t queueFamily = 0;
    bool dualSource = false;   // dualSrcBlend enabled: ClearType text possible

    // surface / swapchain; none when offscreen
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapFormat = VK_FORMAT_B8G8R8A8_UNORM;
    VkExtent2D extent{};
    std::vector<VkImage> swapImages;
    std::vector<VkImageView> swapViews;

    // persistent composition target (partial repaints preserve it)
    VkImage composeImage = VK_NULL_HANDLE;
    VkDeviceMemory composeMem = VK_NULL_HANDLE;
    VkImageView composeView = VK_NULL_HANDLE;
    bool composeFresh = true;   // first frame must CLEAR
    // What is drawn into: composeImage with several samples per pixel. Each
    // frame ends by resolving it; its samples are kept for partial repaints.
    VkImage sampleImage = VK_NULL_HANDLE;
    VkDeviceMemory sampleMem = VK_NULL_HANDLE;
    VkImageView sampleView = VK_NULL_HANDLE;

    // render passes: CLEAR (first frame) and LOAD (dirty-region repaints)
    VkRenderPass passClear = VK_NULL_HANDLE;
    VkRenderPass passLoad = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;

    // pipeline
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipeline meshPipeline = VK_NULL_HANDLE;
    VkPipeline maskPipeline = VK_NULL_HANDLE;     // the pieces of a line
    VkPipeline revealPipeline = VK_NULL_HANDLE;   // and then its color
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;

    // glyph atlas (RGBA coverage pages in a texture array)
    VkImage atlasImage = VK_NULL_HANDLE;
    VkDeviceMemory atlasMem = VK_NULL_HANDLE;
    VkImageView atlasView = VK_NULL_HANDLE;
    int atlasPages = 0;         // allocated pages
    int atlasUsedPages = 0;     // pages with content

    // image array (RGBA pages for drawImage)
    VkImage imageArray = VK_NULL_HANDLE;
    VkDeviceMemory imageArrayMem = VK_NULL_HANDLE;
    VkImageView imageArrayView = VK_NULL_HANDLE;
    struct ImageSlot {
        int page = 0;
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    };
    std::unordered_map<std::uint64_t, ImageSlot> imageSlots;   // by contentId
    bool imageArrayFull = false;   // start over at the next frame
    std::array<std::vector<std::uint8_t>, kMaxImagePages> imagePagesData;
    std::array<int, kMaxImagePages> imageCursorX{};
    std::array<int, kMaxImagePages> imageCursorY{};
    int imagePagesUsed = 0;
    bool imagesNeedsUpload = false;

    // images too large for the pages, by contentId
    std::unordered_map<std::uint64_t, BigImage> bigImages;
    VkDescriptorPool bigImagePool = VK_NULL_HANDLE;
    VkDeviceSize bigImageBytes = 0;
    std::uint32_t maxTextureSide = 4096;   // the device's limit

    // command pool + frame resources
    VkCommandPool commandPool = VK_NULL_HANDLE;
    std::array<FrameResources, kFramesInFlight> frames{};
    int frameIndex = 0;
    // ONE present semaphore PER SWAPCHAIN IMAGE: a present may still
    // reference the image's semaphore when the same image is acquired again.
    std::vector<VkSemaphore> presentSems;

    // staging buffer for glyph-atlas uploads (host-visible, reused)
    VkBuffer stagingBuf = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    std::uint8_t* stagingPtr = nullptr;
    bool atlasNeedsUpload = false;
    bool atlasReady = false;   // the atlas image has been transitioned

    // frame recording state
    std::vector<Batch> batches;
    std::vector<Vertex> vertices;   // of all batches but the meshes
    std::vector<RectF> clipStack;   // canvas DIPs, transforms applied
    int emptyClipLevels = 0;
    RectF currentClip;     // intersection of the clip stack
    bool frameActive = false;

    // text: the platform's engine shapes and rasterizes; glyph coverage is packed 1:1 into the RGBA atlas pages
    // and drawn pixel-aligned.
    detail::TextEngine textEngine;
    struct Glyph {
        int page = 0;
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0;   // atlas UV
        int left = 0, top = 0, w = 0, h = 0;    // physical px, baseline-relative
        bool clearType = false;
    };
    std::unordered_map<std::uint64_t, Glyph> glyphs;   // TextEngine glyph key
    std::array<std::vector<std::uint8_t>, kMaxGlyphPages> atlasPagesData;
    // Shelf packer state per page.
    std::array<int, kMaxGlyphPages> shelfX{};
    std::array<int, kMaxGlyphPages> shelfY{};
    std::array<int, kMaxGlyphPages> shelfH{};
    // The submit each page was last drawn in; a full atlas reuses the page that
    // has been unused the longest.
    std::array<std::uint64_t, kMaxGlyphPages> pageUsed{};
    std::uint64_t submits = kFramesInFlight;   // of finished frames
    std::vector<detail::PlacedGlyph> placed;   // scratch for drawText

    // meshes, kept on the GPU while the app keeps them
    std::unordered_map<std::uint64_t, GpuMesh> meshes;   // by Mesh::id
    std::vector<std::unique_ptr<MeshBlock>> meshBlocks;
    std::vector<Upload> uploads;       // to copy with the next submit
    std::vector<Upload> oldUploads;    // copied; freed once the GPU is done

    // ---- lifecycle ----
    bool init();   // `window` or `extent`, and `dpiScale`, are set
    bool createInstance();
    bool pickDevice();
    VkPresentModeKHR presentMode() const;
    bool createSurfaceSwapchain();
    bool createComposeTarget();
    bool createRenderPasses();
    bool createPipeline();
    bool createAtlas();
    bool createFrames();
    void destroyAll();

    // ---- helpers ----
    int recordAndSubmit();
    void recordPresentBlit(VkCommandBuffer cmd, VkImage target) const;
    VkRect2D scissorFor(const RectF& r) const;
    void addQuad(const Quad& q, Color c);
    void newBatch();
    Vertex* addVertices(std::size_t count);
    bool sendVertices(FrameResources& fr);
    bool createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                      VkMemoryPropertyFlags props, VkBuffer& buf, VkDeviceMemory& mem);
    GpuMesh* gpuMesh(const Mesh& mesh);
    MeshBlock* meshBlock(VkDeviceSize size);
    void freeUnusedMeshes();
    void freeUpload(const Upload& u);
    void destroySampleImage();
    const ImageSlot* imageSlot(const Bitmap& img);
    BigImage* bigImage(const Bitmap& img);
    void freeBigImage(BigImage& b);
    bool evictBigImage();
    void freeUnusedBigImages();

    // ---- text ----
    const Glyph* glyphFor(std::uint64_t key);
    bool packGlyph(const detail::GlyphBitmap& bmp, Glyph& g);
    bool freeGlyphPage();
};

// ---------------------------------------------------------------------------
// Init / teardown
// ---------------------------------------------------------------------------

VulkanCanvas::VulkanCanvas() : impl_(new Impl()) {}
VulkanCanvas::~VulkanCanvas() {
    if (impl_) impl_->destroyAll();
}

bool VulkanCanvas::ok() const { return impl_ && impl_->initialized && !impl_->failed; }

bool VulkanCanvas::init(void* window) {
    if (ok()) return true;
    if (!window) return false;
    startOver();
    impl_->window = window;
    impl_->dpiScale = detail::windowScale(window);
    return impl_->init();
}

bool VulkanCanvas::initOffscreen(int width, int height, float scale) {
    if (ok()) return true;
    if (width <= 0 || height <= 0 || !(scale > 0.f)) return false;
    startOver();
    const auto pixels = [scale](int dips) {
        return static_cast<std::uint32_t>(
            std::max(1L, std::lround(static_cast<float>(dips) * scale)));
    };
    impl_->extent = {pixels(width), pixels(height)};
    impl_->dpiScale = scale;
    return impl_->init();
}

// Drops what a lost device or a failed start left.
void VulkanCanvas::startOver() {
    impl_->destroyAll();
    impl_ = std::make_unique<Impl>();
}

bool VulkanCanvas::Impl::init() {
    if (!detail::vulkanInstalled()) {
        std::fprintf(stderr, "[vulkan] not installed\n");
        return false;
    }
    if (!textEngine.init()) std::fprintf(stderr, "[vulkan] no text engine: text disabled\n");
    textEngine.setDpiScale(dpiScale);
    if (!createInstance()) return false;
    if (!pickDevice()) return false;
    textEngine.setClearTypeAllowed(dualSource);
    if (window && !createSurfaceSwapchain()) return false;
    if (!createComposeTarget()) return false;
    if (!createRenderPasses()) return false;
    if (!createPipeline()) return false;
    if (!createAtlas()) return false;
    if (!createFrames()) return false;
    initialized = true;
    return true;
}

void VulkanCanvas::resize(void* window) {
    if (!ok() || !impl_->window) return;
    impl_->window = window;
    impl_->dpiScale = detail::windowScale(window);
    impl_->textEngine.setDpiScale(impl_->dpiScale);
    // Recreate everything size-dependent.
    vkDeviceWaitIdle(impl_->device);
    for (auto& fr : impl_->frames) {
        if (fr.cmd) vkFreeCommandBuffers(impl_->device, impl_->commandPool, 1, &fr.cmd);
        if (fr.fence) vkDestroyFence(impl_->device, fr.fence, nullptr);
        if (fr.acquireSem) vkDestroySemaphore(impl_->device, fr.acquireSem, nullptr);
        if (fr.vertexBuf) vkDestroyBuffer(impl_->device, fr.vertexBuf, nullptr);
        if (fr.vertexMem) vkFreeMemory(impl_->device, fr.vertexMem, nullptr);
        fr = FrameResources{};
    }
    if (impl_->framebuffer) {
        vkDestroyFramebuffer(impl_->device, impl_->framebuffer, nullptr);
        impl_->framebuffer = VK_NULL_HANDLE;
    }
    for (auto v : impl_->swapViews) vkDestroyImageView(impl_->device, v, nullptr);
    impl_->swapViews.clear();
    impl_->swapImages.clear();
    for (auto s : impl_->presentSems) vkDestroySemaphore(impl_->device, s, nullptr);
    impl_->presentSems.clear();
    if (impl_->swapchain) {
        vkDestroySwapchainKHR(impl_->device, impl_->swapchain, nullptr);
        impl_->swapchain = VK_NULL_HANDLE;
    }
    if (impl_->surface) {
        vkDestroySurfaceKHR(impl_->instance, impl_->surface, nullptr);
        impl_->surface = VK_NULL_HANDLE;
    }
    if (impl_->commandPool) {
        vkDestroyCommandPool(impl_->device, impl_->commandPool, nullptr);
        impl_->commandPool = VK_NULL_HANDLE;
    }
    if (impl_->stagingBuf) {
        vkDestroyBuffer(impl_->device, impl_->stagingBuf, nullptr);
        impl_->stagingBuf = VK_NULL_HANDLE;
    }
    if (impl_->stagingMem) {
        vkFreeMemory(impl_->device, impl_->stagingMem, nullptr);
        impl_->stagingMem = VK_NULL_HANDLE;
        impl_->stagingPtr = nullptr;
    }
    impl_->destroySampleImage();
    if (impl_->composeView) {
        vkDestroyImageView(impl_->device, impl_->composeView, nullptr);
        impl_->composeView = VK_NULL_HANDLE;
    }
    if (impl_->composeImage) {
        vkDestroyImage(impl_->device, impl_->composeImage, nullptr);
        impl_->composeImage = VK_NULL_HANDLE;
    }
    if (impl_->composeMem) {
        vkFreeMemory(impl_->device, impl_->composeMem, nullptr);
        impl_->composeMem = VK_NULL_HANDLE;
    }
    if (!impl_->createSurfaceSwapchain()) {
        impl_->failed = true;
        return;
    }
    if (!impl_->createComposeTarget() || !impl_->createRenderPasses() ||
        !impl_->createFrames()) {
        impl_->failed = true;
        return;
    }
    impl_->composeFresh = true;
}

void VulkanCanvas::Impl::destroyAll() {
    if (!device) {
        // No device — the instance may still exist.
        if (debugMessenger) {
            auto destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
            if (destroyMessenger) destroyMessenger(instance, debugMessenger, nullptr);
            debugMessenger = VK_NULL_HANDLE;
        }
        if (instance) vkDestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE;
        return;
    }
    vkDeviceWaitIdle(device);
    for (auto& fr : frames) {
        if (fr.cmd) vkFreeCommandBuffers(device, commandPool, 1, &fr.cmd);
        if (fr.fence) vkDestroyFence(device, fr.fence, nullptr);
        if (fr.acquireSem) vkDestroySemaphore(device, fr.acquireSem, nullptr);
        if (fr.vertexBuf) vkDestroyBuffer(device, fr.vertexBuf, nullptr);
        if (fr.vertexMem) vkFreeMemory(device, fr.vertexMem, nullptr);
    }
    if (framebuffer) vkDestroyFramebuffer(device, framebuffer, nullptr);
    if (passClear) vkDestroyRenderPass(device, passClear, nullptr);
    if (passLoad) vkDestroyRenderPass(device, passLoad, nullptr);
    if (pipeline) vkDestroyPipeline(device, pipeline, nullptr);
    if (meshPipeline) vkDestroyPipeline(device, meshPipeline, nullptr);
    if (maskPipeline) vkDestroyPipeline(device, maskPipeline, nullptr);
    if (revealPipeline) vkDestroyPipeline(device, revealPipeline, nullptr);
    for (const auto& block : meshBlocks) {
        vkDestroyBuffer(device, block->buf, nullptr);
        vkFreeMemory(device, block->mem, nullptr);
    }
    for (const Upload& u : uploads) freeUpload(u);
    for (const Upload& u : oldUploads) freeUpload(u);
    for (auto& [id, b] : bigImages) {
        b.set = VK_NULL_HANDLE;   // the pool goes as a whole
        freeBigImage(b);
    }
    bigImages.clear();
    bigImageBytes = 0;
    if (bigImagePool) vkDestroyDescriptorPool(device, bigImagePool, nullptr);
    bigImagePool = VK_NULL_HANDLE;
    destroySampleImage();
    if (pipelineLayout) vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
    if (setLayout) vkDestroyDescriptorSetLayout(device, setLayout, nullptr);
    if (descriptorPool) vkDestroyDescriptorPool(device, descriptorPool, nullptr);
    if (sampler) vkDestroySampler(device, sampler, nullptr);
    if (atlasView) vkDestroyImageView(device, atlasView, nullptr);
    if (atlasImage) vkDestroyImage(device, atlasImage, nullptr);
    if (atlasMem) vkFreeMemory(device, atlasMem, nullptr);
    if (imageArrayView) vkDestroyImageView(device, imageArrayView, nullptr);
    if (imageArray) vkDestroyImage(device, imageArray, nullptr);
    if (imageArrayMem) vkFreeMemory(device, imageArrayMem, nullptr);
    if (composeView) vkDestroyImageView(device, composeView, nullptr);
    if (composeImage) vkDestroyImage(device, composeImage, nullptr);
    if (composeMem) vkFreeMemory(device, composeMem, nullptr);
    for (auto v : swapViews) vkDestroyImageView(device, v, nullptr);
    for (auto s : presentSems) vkDestroySemaphore(device, s, nullptr);
    presentSems.clear();
    if (swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
    if (surface) vkDestroySurfaceKHR(instance, surface, nullptr);
    if (commandPool) vkDestroyCommandPool(device, commandPool, nullptr);
    if (stagingBuf) vkDestroyBuffer(device, stagingBuf, nullptr);
    if (stagingMem) vkFreeMemory(device, stagingMem, nullptr);
    vkDestroyDevice(device, nullptr);
    if (debugMessenger) {
        auto destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
        if (destroyMessenger) destroyMessenger(instance, debugMessenger, nullptr);
        debugMessenger = VK_NULL_HANDLE;
    }
    vkDestroyInstance(instance, nullptr);
    device = VK_NULL_HANDLE;
    instance = VK_NULL_HANDLE;
    initialized = false;
}

// ---------------------------------------------------------------------------
// Instance / device
// ---------------------------------------------------------------------------

bool VulkanCanvas::Impl::createInstance() {
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "Miune";
    app.applicationVersion = VK_MAKE_VERSION(0, 2, 0);
    app.apiVersion = VK_API_VERSION_1_2;

    std::vector<const char*> extensions{VK_EXT_DEBUG_UTILS_EXTENSION_NAME};
    if (window) {
        extensions.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
        extensions.push_back(detail::windowSurfaceExtension());
    }

    // Enable the validation layer when it is installed (the layer names are not
    // #defined by the headers). It is slow, so only in debug builds or when
    // MIUNE_VULKAN_VALIDATION is set.
#ifdef NDEBUG
    const bool wantValidation = std::getenv("MIUNE_VULKAN_VALIDATION") != nullptr;
#else
    const bool wantValidation = true;
#endif
    bool hasValidation = false;
    if (wantValidation) {
        std::uint32_t layerCount = 0;
        vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
        std::vector<VkLayerProperties> available(layerCount);
        vkEnumerateInstanceLayerProperties(&layerCount, available.data());
        for (const auto& l : available) {
            if (std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0)
                hasValidation = true;
        }
    }
    g_validationAvailable = hasValidation;
    const char* validationLayer = "VK_LAYER_KHRONOS_validation";
    const char* layers[] = {validationLayer};
    const std::uint32_t enabledLayers = hasValidation ? 1u : 0u;

    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    ci.ppEnabledExtensionNames = extensions.data();
    ci.enabledLayerCount = enabledLayers;
    ci.ppEnabledLayerNames = hasValidation ? layers : nullptr;
    VK_CHECK(vkCreateInstance(&ci, nullptr, &instance), "vkCreateInstance");
    debugMessenger = createDebugMessenger(instance);
    return true;
}

bool VulkanCanvas::Impl::pickDevice() {
    std::uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance, &count, nullptr);
    if (count == 0) {
        std::fprintf(stderr, "[vulkan] no physical devices\n");
        return false;
    }
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(instance, &count, devices.data());

    // Prefer a discrete GPU, fall back to the first device. On Linux the first
    // is the one the desktop itself is drawn with.
    gpu = devices[0];
    for (VkPhysicalDevice d : devices) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(d, &props);
        if (g_validationAvailable) {   // while debugging only
            std::fprintf(stderr, "[vulkan] device: %s (type %d, api %u.%u.%u)\n",
                         props.deviceName, (int)props.deviceType,
                         VK_VERSION_MAJOR(props.apiVersion),
                         VK_VERSION_MINOR(props.apiVersion),
                         VK_VERSION_PATCH(props.apiVersion));
        }
        if (!detail::kFirstDeviceIsDesktops &&
            props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            gpu = d;
            break;
        }
    }
    {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(gpu, &props);
        maxTextureSide = std::max<std::uint32_t>(props.limits.maxImageDimension2D, 1);
    }

    std::uint32_t qfCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qfCount, nullptr);
    std::vector<VkQueueFamilyProperties> qf(qfCount);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qfCount, qf.data());
    queueFamily = 0;
    for (std::uint32_t i = 0; i < qfCount; ++i) {
        if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            queueFamily = i;
            break;
        }
    }

    const float prio = 1.f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = queueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;

    // Dual-source blending lets ClearType text blend each color channel with
    // its own coverage (like Direct2D). Optional: without it text is grayscale.
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(gpu, &supported);
    VkPhysicalDeviceFeatures enabled{};
    if (supported.dualSrcBlend) {
        enabled.dualSrcBlend = VK_TRUE;
        dualSource = true;
    }

    const char* devExts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = window ? 1u : 0u;
    dci.ppEnabledExtensionNames = devExts;
    dci.pEnabledFeatures = &enabled;
    VK_CHECK(vkCreateDevice(gpu, &dci, nullptr, &device), "vkCreateDevice");
    vkGetDeviceQueue(device, queueFamily, 0, &queue);
    return true;
}

// ---------------------------------------------------------------------------
// Swapchain + composition target
// ---------------------------------------------------------------------------

// FIFO, which every device has, may wait for the screen. On Wayland it would
// wait for as long as the window is hidden, so the window does the pacing there.
VkPresentModeKHR VulkanCanvas::Impl::presentMode() const {
    std::uint32_t count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surface, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surface, &count, modes.data());
    const bool mailbox = std::ranges::find(modes, VK_PRESENT_MODE_MAILBOX_KHR) != modes.end();
    return detail::kWindowPacesFrames && mailbox ? VK_PRESENT_MODE_MAILBOX_KHR
                                                 : VK_PRESENT_MODE_FIFO_KHR;
}

bool VulkanCanvas::Impl::createSurfaceSwapchain() {
    VK_CHECK(detail::createWindowSurface(instance, window, surface), "window surface");

    VkBool32 supported = VK_FALSE;
    if (vkGetPhysicalDeviceSurfaceSupportKHR(gpu, queueFamily, surface,
                                             &supported) != VK_SUCCESS ||
        !supported) {
        std::fprintf(stderr, "[vulkan] surface not supported\n");
        return false;
    }

    std::uint32_t fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &fmtCount, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &fmtCount, formats.data());
    swapFormat = formats[0].format;
    for (const auto& f : formats) {
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            swapFormat = f.format;
            break;
        }
    }

    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps);
    extent = caps.currentExtent;
    // (All ones: the swapchain decides the window's size, as on Wayland.)
    if (extent.width == 0 || extent.height == 0 || extent.width == UINT32_MAX)
        extent = detail::windowPixelSize(window);

    VkSwapchainCreateInfoKHR si{};
    si.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    si.surface = surface;
    si.minImageCount = std::max(2u, caps.minImageCount);
    si.imageFormat = swapFormat;
    si.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    si.imageExtent = extent;
    si.imageArrayLayers = 1;
    // COLOR_ATTACHMENT satisfies the image-view usage validation (the
    // promoted usage2 form) on newer drivers; TRANSFER_DST is the blit.
    si.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    si.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    si.preTransform = caps.currentTransform;
    si.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    si.presentMode = presentMode();
    si.clipped = VK_TRUE;
    si.oldSwapchain = VK_NULL_HANDLE;
    VK_CHECK(vkCreateSwapchainKHR(device, &si, nullptr, &swapchain),
             "vkCreateSwapchainKHR");

    std::uint32_t imgCount = 0;
    vkGetSwapchainImagesKHR(device, swapchain, &imgCount, nullptr);
    swapImages.resize(imgCount);
    vkGetSwapchainImagesKHR(device, swapchain, &imgCount, swapImages.data());
    swapViews.resize(imgCount);
    presentSems.resize(imgCount);
    VkSemaphoreCreateInfo sc{};
    sc.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (std::uint32_t i = 0; i < imgCount; ++i) {
        VkImageViewCreateInfo vi{};
        vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = swapImages[i];
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = swapFormat;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_CHECK(vkCreateImageView(device, &vi, nullptr, &swapViews[i]),
                 "swapchain image view");
        VK_CHECK(vkCreateSemaphore(device, &sc, nullptr, &presentSems[i]),
                 "present semaphore");
    }
    return true;
}

bool VulkanCanvas::Impl::createComposeTarget() {
    VkImageCreateInfo ii{};
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = swapFormat;
    ii.extent = {extent.width, extent.height, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
               VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VK_CHECK(vkCreateImage(device, &ii, nullptr, &composeImage),
             "compose image");

    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(device, composeImage, &req);
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex =
        findMemoryType(gpu, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(device, &ai, nullptr, &composeMem),
             "compose memory");
    VK_CHECK(vkBindImageMemory(device, composeImage, composeMem, 0),
             "compose bind");

    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = composeImage;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = swapFormat;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VK_CHECK(vkCreateImageView(device, &vi, nullptr, &composeView),
             "compose view");

    ii.samples = kSamples;
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VK_CHECK(vkCreateImage(device, &ii, nullptr, &sampleImage), "sample image");
    vkGetImageMemoryRequirements(device, sampleImage, &req);
    ai.allocationSize = req.size;
    ai.memoryTypeIndex =
        findMemoryType(gpu, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(device, &ai, nullptr, &sampleMem), "sample memory");
    VK_CHECK(vkBindImageMemory(device, sampleImage, sampleMem, 0), "sample bind");
    vi.image = sampleImage;
    VK_CHECK(vkCreateImageView(device, &vi, nullptr, &sampleView), "sample view");
    composeFresh = true;
    return true;
}

void VulkanCanvas::Impl::destroySampleImage() {
    if (sampleView) vkDestroyImageView(device, sampleView, nullptr);
    if (sampleImage) vkDestroyImage(device, sampleImage, nullptr);
    if (sampleMem) vkFreeMemory(device, sampleMem, nullptr);
    sampleView = VK_NULL_HANDLE;
    sampleImage = VK_NULL_HANDLE;
    sampleMem = VK_NULL_HANDLE;
}

bool VulkanCanvas::Impl::createRenderPasses() {
    // Called again on every resize.
    if (passClear) vkDestroyRenderPass(device, passClear, nullptr);
    if (passLoad) vkDestroyRenderPass(device, passLoad, nullptr);
    passClear = VK_NULL_HANDLE;
    passLoad = VK_NULL_HANDLE;

    VkAttachmentDescription atts[2]{};
    VkAttachmentDescription& att = atts[0];   // the samples
    att.format = swapFormat;
    att.samples = kSamples;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    atts[1] = att;   // the pixels they are resolved to
    atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
    atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;

    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference resolve{1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    sub.pResolveAttachments = &resolve;

    VkRenderPassCreateInfo rp{};
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rp.attachmentCount = 2;
    rp.pAttachments = atts;
    rp.subpassCount = 1;
    rp.pSubpasses = &sub;

    // CLEAR pass (first frame after (re)creation).
    VK_CHECK(vkCreateRenderPass(device, &rp, nullptr, &passClear), "passClear");

    // LOAD pass — preserves the previous frame (dirty-region repaints).
    att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    att.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VK_CHECK(vkCreateRenderPass(device, &rp, nullptr, &passLoad), "passLoad");

    VkFramebufferCreateInfo fb{};
    fb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fb.renderPass = passClear;
    const VkImageView views[] = {sampleView, composeView};
    fb.attachmentCount = 2;
    fb.pAttachments = views;
    fb.width = extent.width;
    fb.height = extent.height;
    fb.layers = 1;
    VK_CHECK(vkCreateFramebuffer(device, &fb, nullptr, &framebuffer),
             "framebuffer");
    return true;
}

bool VulkanCanvas::Impl::createPipeline() {
    // Shader modules from the embedded SPIR-V.
    VkShaderModuleCreateInfo sm{};
    sm.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    sm.codeSize = vkdetail::miune2dVertSpvSize;
    sm.pCode = vkdetail::miune2dVertSpv;
    VkShaderModule vert = VK_NULL_HANDLE;
    VK_CHECK(vkCreateShaderModule(device, &sm, nullptr, &vert), "vert module");
    sm.codeSize = dualSource ? vkdetail::miune2dFragDualSpvSize
                             : vkdetail::miune2dFragSpvSize;
    sm.pCode = dualSource ? vkdetail::miune2dFragDualSpv : vkdetail::miune2dFragSpv;
    VkShaderModule frag = VK_NULL_HANDLE;
    VK_CHECK(vkCreateShaderModule(device, &sm, nullptr, &frag), "frag module");

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    stages[1].pName = "main";

    const VkVertexInputBindingDescription bind = {0, sizeof(Vertex),
                                                  VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription attrs[] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, posX)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, localX)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, rectW)},
        {3, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, u)},
        {4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, r)},
        {5, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, radius)},
    };
    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &bind;
    vi.vertexAttributeDescriptionCount = 6;
    vi.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{};
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
    rs.lineWidth = 1.f;

    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = kSamples;

    VkPipelineColorBlendAttachmentState ba{};
    ba.blendEnable = VK_TRUE;
    ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;   // premultiplied alpha
    // Dual-source: the second output carries per-channel coverage (equal to
    // alpha for everything except ClearType glyphs).
    ba.dstColorBlendFactor = dualSource ? VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR
                                        : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.colorBlendOp = VK_BLEND_OP_ADD;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.dstAlphaBlendFactor = dualSource ? VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA
                                        : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.alphaBlendOp = VK_BLEND_OP_ADD;
    ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;

    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT,
                                  VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;

    const VkPushConstantRange pc = {
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
        sizeof(PushConstants) + sizeof(MeshConstants)};

    VkDescriptorSetLayoutBinding atlasBindings[2]{};
    atlasBindings[0].binding = 0;   // glyph atlas (RGBA coverage array)
    atlasBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    atlasBindings[0].descriptorCount = 1;
    atlasBindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    atlasBindings[1].binding = 1;   // image array (RGBA)
    atlasBindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    atlasBindings[1].descriptorCount = 1;
    atlasBindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dl{};
    dl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dl.bindingCount = 2;
    dl.pBindings = atlasBindings;
    VK_CHECK(vkCreateDescriptorSetLayout(device, &dl, nullptr, &setLayout),
             "set layout");

    VkPipelineLayoutCreateInfo pl{};
    pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &setLayout;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &pc;
    VK_CHECK(vkCreatePipelineLayout(device, &pl, nullptr, &pipelineLayout),
             "pipeline layout");

    VkGraphicsPipelineCreateInfo gp{};
    gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gp.stageCount = 2;
    gp.pStages = stages;
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pColorBlendState = &cb;
    gp.pDynamicState = &ds;
    gp.layout = pipelineLayout;
    gp.renderPass = passLoad;
    gp.subpass = 0;
    VK_CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gp, nullptr,
                                       &pipeline),
             "pipeline");

    // Lines (see miune2d.frag): the smallest alpha of all pieces, and then the
    // color blended by what that left.
    VkPipelineColorBlendAttachmentState shapeBlend = ba;
    sm.codeSize = vkdetail::miune2dFragSpvSize;
    sm.pCode = vkdetail::miune2dFragSpv;
    VkShaderModule plainFrag = VK_NULL_HANDLE;
    VK_CHECK(vkCreateShaderModule(device, &sm, nullptr, &plainFrag), "line frag module");
    stages[1].module = plainFrag;
    ba.srcAlphaBlendFactor = ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.srcColorBlendFactor = ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.alphaBlendOp = VK_BLEND_OP_MIN;
    ba.colorWriteMask = VK_COLOR_COMPONENT_A_BIT;
    VK_CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gp, nullptr, &maskPipeline),
             "line mask pipeline");
    ba = shapeBlend;
    ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    ba.dstColorBlendFactor = VK_BLEND_FACTOR_DST_ALPHA;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    VK_CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gp, nullptr, &revealPipeline),
             "line color pipeline");
    vkDestroyShaderModule(device, plainFrag, nullptr);
    ba = shapeBlend;
    stages[1].module = frag;

    // Meshes: the same, with bare positions as vertices.
    sm.codeSize = vkdetail::miuneMeshVertSpvSize;
    sm.pCode = vkdetail::miuneMeshVertSpv;
    VkShaderModule meshVert = VK_NULL_HANDLE;
    VK_CHECK(vkCreateShaderModule(device, &sm, nullptr, &meshVert), "mesh vert module");
    stages[0].module = meshVert;
    const VkVertexInputBindingDescription meshBind = {0, sizeof(Point),
                                                      VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription meshAttr = {0, 0, VK_FORMAT_R32G32_SFLOAT, 0};
    vi.pVertexBindingDescriptions = &meshBind;
    vi.vertexAttributeDescriptionCount = 1;
    vi.pVertexAttributeDescriptions = &meshAttr;
    VK_CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gp, nullptr,
                                       &meshPipeline),
             "mesh pipeline");

    vkDestroyShaderModule(device, meshVert, nullptr);
    vkDestroyShaderModule(device, vert, nullptr);
    vkDestroyShaderModule(device, frag, nullptr);

    // Descriptor pool + set for the atlas + the image array.
    VkDescriptorPoolSize ps[2]{};
    ps[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    ps[0].descriptorCount = 1;
    ps[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    ps[1].descriptorCount = 1;
    VkDescriptorPoolCreateInfo dp{};
    dp.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dp.maxSets = 1;
    dp.poolSizeCount = 2;
    dp.pPoolSizes = ps;
    VK_CHECK(vkCreateDescriptorPool(device, &dp, nullptr, &descriptorPool),
             "descriptor pool");
    VkDescriptorSetAllocateInfo da{};
    da.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    da.descriptorPool = descriptorPool;
    da.descriptorSetCount = 1;
    da.pSetLayouts = &setLayout;
    VK_CHECK(vkAllocateDescriptorSets(device, &da, &descriptorSet),
             "descriptor set");
    // One set for each image with a texture of its own.
    ps[0].descriptorCount = kMaxBigImages;
    ps[1].descriptorCount = kMaxBigImages;
    dp.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    dp.maxSets = kMaxBigImages;
    VK_CHECK(vkCreateDescriptorPool(device, &dp, nullptr, &bigImagePool),
             "image descriptor pool");

    VkSamplerCreateInfo sc{};
    sc.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sc.magFilter = VK_FILTER_LINEAR;
    sc.minFilter = VK_FILTER_LINEAR;
    sc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sc.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sc.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sc.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(device, &sc, nullptr, &sampler), "sampler");
    return true;
}

bool VulkanCanvas::Impl::createAtlas() {
    // All pages exist from the start: 16 x 256x256 RGBA (glyphs) + 16 x 256x256
    // RGBA (images) — growing texture arrays mid-flight is not worth it.
    auto createArray = [&](VkFormat fmt, std::uint32_t layers, VkImage& img,
                           VkDeviceMemory& mem, VkImageView& view) {
        VkImageCreateInfo ii{};
        ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = fmt;
        ii.extent = {kImagePageSize, kImagePageSize, 1};
        ii.mipLevels = 1;
        ii.arrayLayers = layers;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(device, &ii, nullptr, &img) != VK_SUCCESS) return false;
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device, img, &req);
        VkMemoryAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = req.size;
        ai.memoryTypeIndex =
            findMemoryType(gpu, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(device, &ai, nullptr, &mem) != VK_SUCCESS ||
            vkBindImageMemory(device, img, mem, 0) != VK_SUCCESS) {
            return false;
        }
        VkImageViewCreateInfo vi{};
        vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        vi.format = fmt;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
        return vkCreateImageView(device, &vi, nullptr, &view) == VK_SUCCESS;
    };

    if (!createArray(VK_FORMAT_R8G8B8A8_UNORM, kMaxGlyphPages, atlasImage, atlasMem,
                     atlasView)) {
        std::fprintf(stderr, "[vulkan] glyph atlas creation failed\n");
        return false;
    }
    if (!createArray(VK_FORMAT_R8G8B8A8_UNORM, kMaxImagePages, imageArray,
                     imageArrayMem, imageArrayView)) {
        std::fprintf(stderr, "[vulkan] image array creation failed\n");
        return false;
    }

    VkDescriptorImageInfo di[2]{};
    di[0].sampler = sampler;
    di[0].imageView = atlasView;
    di[0].imageLayout = VK_IMAGE_LAYOUT_GENERAL;   // uploaded in place
    di[1].sampler = sampler;
    di[1].imageView = imageArrayView;
    di[1].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkWriteDescriptorSet wd[2]{};
    wd[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wd[0].dstSet = descriptorSet;
    wd[0].dstBinding = 0;
    wd[0].descriptorCount = 1;
    wd[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    wd[0].pImageInfo = &di[0];
    wd[1] = wd[0];
    wd[1].dstBinding = 1;
    wd[1].pImageInfo = &di[1];
    vkUpdateDescriptorSets(device, 2, wd, 0, nullptr);
    atlasPages = kMaxGlyphPages;
    return true;
}

bool VulkanCanvas::Impl::createFrames() {
    VkCommandPoolCreateInfo cp{};
    cp.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cp.queueFamilyIndex = queueFamily;
    cp.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VK_CHECK(vkCreateCommandPool(device, &cp, nullptr, &commandPool),
             "command pool");

    for (int i = 0; i < kFramesInFlight; ++i) {
        FrameResources& fr = frames[static_cast<std::size_t>(i)];

        VkCommandBufferAllocateInfo ca{};
        ca.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ca.commandPool = commandPool;
        ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ca.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(device, &ca, &fr.cmd), "cmd buffers");

        VkFenceCreateInfo fc{};
        fc.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fc.flags = VK_FENCE_CREATE_SIGNALED_BIT;   // free at start
        VK_CHECK(vkCreateFence(device, &fc, nullptr, &fr.fence), "fence");

        VkSemaphoreCreateInfo sc{};
        sc.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        VK_CHECK(vkCreateSemaphore(device, &sc, nullptr, &fr.acquireSem),
                 "acquire semaphore");

    }

    // Staging buffer for the atlas uploads — one region PER page, because
    // the recorded copies all execute together at submit time (a single-page
    // staging buffer would leave every copy reading the last page's bytes).
    // Glyph and image pages are both 256x256 RGBA.
    const VkDeviceSize glyphPageBytes =
        static_cast<VkDeviceSize>(kGlyphPageSize) * kGlyphPageSize * kGlyphBpp;
    const VkDeviceSize imagePageBytes =
        static_cast<VkDeviceSize>(kImagePageSize) * kImagePageSize * 4;
    const VkDeviceSize stageSize =
        glyphPageBytes * kMaxGlyphPages + imagePageBytes * kMaxImagePages;
    VkBufferCreateInfo bc{};
    bc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bc.size = stageSize;
    bc.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VK_CHECK(vkCreateBuffer(device, &bc, nullptr, &stagingBuf), "staging buf");
    VkMemoryRequirements sreq{};
    vkGetBufferMemoryRequirements(device, stagingBuf, &sreq);
    VkMemoryAllocateInfo sai{};
    sai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    sai.allocationSize = sreq.size;
    sai.memoryTypeIndex = findMemoryType(
        gpu, sreq.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK_CHECK(vkAllocateMemory(device, &sai, nullptr, &stagingMem), "staging mem");
    VK_CHECK(vkBindBufferMemory(device, stagingBuf, stagingMem, 0), "staging bind");
    VK_CHECK(vkMapMemory(device, stagingMem, 0, stageSize, 0,
                         reinterpret_cast<void**>(&stagingPtr)),
             "staging map");
    return true;
}

// ---------------------------------------------------------------------------
// Frame lifecycle
// ---------------------------------------------------------------------------

void VulkanCanvas::beginFrame() {
    if (!impl_ || !impl_->initialized || impl_->failed) return;
    FrameResources& fr = impl_->frames[static_cast<std::size_t>(impl_->frameIndex)];
    // Recycle this frame's resources (its previous submit is done). The
    // fence is NOT reset here: frames that end up submitting nothing leave
    // it signaled so the next frame's wait returns immediately.
    if (vkWaitForFences(impl_->device, 1, &fr.fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS) {
        impl_->failed = true;
        return;
    }
    impl_->vertices.clear();
    impl_->batches.clear();
    impl_->clipStack.clear();
    impl_->emptyClipLevels = 0;
    impl_->freeUnusedMeshes();
    impl_->freeUnusedBigImages();
    if (impl_->imageArrayFull) {
        impl_->imageArrayFull = false;
        impl_->imageSlots.clear();
        impl_->imageCursorX.fill(0);
        impl_->imageCursorY.fill(0);
    }
    impl_->currentClip = RectF{0, 0, impl_->extent.width / impl_->dpiScale,
                               impl_->extent.height / impl_->dpiScale};
    resetTransform();
    impl_->frameActive = true;
}

void VulkanCanvas::endFrame() {
    if (!impl_ || !impl_->initialized || !impl_->frameActive) return;
    impl_->frameActive = false;
    const int next = impl_->recordAndSubmit();
    if (next != impl_->frameIndex) ++impl_->submits;
    impl_->frameIndex = next;
}

// Copies the composition target to a swapchain image and readies that for
// presenting.
void VulkanCanvas::Impl::recordPresentBlit(VkCommandBuffer cmd, VkImage target) const {
    {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.image = target;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    }

    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[0] = {0, 0, 0};
    blit.srcOffsets[1] = {static_cast<int32_t>(extent.width),
                          static_cast<int32_t>(extent.height), 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[0] = {0, 0, 0};
    blit.dstOffsets[1] = {static_cast<int32_t>(extent.width),
                          static_cast<int32_t>(extent.height), 1};
    vkCmdBlitImage(cmd, composeImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                   &blit, VK_FILTER_NEAREST);

    {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = 0;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        b.image = target;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr,
                             0, nullptr, 1, &b);
    }
}

// Records the accumulated batches and renders the composition target. For a
// window it also blits it to the swapchain image and presents. Returns the
// next frame index.
int VulkanCanvas::Impl::recordAndSubmit() {
    FrameResources& fr = frames[static_cast<std::size_t>(frameIndex)];
    if (batches.empty()) {
        // Nothing drawn — still present nothing new (keep the window stable).
        return frameIndex;
    }
    if (!sendVertices(fr)) return frameIndex;

    std::uint32_t imgIndex = 0;
    if (swapchain) {
        const VkResult acq = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX,
                                                   fr.acquireSem, VK_NULL_HANDLE, &imgIndex);
        if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) {
            if (acq == VK_ERROR_OUT_OF_DATE_KHR) return frameIndex;
            failed = true;
            return frameIndex;
        }
    }

    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(fr.cmd, &bi) != VK_SUCCESS) return frameIndex;

    // Compose image: TRANSFER_SRC -> COLOR_ATTACHMENT (render target).
    {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b.oldLayout = composeFresh ? VK_IMAGE_LAYOUT_UNDEFINED
                                   : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = composeImage;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(fr.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0,
                             nullptr, 0, nullptr, 1, &b);
    }

    // The samples: wait for the previous frame's drawing.
    {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b.dstAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b.oldLayout = composeFresh ? VK_IMAGE_LAYOUT_UNDEFINED
                                   : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = sampleImage;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(fr.cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0,
                             nullptr, 0, nullptr, 1, &b);
    }

    // New meshes.
    if (!uploads.empty()) {
        for (const Upload& u : uploads) {
            const VkBufferCopy region{0, u.offset, u.size};
            vkCmdCopyBuffer(fr.cmd, u.staging, u.dst, 1, &region);
        }
        VkMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
        vkCmdPipelineBarrier(fr.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 1, &b, 0, nullptr, 0,
                             nullptr);
    }

    // Images with textures of their own: whole, then ready for the shader.
    for (auto& [id, b] : bigImages) {
        if (b.uploaded || !b.upload.staging) continue;
        VkImageMemoryBarrier ib{};
        ib.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        ib.srcAccessMask = 0;
        ib.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        ib.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ib.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        ib.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        ib.image = b.image;
        ib.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(fr.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &ib);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {b.w, b.h, 1};
        vkCmdCopyBufferToImage(fr.cmd, b.upload.staging, b.image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier(fr.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr,
                             1, &ib);
    }

    // Upload new glyph atlas + image pages (inline, before the render pass).
    const bool anyUpload =
        (atlasNeedsUpload && atlasUsedPages > 0) ||
        (imagesNeedsUpload && imagePagesUsed > 0);
    // The validator checks descriptor layouts for ANY draw using this
    // pipeline, so the arrays must be GENERAL from the very first submit —
    // not just the first one that uploads.
    if (!atlasReady) {
        VkImageMemoryBarrier bars[2]{};
        bars[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        bars[0].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        bars[0].newLayout = VK_IMAGE_LAYOUT_GENERAL;
        bars[0].image = atlasImage;
        bars[0].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0,
                                    static_cast<std::uint32_t>(kMaxGlyphPages)};
        bars[1] = bars[0];
        bars[1].image = imageArray;
        bars[1].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0,
                                    static_cast<std::uint32_t>(kMaxImagePages)};
        vkCmdPipelineBarrier(fr.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                             nullptr, 2, bars);
        atlasReady = true;
    }
    auto uploadBarrier = [&](VkPipelineStageFlags from, VkAccessFlags written,
                             VkPipelineStageFlags to, VkAccessFlags access) {
        VkMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        b.srcAccessMask = written;
        b.dstAccessMask = access;
        vkCmdPipelineBarrier(fr.cmd, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
    };
    if (anyUpload && stagingPtr) {
        // After the previous frame's copies and drawing, before this one's.
        uploadBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                      VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      VK_ACCESS_TRANSFER_WRITE_BIT);
        VkDeviceSize glyphBytes =
            static_cast<VkDeviceSize>(kGlyphPageSize) * kGlyphPageSize * kGlyphBpp;
        VkDeviceSize imageBytes =
            static_cast<VkDeviceSize>(kImagePageSize) * kImagePageSize * 4;
        if (atlasNeedsUpload) {
            for (int p = 0; p < atlasUsedPages; ++p) {
                const auto& data = atlasPagesData[static_cast<std::size_t>(p)];
                if (data.empty()) continue;
                std::memcpy(stagingPtr + static_cast<std::size_t>(p) * glyphBytes,
                            data.data(), data.size());
                VkBufferImageCopy region{};
                region.bufferOffset = static_cast<std::size_t>(p) * glyphBytes;
                region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0,
                                           static_cast<std::uint32_t>(p), 1};
                region.imageExtent = {kGlyphPageSize, kGlyphPageSize, 1};
                vkCmdCopyBufferToImage(fr.cmd, stagingBuf, atlasImage,
                                       VK_IMAGE_LAYOUT_GENERAL, 1, &region);
            }
            atlasNeedsUpload = false;
        }
        if (imagesNeedsUpload) {
            const VkDeviceSize glyphRegion = glyphBytes * kMaxGlyphPages;
            for (int p = 0; p < imagePagesUsed; ++p) {
                const auto& data = imagePagesData[static_cast<std::size_t>(p)];
                if (data.empty()) continue;
                std::memcpy(stagingPtr + glyphRegion +
                                static_cast<std::size_t>(p) * imageBytes,
                            data.data(), data.size());
                VkBufferImageCopy region{};
                region.bufferOffset =
                    glyphRegion + static_cast<std::size_t>(p) * imageBytes;
                region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0,
                                           static_cast<std::uint32_t>(p), 1};
                region.imageExtent = {kImagePageSize, kImagePageSize, 1};
                vkCmdCopyBufferToImage(fr.cmd, stagingBuf, imageArray,
                                       VK_IMAGE_LAYOUT_GENERAL, 1, &region);
            }
            imagesNeedsUpload = false;
        }
        uploadBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    }

    VkRenderPassBeginInfo rb{};
    rb.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rb.renderPass = composeFresh ? passClear : passLoad;
    rb.framebuffer = framebuffer;
    rb.renderArea = {{0, 0}, extent};
    VkClearValue clear{};
    clear.color = {{0.f, 0.f, 0.f, 1.f}};
    rb.clearValueCount = 1;
    rb.pClearValues = &clear;
    vkCmdBeginRenderPass(fr.cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport vp{};
    vp.width = static_cast<float>(extent.width);
    vp.height = static_cast<float>(extent.height);
    vp.minDepth = 0.f;
    vp.maxDepth = 1.f;
    vkCmdSetViewport(fr.cmd, 0, 1, &vp);

    PushConstants pc{};
    pc.scale[0] = pc.scale[1] = dpiScale;
    pc.fbSize[0] = static_cast<float>(extent.width);
    pc.fbSize[1] = static_cast<float>(extent.height);
    const detail::TextRenderParams& tp = textEngine.params();
    gammaRatios(tp.gamma, pc.gammaRatios);
    pc.contrast[0] = tp.grayscaleContrast;
    pc.contrast[1] = tp.clearTypeContrast;
    vkCmdPushConstants(fr.cmd, pipelineLayout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(pc), &pc);
    vkCmdBindDescriptorSets(fr.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            pipelineLayout, 0, 1, &descriptorSet, 0, nullptr);
    const VkDeviceSize zero = 0;
    VkPipeline bound = VK_NULL_HANDLE;
    VkDescriptorSet boundSet = descriptorSet;
    for (const Batch& b : batches) {
        if (b.vertexCount == 0) continue;
        if (const VkDescriptorSet set = b.set ? b.set : descriptorSet; set != boundSet) {
            vkCmdBindDescriptorSets(fr.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    pipelineLayout, 0, 1, &set, 0, nullptr);
            boundSet = set;
        }
        const VkPipeline needed = b.pipeline ? b.pipeline : pipeline;
        if (bound != needed) {
            vkCmdBindPipeline(fr.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, needed);
            if (!b.meshBuf) vkCmdBindVertexBuffers(fr.cmd, 0, 1, &fr.vertexBuf, &zero);
            bound = needed;
        }
        vkCmdSetScissor(fr.cmd, 0, 1, &b.scissor);
        if (!b.meshBuf) {
            vkCmdDraw(fr.cmd, b.vertexCount, 1, b.firstVertex, 0);
            continue;
        }
        vkCmdBindVertexBuffers(fr.cmd, 0, 1, &b.meshBuf, &b.meshVertices);
        vkCmdBindIndexBuffer(fr.cmd, b.meshBuf, b.meshIndices, VK_INDEX_TYPE_UINT32);
        vkCmdPushConstants(fr.cmd, pipelineLayout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           sizeof(PushConstants), sizeof(MeshConstants), &b.mesh);
        vkCmdDrawIndexed(fr.cmd, b.vertexCount, 1, 0, 0, 0);
    }
    vkCmdEndRenderPass(fr.cmd);

    // Compose -> TRANSFER_SRC, for the blit and for readPixels.
    {
        VkImageMemoryBarrier b1{};
        b1.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b1.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b1.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b1.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b1.image = composeImage;
        b1.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(fr.cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                             nullptr, 1, &b1);
    }
    if (swapchain) recordPresentBlit(fr.cmd, swapImages[imgIndex]);

    if (vkEndCommandBuffer(fr.cmd) != VK_SUCCESS) return frameIndex;

    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = swapchain ? 1u : 0u;
    si.pWaitSemaphores = &fr.acquireSem;
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &fr.cmd;
    if (swapchain) {
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &presentSems[imgIndex];
    }
    vkResetFences(device, 1, &fr.fence);   // reset only when we actually submit
    if (vkQueueSubmit(queue, 1, &si, fr.fence) != VK_SUCCESS) {
        failed = true;
        return frameIndex;
    }
    for (Upload& u : uploads) {
        u.submit = submits;
        oldUploads.push_back(u);
    }
    uploads.clear();
    for (auto& [id, b] : bigImages) {
        if (b.uploaded || !b.upload.staging) continue;
        b.upload.submit = submits;
        oldUploads.push_back(b.upload);
        b.upload = {};
        b.uploaded = true;
    }

    if (swapchain) {
        VkPresentInfoKHR pi{};
        pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &presentSems[imgIndex];
        pi.swapchainCount = 1;
        pi.pSwapchains = &swapchain;
        pi.pImageIndices = &imgIndex;
        const VkResult pr = vkQueuePresentKHR(queue, &pi);
        if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR) return frameIndex;
        if (pr != VK_SUCCESS) {
            failed = true;
            return frameIndex;
        }
    }

    composeFresh = false;
    return (frameIndex + 1) % kFramesInFlight;
}

// ---------------------------------------------------------------------------
// Drawing primitives
// ---------------------------------------------------------------------------

// Every pixel the rect touches. Rounding errors of a transform do not count
// as touching the next one.
VkRect2D VulkanCanvas::Impl::scissorFor(const RectF& r) const {
    constexpr float kSlack = 0.01f;
    const float w = static_cast<float>(extent.width), h = static_cast<float>(extent.height);
    auto low = [&](float v, float limit) {
        return static_cast<int>(std::clamp(std::floor(v * dpiScale + kSlack), 0.f, limit));
    };
    auto high = [&](float v, float limit) {
        return static_cast<int>(std::clamp(std::ceil(v * dpiScale - kSlack), 0.f, limit));
    };
    const int x0 = low(r.x, w), y0 = low(r.y, h);
    const int x1 = high(r.right(), w), y1 = high(r.bottom(), h);
    return {{x0, y0},
            {static_cast<std::uint32_t>(std::max(0, x1 - x0)),
             static_cast<std::uint32_t>(std::max(0, y1 - y0))}};
}

void VulkanCanvas::Impl::addQuad(const Quad& q, Color c) {
    if (!frameActive || emptyClipLevels > 0) return;
    const Affine2D& m = q.toCanvas;
    const float det = std::abs(m.determinant());
    if (!(det > 0.f) || !std::isfinite(det)) return;   // flattened: nothing to see
    // Shapes are antialiased by the shader, at the center of each pixel. The
    // quad reaches a pixel further on each side: that way it covers all of every
    // pixel with a part of the soft edge, and multisampling takes nothing away.
    const bool textured = (q.flags & kShapeFlagTextured) != 0;
    float padX = 0.f, padY = 0.f;
    if (!textured) {
        const float pixel = 1.f / dpiScale / det;
        padX = pixel * std::sqrt(m.c * m.c + m.d * m.d);
        padY = pixel * std::sqrt(m.a * m.a + m.b * m.b);
    }
    const float cr = c.r / 255.f, cg = c.g / 255.f, cb = c.b / 255.f,
                ca = c.a / 255.f;
    const float fl = static_cast<float>(q.flags);
    auto corner = [&](bool right, bool bottom) {
        const float lx = right ? q.rect.w + padX : -padX;
        const float ly = bottom ? q.rect.h + padY : -padY;
        const Point p = m.apply({q.rect.x + lx, q.rect.y + ly});
        return Vertex{p.x, p.y, lx, ly,
                      textured ? q.u0 : q.rect.w, textured ? q.v0 : q.rect.h,
                      right ? q.u1 : q.u0, bottom ? q.v1 : q.v0,
                      cr, cg, cb, ca,
                      textured ? q.u1 : q.radius, textured ? q.v1 : q.stroke,
                      fl, q.page};
    };
    const Vertex tl = corner(false, false), tr = corner(true, false);
    const Vertex bl = corner(false, true), br = corner(true, true);
    const Vertex quad[6] = {tl, tr, br, tl, br, bl};
    std::memcpy(addVertices(6), quad, sizeof(quad));
}

// Room for `count` more vertices in the current batch, until the next call.
Vertex* VulkanCanvas::Impl::addVertices(std::size_t count) {
    const std::size_t first = vertices.size();
    if (batches.empty())
        batches.push_back({static_cast<std::uint32_t>(first), 0, scissorFor(currentClip)});
    vertices.resize(first + count);
    batches.back().vertexCount += static_cast<std::uint32_t>(count);
    return vertices.data() + first;
}

// Copies the frame's vertices to its buffer, or to a larger one. The GPU is
// done with the old one: beginFrame has waited for it.
bool VulkanCanvas::Impl::sendVertices(FrameResources& fr) {
    const VkDeviceSize size = vertices.size() * sizeof(Vertex);
    if (size > fr.vertexSize || !fr.vertexBuf) {
        if (fr.vertexBuf) vkDestroyBuffer(device, fr.vertexBuf, nullptr);
        if (fr.vertexMem) vkFreeMemory(device, fr.vertexMem, nullptr);
        fr.vertexSize = 0;
        const VkDeviceSize larger = std::max(kVertexBufferSize, size + size / 2);
        if (!createBuffer(larger, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                          fr.vertexBuf, fr.vertexMem))
            return false;
        VK_CHECK(vkMapMemory(device, fr.vertexMem, 0, larger, 0, &fr.vertexPtr), "vertex map");
        fr.vertexSize = larger;
    }
    std::memcpy(fr.vertexPtr, vertices.data(), static_cast<std::size_t>(size));
    return true;
}

void VulkanCanvas::Impl::newBatch() {
    if (!frameActive || batches.empty()) return;
    batches.push_back({static_cast<std::uint32_t>(vertices.size()), 0, scissorFor(currentClip)});
}

void VulkanCanvas::fillRect(const RectF& r, Color c) { fillRoundedRect(r, 0.f, c); }

void VulkanCanvas::fillRoundedRect(const RectF& r, float radius, Color c) {
    if (!impl_ || r.empty()) return;
    Quad q;
    q.rect = r;
    q.toCanvas = transform();
    q.radius = std::min({radius, r.w * 0.5f, r.h * 0.5f});
    impl_->addQuad(q, c);
}

void VulkanCanvas::strokeRoundedRect(const RectF& r, float radius, float strokeWidth,
                                     Color c) {
    if (!impl_ || strokeWidth <= 0.f) return;
    // The stroke is CENTERED on the edge (like D2D): expand the rect by half
    // the width and offset the radius outward so the ring hugs the bounds.
    const float half = strokeWidth * 0.5f;
    Quad q;
    q.rect = RectF{r.x - half, r.y - half, r.w + strokeWidth, r.h + strokeWidth};
    q.toCanvas = transform();
    q.radius = std::min({radius + half, q.rect.w * 0.5f, q.rect.h * 0.5f});
    q.stroke = strokeWidth;
    q.flags = kShapeFlagStroke;
    impl_->addQuad(q, c);
}

void VulkanCanvas::drawImage(const Bitmap& img, const RectF& dest,
                             float rotationDegrees, float pivotX, float pivotY) {
    if (!impl_ || !impl_->frameActive || img.empty()) return;
    if (img.width() > kImagePageSize - 2 || img.height() > kImagePageSize - 2) {
        // Too large for a page: drawn with its own texture, in a batch of its
        // own.
        BigImage* big = impl_->bigImage(img);
        if (!big || impl_->emptyClipLevels > 0) return;
        Quad q;
        q.rect = dest;
        q.toCanvas = transform();
        if (rotationDegrees != 0.f) {
            q.toCanvas = q.toCanvas *
                         Affine2D::rotate(rotationDegrees, {dest.x + dest.w * pivotX,
                                                            dest.y + dest.h * pivotY});
        }
        q.flags = kShapeFlagTextured;
        q.page = kImagePageBase;
        Batch b{static_cast<std::uint32_t>(impl_->vertices.size()), 0,
                impl_->scissorFor(impl_->currentClip)};
        b.set = big->set;
        impl_->batches.push_back(b);
        impl_->addQuad(q, Color{255, 255, 255, 255});
        impl_->batches.push_back({static_cast<std::uint32_t>(impl_->vertices.size()), 0,
                                  impl_->scissorFor(impl_->currentClip)});
        return;
    }
    const Impl::ImageSlot* slot = impl_->imageSlot(img);
    if (!slot) return;
    Quad q;
    q.rect = dest;
    q.toCanvas = transform();
    if (rotationDegrees != 0.f) {
        q.toCanvas = q.toCanvas *
                     Affine2D::rotate(rotationDegrees, {dest.x + dest.w * pivotX,
                                                        dest.y + dest.h * pivotY});
    }
    q.flags = kShapeFlagTextured;
    q.u0 = slot->u0;
    q.v0 = slot->v0;
    q.u1 = slot->u1;
    q.v1 = slot->v1;
    q.page = kImagePageBase + static_cast<float>(slot->page);
    impl_->addQuad(q, Color{255, 255, 255, 255});
}

void VulkanCanvas::stroke(const std::vector<Point>& pts, bool ring, Color c,
                          const StrokeStyle& style) {
    if (!impl_ || !impl_->frameActive || impl_->emptyClipLevels > 0 || c.a == 0) return;
    const Affine2D& m = transform();
    const float det = std::abs(m.determinant());
    const float half = style.width * 0.5f;
    if (!(half > 0.f) || !std::isfinite(half) || !(det > 0.f) || !std::isfinite(det)) return;

    // The size of a pixel along the axes of `q`, in the units of the points.
    const float pixelArea = 1.f / impl_->dpiScale / det;
    const auto pixelX = [&](const Affine2D& q) { return pixelArea * std::hypot(q.c, q.d); };
    const auto pixelY = [&](const Affine2D& q) { return pixelArea * std::hypot(q.a, q.b); };
    const auto along = [&](Point at, Point u) {   // x goes along u
        return m * Affine2D{u.x, u.y, -u.y, u.x, at.x, at.y};
    };
    // All that can be seen, with room for corners, ends and soft edges.
    RectF seen = m.inverse().bounds(impl_->currentClip);
    const float roomX = half * kMiterLimit + 2.f * pixelX(m);
    const float roomY = half * kMiterLimit + 2.f * pixelY(m);
    seen = {seen.x - roomX, seen.y - roomY, seen.w + 2.f * roomX, seen.h + 2.f * roomY};
    const float pixel = 1.f / (impl_->dpiScale * m.scaleFactor());

    // A straight line, or dashes apart from each other: plain quads.
    bool apart = pts.size() == 2 && !ring;
    if (style.cap != StrokeCap::Butt)
        for (std::size_t i = 1; i < 2 * style.dash.size(); i += 2)
            apart = apart && style.dash[i % style.dash.size()] > style.width + 2.f * pixel;
    if (apart) {
        detail::strokeRuns(pts, false, style, pixel, seen, [&](const std::vector<Point>& run, bool) {
            const Point a = run.front(), b = run.back();
            const float length = std::hypot(b.x - a.x, b.y - a.y);
            const float end = style.cap == StrokeCap::Butt ? 0.f : half;
            if (!(length + end > 0.f)) return;
            Quad q;
            q.rect = RectF{-end, -half, length + 2.f * end, style.width};
            q.radius = style.cap == StrokeCap::Round ? half : 0.f;
            q.toCanvas = along(a, length > 0.f
                                      ? Point{(b.x - a.x) / length, (b.y - a.y) / length}
                                      : Point{1.f, 0.f});
            impl_->addQuad(q, c);
        });
        return;
    }

    // The pieces: each is a part of a rect, cut off where the next one takes
    // over, and with soft edges elsewhere. `away` is an edge out of sight.
    auto& out = impl_->vertices;
    const std::size_t first = out.size();
    const float alpha = c.a / 255.f;
    float minX = INFINITY, minY = INFINITY, maxX = -INFINITY, maxY = -INFINITY;
    const auto fan = [&](const Affine2D& q, const RectF& rect, float radius,
                         std::initializer_list<Point> corners) {
        Vertex v[8];
        std::size_t n = 0;
        for (const Point& p : corners) {
            const Point to = q.apply(p);
            minX = std::min(minX, to.x), maxX = std::max(maxX, to.x);
            minY = std::min(minY, to.y), maxY = std::max(maxY, to.y);
            v[n++] = {to.x, to.y, p.x - rect.x, p.y - rect.y, rect.w, rect.h, 0.f, 0.f, 0.f, 0.f,
                      0.f, alpha, radius, 0.f, static_cast<float>(kShapeFlagMask), 0.f};
        }
        const std::size_t at = out.size();
        out.resize(at + 3 * (n - 2));
        Vertex* to = out.data() + at;
        for (std::size_t i = 2; i < n; ++i) {
            *to++ = v[0];
            *to++ = v[i - 1];
            *to++ = v[i];
        }
    };
    const auto circle = [&](Point at) {
        const float x = half + pixelX(m), y = half + pixelY(m);
        fan(m, {at.x - half, at.y - half, style.width, style.width}, half,
            {{at.x - x, at.y - y}, {at.x + x, at.y - y}, {at.x + x, at.y + y}, {at.x - x, at.y + y}});
    };
    const auto awayFrom = [&](const Affine2D& q) {
        return 8.f * (half + pixelX(q) + pixelY(q));
    };
    // The outside of the corner between a line that comes along u and one that
    // goes on along w.
    const auto corner = [&](Point at, Point u, Point w) {
        const float cross = u.x * w.y - u.y * w.x, dot = u.x * w.x + u.y * w.y;
        if (dot > 0.f && std::abs(cross) * half < 0.02f * pixel) return;   // straight on
        const float side = cross > 0.f ? -1.f : 1.f;
        const float cosHalf = std::sqrt(std::max(0.f, (1.f + dot) * 0.5f));
        const bool flat = dot > 0.f && half * (1.f / cosHalf - 1.f) < 0.1f * pixel;
        if (flat || (style.join == StrokeJoin::Miter && cosHalf * kMiterLimit >= 1.f)) {
            // Both lines go on until they meet.
            const float slope = std::abs(cross) / (1.f + dot);
            const Affine2D q1 = along(at, u), q2 = along(at, w);
            const float y1 = half + pixelY(q1), y2 = half + pixelY(q2);
            const float away1 = awayFrom(q1), away2 = awayFrom(q2);
            fan(q1, {-away1, -half, 2.f * away1, style.width}, 0.f,
                {{0.f, 0.f}, {0.f, side * y1}, {slope * y1, side * y1}});
            fan(q2, {-away2, -half, 2.f * away2, style.width}, 0.f,
                {{0.f, 0.f}, {0.f, side * y2}, {-slope * y2, side * y2}});
        } else if (style.join == StrokeJoin::Round) {
            circle(at);
        } else if (cosHalf > 1e-3f) {
            // The triangle between the outer edges of both.
            const Point n1{-u.y * side, u.x * side}, n2{-w.y * side, w.x * side};
            const Point up{(n1.x + n2.x) / (2.f * cosHalf), (n1.y + n2.y) / (2.f * cosHalf)};
            const Affine2D q = along(at, {up.y, -up.x});   // y goes along `up`
            const float x1 = half * (n1.x * up.y - n1.y * up.x);
            const float x2 = half * (n2.x * up.y - n2.y * up.x);
            const float y = half * cosHalf, soft = y + pixelY(q), away = awayFrom(q);
            fan(q, {-away, -y, 2.f * away, 2.f * y}, 0.f,
                {{0.f, 0.f}, {x1, y}, {x1, soft}, {x2, soft}, {x2, y}});
        }
    };
    detail::strokeRuns(pts, ring, style, pixel, seen, [&](const std::vector<Point>& run, bool closed) {
        const std::size_t n = run.size(), segments = closed ? n : n - 1;
        const float end = style.cap == StrokeCap::Square ? half : 0.f;
        if (n == 1 && style.cap == StrokeCap::Square) {
            const float x = half + pixelX(m), y = half + pixelY(m);
            const Point p = run[0];
            fan(m, {p.x - half, p.y - half, style.width, style.width}, 0.f,
                {{p.x - x, p.y - y}, {p.x + x, p.y - y}, {p.x + x, p.y + y}, {p.x - x, p.y + y}});
        }
        if (style.cap == StrokeCap::Round && !closed) {
            circle(run.front());
            if (n > 1) circle(run.back());
        }
        const auto direction = [&](std::size_t i) {
            const Point a = run[i], b = run[(i + 1) % n];
            const float length = std::hypot(b.x - a.x, b.y - a.y);
            return Point{(b.x - a.x) / length, (b.y - a.y) / length};
        };
        if (n < 2) return;
        Point before = direction(closed ? segments - 1 : 0);
        for (std::size_t i = 0; i < segments; ++i) {
            const Point a = run[i], b = run[(i + 1) % n], u = direction(i);
            if ((i > 0 || closed) && seen.contains(a)) corner(a, before, u);
            before = u;
            double from = 0.0, to = 0.0;
            const double length = std::hypot(static_cast<double>(b.x) - a.x,
                                             static_cast<double>(b.y) - a.y);
            if (!detail::clipSegment(a, b, length, seen, from, to)) continue;
            const bool starts = !closed && i == 0 && style.cap != StrokeCap::Round;
            const bool ends = !closed && i + 1 == segments && style.cap != StrokeCap::Round;
            const Affine2D q = along(a, u);
            const float y = half + pixelY(q), x = pixelX(q), away = awayFrom(q);
            const float x0 = static_cast<float>(from), x1 = static_cast<float>(to);
            const float left = starts && from <= 0.0 ? -end - x : x0;
            const float right = ends && to >= length ? x1 + end + x : x1;
            const float rectLeft = starts && from <= 0.0 ? -end : x0 - away;
            const float rectRight = ends && to >= length ? x1 + end : x1 + away;
            fan(q, {rectLeft, -half, rectRight - rectLeft, style.width}, 0.f,
                {{left, -y}, {right, -y}, {right, y}, {left, y}});
        }
    });
    const std::size_t last = out.size();
    if (last == first) return;

    Vertex cover{};
    cover.r = c.r / 255.f;
    cover.g = c.g / 255.f;
    cover.b = c.b / 255.f;
    cover.a = 1.f;
    cover.flags = static_cast<float>(kShapeFlagSolid);
    for (const Point p : {Point{minX, minY}, Point{maxX, minY}, Point{maxX, maxY},
                          Point{minX, minY}, Point{maxX, maxY}, Point{minX, maxY}}) {
        cover.posX = p.x;
        cover.posY = p.y;
        out.push_back(cover);
    }
    const VkRect2D scissor = impl_->scissorFor(impl_->currentClip);
    const auto draw = [&](std::size_t from, std::size_t to, VkPipeline how) {
        impl_->batches.push_back({static_cast<std::uint32_t>(from),
                                  static_cast<std::uint32_t>(to - from), scissor, how});
    };
    draw(first, last, impl_->maskPipeline);
    draw(last, last + 6, impl_->revealPipeline);
    impl_->newBatch();
}

void VulkanCanvas::drawPoints(const std::vector<Point>& pts, Color c,
                              float radius) {
    if (!impl_) return;
    Quad q;
    q.toCanvas = transform();
    q.radius = radius;
    for (const Point& p : pts) {
        q.rect = RectF{p.x - radius, p.y - radius, radius * 2.f, radius * 2.f};
        impl_->addQuad(q, c);
    }
}

void VulkanCanvas::fillPolygon(const std::vector<Point>& pts, Color c) {
    if (!impl_ || !impl_->frameActive || impl_->emptyClipLevels > 0) return;
    const Mesh mesh = Mesh::polygon(pts);
    if (mesh.indices().size() > kMaxStreamedIndices) return drawMesh(mesh, c);
    // A small one goes with the other shapes: cheaper than a draw call.
    const Affine2D& m = transform();
    if (mesh.empty() || m.bounds(mesh.bounds()).intersected(impl_->currentClip).empty()) return;
    Vertex* v = impl_->addVertices(mesh.indices().size());
    Vertex corner{};
    corner.r = c.r / 255.f;
    corner.g = c.g / 255.f;
    corner.b = c.b / 255.f;
    corner.a = c.a / 255.f;
    corner.flags = static_cast<float>(kShapeFlagSolid);
    for (const std::uint32_t i : mesh.indices()) {
        const Point p = m.apply(mesh.vertices()[i]);
        corner.posX = p.x;
        corner.posY = p.y;
        *v++ = corner;
    }
}

void VulkanCanvas::drawMesh(const Mesh& mesh, Color c) {
    if (!impl_ || !impl_->frameActive || impl_->emptyClipLevels > 0 || mesh.empty()) return;
    const Affine2D& m = transform();
    if (m.bounds(mesh.bounds()).intersected(impl_->currentClip).empty()) return;
    const GpuMesh* g = impl_->gpuMesh(mesh);
    if (!g) return;
    Batch b;
    b.vertexCount = g->indexCount;
    b.scissor = impl_->scissorFor(impl_->currentClip);
    b.pipeline = impl_->meshPipeline;
    b.meshBuf = g->block->buf;
    b.meshVertices = g->vertices;
    b.meshIndices = g->indices;
    b.mesh = {{m.a, m.b, m.c, m.d}, {m.tx, m.ty}, {},
              {c.r / 255.f, c.g / 255.f, c.b / 255.f, c.a / 255.f}};
    impl_->batches.push_back(b);
    impl_->newBatch();
}

bool VulkanCanvas::Impl::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                      VkMemoryPropertyFlags props, VkBuffer& buf,
                                      VkDeviceMemory& mem) {
    VkBufferCreateInfo bc{};
    bc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bc.size = size;
    bc.usage = usage;
    buf = VK_NULL_HANDLE;
    mem = VK_NULL_HANDLE;
    if (vkCreateBuffer(device, &bc, nullptr, &buf) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(device, buf, &req);
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(gpu, req.memoryTypeBits, props);
    if (vkAllocateMemory(device, &ai, nullptr, &mem) == VK_SUCCESS &&
        vkBindBufferMemory(device, buf, mem, 0) == VK_SUCCESS)
        return true;
    if (mem) vkFreeMemory(device, mem, nullptr);
    vkDestroyBuffer(device, buf, nullptr);
    std::fprintf(stderr, "[vulkan] no memory for a buffer of %llu bytes\n",
                 static_cast<unsigned long long>(size));
    return false;
}

// A block with room for `size` more bytes.
MeshBlock* VulkanCanvas::Impl::meshBlock(VkDeviceSize size) {
    for (const auto& b : meshBlocks)
        if (b->size - b->used >= size) return b.get();
    auto block = std::make_unique<MeshBlock>();
    block->size = std::max(size, kMeshBlockSize);
    if (!createBuffer(block->size,
                      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                          VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, block->buf, block->mem))
        return nullptr;
    meshBlocks.push_back(std::move(block));
    return meshBlocks.back().get();
}

// The GPU's copy of a mesh, sent there when it is drawn for the first time.
GpuMesh* VulkanCanvas::Impl::gpuMesh(const Mesh& mesh) {
    if (auto it = meshes.find(mesh.id()); it != meshes.end()) {
        it->second.lastUsed = submits;
        return &it->second;
    }
    const VkDeviceSize vertexBytes = mesh.vertices().size() * sizeof(Point);
    const VkDeviceSize indexBytes = mesh.indices().size() * sizeof(std::uint32_t);
    Upload u;
    u.size = vertexBytes + indexBytes;
    if (!createBuffer(u.size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      u.staging, u.mem))
        return nullptr;
    void* to = nullptr;
    MeshBlock* block = nullptr;
    if (vkMapMemory(device, u.mem, 0, u.size, 0, &to) != VK_SUCCESS ||
        !(block = meshBlock(u.size))) {
        freeUpload(u);
        return nullptr;
    }
    std::memcpy(to, mesh.vertices().data(), vertexBytes);
    std::memcpy(static_cast<std::uint8_t*>(to) + vertexBytes, mesh.indices().data(), indexBytes);
    vkUnmapMemory(device, u.mem);
    u.dst = block->buf;
    u.offset = block->used;
    uploads.push_back(u);

    GpuMesh g;
    g.lifetime = mesh.lifetime();
    g.block = block;
    g.vertices = block->used;
    g.indices = block->used + vertexBytes;
    g.indexCount = static_cast<std::uint32_t>(mesh.indices().size());
    g.lastUsed = submits;
    block->used += u.size;
    ++block->live;
    return &meshes.emplace(mesh.id(), std::move(g)).first->second;
}

void VulkanCanvas::Impl::freeUpload(const Upload& u) {
    vkDestroyBuffer(device, u.staging, nullptr);
    vkFreeMemory(device, u.mem, nullptr);
}

// Frees what neither the app nor a frame on the GPU uses any more.
void VulkanCanvas::Impl::freeUnusedMeshes() {
    std::erase_if(oldUploads, [this](const Upload& u) {
        if (u.submit + kFramesInFlight > submits) return false;
        freeUpload(u);
        return true;
    });
    std::erase_if(meshes, [this](const auto& e) {
        const GpuMesh& g = e.second;
        if (!g.lifetime.expired() || g.lastUsed + kFramesInFlight > submits) return false;
        --g.block->live;
        return true;
    });
    bool spare = false;   // one empty block is kept for the next mesh
    std::erase_if(meshBlocks, [&](const auto& b) {
        if (b->live > 0) return false;
        b->used = 0;
        if (!spare && b->size == kMeshBlockSize) {
            spare = true;
            return false;
        }
        vkDestroyBuffer(device, b->buf, nullptr);
        vkFreeMemory(device, b->mem, nullptr);
        return true;
    });
}

void VulkanCanvas::pushClip(const RectF& r) {
    if (!impl_ || !impl_->frameActive) return;
    if (impl_->emptyClipLevels > 0) {
        ++impl_->emptyClipLevels;
        return;
    }
    const RectF cur = impl_->currentClip;
    const RectF inter = cur.intersected(transform().bounds(r));
    if (inter.empty()) {
        // Empty intersection: remember the clip to restore, then suppress
        // all drawing until the matching pop.
        impl_->clipStack.push_back(cur);
        impl_->currentClip = RectF{};
        impl_->emptyClipLevels = 1;
        impl_->newBatch();
        return;
    }
    impl_->clipStack.push_back(cur);
    impl_->currentClip = inter;
    impl_->newBatch();
}

void VulkanCanvas::popClip() {
    if (!impl_ || !impl_->frameActive) return;
    if (impl_->emptyClipLevels > 0) {
        --impl_->emptyClipLevels;
        if (impl_->emptyClipLevels == 0) {
            if (!impl_->clipStack.empty()) {
                impl_->currentClip = impl_->clipStack.back();
                impl_->clipStack.pop_back();
            }
            impl_->newBatch();
        }
        return;
    }
    if (!impl_->clipStack.empty()) {
        impl_->currentClip = impl_->clipStack.back();
        impl_->clipStack.pop_back();
    }
    impl_->newBatch();
}

// ---------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------

Size VulkanCanvas::measureText(std::string_view text, const Font& font) {
    // On Windows the same DirectWrite layout as D2DCanvas::measureText, so
    // layouts match exactly between the two backends.
    if (impl_ && impl_->textEngine.ok()) return impl_->textEngine.measure(text, font);
    return Size{static_cast<int>(text.size()) * 7,
                static_cast<int>(font.size * 1.4f)};
}

void VulkanCanvas::drawText(std::string_view text, const Font& font, Color c,
                            Point at) {
    if (!impl_ || !impl_->frameActive || !impl_->textEngine.ok()) return;
    if (impl_->emptyClipLevels > 0) {
        return;
    }
    const Affine2D& m = transform();
    const float dpi = impl_->dpiScale;
    const float em = font.size * dpi;   // physical px, before the transform
    float scale = m.scaleFactor();
    if (!(em * scale >= 1.f) || !std::isfinite(scale)) return;   // too small to see
    // Out of sight, such as scrolled away; letters may reach a little out of the
    // box that is measured.
    const Size box = impl_->textEngine.measure(text, font);
    const RectF reach{at.x - font.size, at.y - font.size,
                      static_cast<float>(box.w) + 2.f * font.size,
                      static_cast<float>(box.h) + 2.f * font.size};
    if (m.bounds(reach).intersected(impl_->currentClip).empty()) {
        return;
    }
    const bool upright = m.b == 0.f && m.c == 0.f && m.a == m.d && m.a > 0.f &&
                         em * scale <= kMaxGlyphEm;
    auto& placed = impl_->placed;
    placed.clear();
    Quad q;
    if (upright) {
        // Only moved and scaled: glyphs are rasterized at their final size and
        // placed on whole physical pixels, texels 1:1. LINEAR sampling then
        // hits texel centers exactly, so the coverage the text engine produced is
        // drawn unchanged.
        if (!impl_->textEngine.layout(text, font, at, m.a, {m.tx, m.ty}, placed)) return;
        q.toCanvas = Affine2D::scale(1.f / dpi);
    } else {
        // Laid out upright at about the final size, then the glyph images are
        // transformed (and filtered), as grayscale coverage.
        scale = std::min(scale, kMaxGlyphEm / em);
        if (!impl_->textEngine.layout(text, font, at, scale, {}, placed)) return;
        q.toCanvas = m * Affine2D::scale(1.f / (dpi * scale));
    }
    for (const auto& pg : placed) {
        const Impl::Glyph* g = impl_->glyphFor(pg.key);
        if (!g || g->w == 0) continue;
        q.rect = RectF{pg.x + g->left, pg.y + g->top, g->w, g->h};
        q.flags = kShapeFlagTextured | (upright && g->clearType ? kShapeFlagClearType : 0u);
        q.u0 = g->u0;
        q.v0 = g->v0;
        q.u1 = g->u1;
        q.v1 = g->v1;
        if (!upright) {
            // Include the empty texel around the glyph, for soft edges.
            constexpr float kTexel = 1.f / kGlyphPageSize;
            q.rect = RectF{q.rect.x - 1.f, q.rect.y - 1.f, q.rect.w + 2.f, q.rect.h + 2.f};
            q.u0 -= kTexel;
            q.v0 -= kTexel;
            q.u1 += kTexel;
            q.v1 += kTexel;
        }
        q.page = static_cast<float>(g->page);
        impl_->addQuad(q, c);
    }
}

const VulkanCanvas::Impl::Glyph* VulkanCanvas::Impl::glyphFor(std::uint64_t key) {
    auto it = glyphs.find(key);
    if (it != glyphs.end()) {
        pageUsed[static_cast<std::size_t>(it->second.page)] = submits;
        return &it->second;
    }
    detail::GlyphBitmap bmp;
    if (!textEngine.rasterize(key, bmp)) return nullptr;
    Glyph g{};
    if (bmp.width + 2 > kGlyphPageSize || bmp.height + 2 > kGlyphPageSize) return nullptr;
    if (bmp.width > 0 && !packGlyph(bmp, g) && !(freeGlyphPage() && packGlyph(bmp, g))) {
        return nullptr;   // one frame fills the atlas: skip the glyph (retried later)
    }
    return &glyphs.emplace(key, g).first->second;
}

// Empties the glyph page that has been unused the longest. Pages of this frame
// and of one the GPU may still be drawing are kept; false when that is all.
bool VulkanCanvas::Impl::freeGlyphPage() {
    const auto oldest = std::min_element(pageUsed.begin(), pageUsed.end());
    if (*oldest + kFramesInFlight > submits) return false;
    const int page = static_cast<int>(oldest - pageUsed.begin());
    const auto pi = static_cast<std::size_t>(page);
    std::erase_if(glyphs, [page](const auto& e) {
        return e.second.w > 0 && e.second.page == page;
    });
    std::fill(atlasPagesData[pi].begin(), atlasPagesData[pi].end(), std::uint8_t{0});
    shelfX[pi] = shelfY[pi] = shelfH[pi] = 0;
    return true;
}

// Shelf packing with 1px padding: glyphs fill a row left to right; a glyph
// that doesn't fit starts a new shelf below; a full page moves to the next.
bool VulkanCanvas::Impl::packGlyph(const detail::GlyphBitmap& bmp, Glyph& g) {
    const int bw = bmp.width, bh = bmp.height;
    for (int p = 0; p < kMaxGlyphPages; ++p) {
        const auto pi = static_cast<std::size_t>(p);
        int x = shelfX[pi], y = shelfY[pi];
        if (x + bw + 2 > kGlyphPageSize) {   // next shelf
            y += shelfH[pi];
            x = 0;
            if (y + bh + 2 > kGlyphPageSize) continue;
            shelfY[pi] = y;
            shelfX[pi] = 0;
            shelfH[pi] = 0;
        }
        if (y + bh + 2 > kGlyphPageSize) continue;
        auto& page = atlasPagesData[pi];
        if (page.empty()) {
            page.assign(static_cast<std::size_t>(kGlyphPageSize) * kGlyphPageSize *
                            kGlyphBpp, 0);
            atlasUsedPages = std::max(atlasUsedPages, p + 1);
        }
        const int px = x + 1, py = y + 1;
        for (int row = 0; row < bh; ++row) {
            std::memcpy(&page[(static_cast<std::size_t>(py + row) * kGlyphPageSize +
                               static_cast<std::size_t>(px)) * kGlyphBpp],
                        &bmp.rgba[static_cast<std::size_t>(row) * bw * kGlyphBpp],
                        static_cast<std::size_t>(bw) * kGlyphBpp);
        }
        shelfX[pi] = x + bw + 2;
        shelfH[pi] = std::max(shelfH[pi], bh + 2);
        atlasNeedsUpload = true;

        const float size = static_cast<float>(kGlyphPageSize);
        g.page = p;
        g.u0 = static_cast<float>(px) / size;
        g.v0 = static_cast<float>(py) / size;
        g.u1 = static_cast<float>(px + bw) / size;
        g.v1 = static_cast<float>(py + bh) / size;
        g.left = bmp.left;
        g.top = bmp.top;
        g.w = bw;
        g.h = bh;
        g.clearType = bmp.clearType;
        pageUsed[pi] = submits;
        return true;
    }
    return false;
}

// Packs an image into the RGBA page array (lazily, on first draw) and
// returns its slot; the page is uploaded at the next frame's submit.
const VulkanCanvas::Impl::ImageSlot* VulkanCanvas::Impl::imageSlot(const Bitmap& img) {
    auto it = imageSlots.find(img.contentId());
    if (it != imageSlots.end()) return &it->second;
    const int iw = img.width(), ih = img.height();
    if (iw <= 0 || ih <= 0 || iw > kImagePageSize || ih > kImagePageSize)
        return nullptr;

    int page = -1;
    for (int p = 0; p < kMaxImagePages; ++p) {
        if (imageCursorY[static_cast<std::size_t>(p)] + ih + 1 <= kImagePageSize &&
            imageCursorX[static_cast<std::size_t>(p)] + iw + 1 <= kImagePageSize) {
            page = p;
            break;
        }
    }
    if (page < 0) {
        // Full (rare). This frame's quads already point into the array, so it
        // can only be emptied before the next one; the image is skipped now.
        imageArrayFull = true;
        return nullptr;
    }

    const int px = imageCursorX[static_cast<std::size_t>(page)] + 1;
    const int py = imageCursorY[static_cast<std::size_t>(page)] + 1;
    if (imagePagesData[static_cast<std::size_t>(page)].empty()) {
        imagePagesData[static_cast<std::size_t>(page)].assign(
            static_cast<std::size_t>(kImagePageSize) * kImagePageSize * 4, 0);
        imagePagesUsed = std::max(imagePagesUsed, page + 1);
    }
    const auto& rgba = img.rgba();
    const std::size_t stride = static_cast<std::size_t>(kImagePageSize) * 4;
    // The edge pixels are repeated into the padding around the image: an
    // enlarged image is filtered with its own edge, not with empty pixels.
    for (int y = -1; y <= ih; ++y) {
        if (py + y >= kImagePageSize) break;
        const std::uint8_t* src =
            &rgba[static_cast<std::size_t>(std::clamp(y, 0, ih - 1)) * iw * 4];
        std::uint8_t* dst = &imagePagesData[static_cast<std::size_t>(page)]
                                           [static_cast<std::size_t>(py + y) * stride +
                                            static_cast<std::size_t>(px) * 4];
        std::memcpy(dst, src, static_cast<std::size_t>(iw) * 4);
        std::memcpy(dst - 4, src, 4);
        if (px + iw < kImagePageSize)
            std::memcpy(dst + iw * 4, src + (iw - 1) * 4, 4);
    }
    imageCursorX[static_cast<std::size_t>(page)] = px + iw + 1;
    imageCursorY[static_cast<std::size_t>(page)] =
        std::max(imageCursorY[static_cast<std::size_t>(page)], py + ih + 1);
    imagesNeedsUpload = true;

    ImageSlot slot;
    slot.page = page;
    slot.u0 = static_cast<float>(px) / kImagePageSize;
    slot.v0 = static_cast<float>(py) / kImagePageSize;
    slot.u1 = static_cast<float>(px + iw) / kImagePageSize;
    slot.v1 = static_cast<float>(py + ih) / kImagePageSize;
    return &(imageSlots[img.contentId()] = slot);
}

// The texture of an image too large for the pages, made and filled (with the
// next submit) when it is first drawn. An image larger than the device allows
// is shrunk by a whole factor, each texel the average of its block.
BigImage* VulkanCanvas::Impl::bigImage(const Bitmap& img) {
    if (auto it = bigImages.find(img.contentId()); it != bigImages.end()) {
        it->second.lastUsed = submits;
        return &it->second;
    }
    const std::uint32_t iw = static_cast<std::uint32_t>(img.width());
    const std::uint32_t ih = static_cast<std::uint32_t>(img.height());
    const std::uint32_t k = (std::max(iw, ih) + maxTextureSide - 1) / maxTextureSide;
    BigImage b;
    b.w = std::max<std::uint32_t>(1, iw / k);
    b.h = std::max<std::uint32_t>(1, ih / k);
    b.bytes = VkDeviceSize{b.w} * b.h * 4;
    while ((bigImageBytes + b.bytes > kBigImageBudget || bigImages.size() >= kMaxBigImages) &&
           evictBigImage()) {
    }

    // Its pixels, on their way.
    b.upload.size = b.bytes;
    if (!createBuffer(b.bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      b.upload.staging, b.upload.mem))
        return nullptr;
    void* to = nullptr;
    if (vkMapMemory(device, b.upload.mem, 0, b.bytes, 0, &to) != VK_SUCCESS) {
        freeUpload(b.upload);
        return nullptr;
    }
    const std::uint8_t* src = img.rgba().data();
    if (k == 1) {
        std::memcpy(to, src, static_cast<std::size_t>(b.bytes));
    } else {
        auto* dst = static_cast<std::uint8_t*>(to);
        for (std::uint32_t y = 0; y < b.h; ++y) {
            for (std::uint32_t x = 0; x < b.w; ++x) {
                std::uint32_t sum[4] = {};
                for (std::uint32_t dy = 0; dy < k; ++dy) {
                    const std::uint8_t* row =
                        src + (std::size_t{y * k + dy} * iw + std::size_t{x} * k) * 4;
                    for (std::uint32_t dx = 0; dx < k * 4; ++dx) sum[dx % 4] += row[dx];
                }
                for (int c = 0; c < 4; ++c)
                    *dst++ = static_cast<std::uint8_t>(sum[c] / (k * k));
            }
        }
    }
    vkUnmapMemory(device, b.upload.mem);

    // The texture: one layer, seen as an array like the pages it stands for.
    VkImageCreateInfo ii{};
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = {b.w, b.h, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    bool ok = vkCreateImage(device, &ii, nullptr, &b.image) == VK_SUCCESS;
    if (ok) {
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device, b.image, &req);
        VkMemoryAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = req.size;
        ai.memoryTypeIndex =
            findMemoryType(gpu, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        ok = vkAllocateMemory(device, &ai, nullptr, &b.mem) == VK_SUCCESS &&
             vkBindImageMemory(device, b.image, b.mem, 0) == VK_SUCCESS;
    }
    if (ok) {
        VkImageViewCreateInfo vi{};
        vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = b.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        vi.format = VK_FORMAT_R8G8B8A8_UNORM;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        ok = vkCreateImageView(device, &vi, nullptr, &b.view) == VK_SUCCESS;
    }
    if (ok) {
        VkDescriptorSetAllocateInfo da{};
        da.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        da.descriptorPool = bigImagePool;
        da.descriptorSetCount = 1;
        da.pSetLayouts = &setLayout;
        ok = vkAllocateDescriptorSets(device, &da, &b.set) == VK_SUCCESS;
    }
    if (!ok) {
        freeUpload(b.upload);
        b.upload = {};
        freeBigImage(b);
        std::fprintf(stderr, "[vulkan] no texture for a %ux%u image\n", iw, ih);
        return nullptr;
    }
    VkDescriptorImageInfo di[2]{};
    di[0].sampler = sampler;
    di[0].imageView = atlasView;
    di[0].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    di[1].sampler = sampler;
    di[1].imageView = b.view;
    di[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet wd[2]{};
    for (std::uint32_t i = 0; i < 2; ++i) {
        wd[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wd[i].dstSet = b.set;
        wd[i].dstBinding = i;
        wd[i].descriptorCount = 1;
        wd[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wd[i].pImageInfo = &di[i];
    }
    vkUpdateDescriptorSets(device, 2, wd, 0, nullptr);

    b.lifetime = img.lifetime();
    b.lastUsed = submits;
    bigImageBytes += b.bytes;
    return &bigImages.emplace(img.contentId(), std::move(b)).first->second;
}

void VulkanCanvas::Impl::freeBigImage(BigImage& b) {
    if (b.set) vkFreeDescriptorSets(device, bigImagePool, 1, &b.set);
    if (b.view) vkDestroyImageView(device, b.view, nullptr);
    if (b.image) vkDestroyImage(device, b.image, nullptr);
    if (b.mem) vkFreeMemory(device, b.mem, nullptr);
    if (b.upload.staging) freeUpload(b.upload);
    b = {};
}

// Frees the texture that has gone undrawn the longest, unless a frame on the
// GPU may still use it. False if there is none.
bool VulkanCanvas::Impl::evictBigImage() {
    auto oldest = bigImages.end();
    for (auto it = bigImages.begin(); it != bigImages.end(); ++it) {
        if (it->second.lastUsed + kFramesInFlight > submits) continue;
        if (oldest == bigImages.end() || it->second.lastUsed < oldest->second.lastUsed)
            oldest = it;
    }
    if (oldest == bigImages.end()) return false;
    bigImageBytes -= oldest->second.bytes;
    freeBigImage(oldest->second);
    bigImages.erase(oldest);
    return true;
}

// Frees the textures of images the app no longer has.
void VulkanCanvas::Impl::freeUnusedBigImages() {
    std::erase_if(bigImages, [this](auto& e) {
        BigImage& b = e.second;
        if (!b.lifetime.expired() || b.lastUsed + kFramesInFlight > submits) return false;
        bigImageBytes -= b.bytes;
        freeBigImage(b);
        return true;
    });
}

Bitmap VulkanCanvas::pixels() const {
    if (impl_->window || impl_->composeFresh) return {};
    std::vector<std::uint8_t> rgba;
    int width = 0;
    int height = 0;
    if (!readPixels(rgba, width, height)) return {};
    // The composition target is B8G8R8A8.
    for (std::size_t i = 0; i < rgba.size(); i += 4) {
        std::swap(rgba[i], rgba[i + 2]);
        rgba[i + 3] = 255;   // a window is opaque too
    }
    return Bitmap(width, height, std::move(rgba));
}

// Read back the composition target (B8G8R8A8, physical px).
bool VulkanCanvas::readPixels(std::vector<std::uint8_t>& out, int& w, int& h) const {
    if (!impl_->initialized) return false;
    Impl& im = *impl_;
    vkDeviceWaitIdle(im.device);

    const VkDeviceSize size =
        static_cast<VkDeviceSize>(im.extent.width) * im.extent.height * 4;
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkBufferCreateInfo bc{};
    bc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bc.size = size;
    bc.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (vkCreateBuffer(im.device, &bc, nullptr, &buf) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(im.device, buf, &req);
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(
        im.gpu, req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (vkAllocateMemory(im.device, &ai, nullptr, &mem) != VK_SUCCESS ||
        vkBindBufferMemory(im.device, buf, mem, 0) != VK_SUCCESS) {
        if (mem) vkFreeMemory(im.device, mem, nullptr);
        vkDestroyBuffer(im.device, buf, nullptr);
        return false;
    }

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo ca{};
    ca.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ca.commandPool = im.commandPool;
    ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ca.commandBufferCount = 1;
    vkAllocateCommandBuffers(im.device, &ca, &cmd);
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);

    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.image = im.composeImage;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &b);

    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {im.extent.width, im.extent.height, 1};
    vkCmdCopyImageToBuffer(cmd, im.composeImage,
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &region);
    vkEndCommandBuffer(cmd);

    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    const bool ok = vkQueueSubmit(im.queue, 1, &si, VK_NULL_HANDLE) == VK_SUCCESS &&
                    vkQueueWaitIdle(im.queue) == VK_SUCCESS;

    if (ok) {
        void* data = nullptr;
        if (vkMapMemory(im.device, mem, 0, size, 0, &data) == VK_SUCCESS) {
            out.assign(static_cast<std::uint8_t*>(data),
                       static_cast<std::uint8_t*>(data) + size);
            vkUnmapMemory(im.device, mem);
        }
    }
    w = static_cast<int>(im.extent.width);
    h = static_cast<int>(im.extent.height);
    vkFreeCommandBuffers(im.device, im.commandPool, 1, &cmd);
    vkFreeMemory(im.device, mem, nullptr);
    vkDestroyBuffer(im.device, buf, nullptr);
    return ok && !out.empty();
}

// The rest of the implementation follows below (frame recording + drawing).
} // namespace v1
} // namespace miune

