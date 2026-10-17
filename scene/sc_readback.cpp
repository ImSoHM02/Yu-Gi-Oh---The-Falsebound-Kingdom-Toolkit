/*
 * The Scene tab: GPU read-back of the 3D picture (sc_readback.h).
 *
 * Aurora has no read-back API, so this uses its encoder-task extension point (include/aurora/gfx.hpp): a task pushed right after the
 * scene was drawn seals the EFB pass (with MSAA the pass resolves into the picture texture) and runs on the render thread between two
 * passes of the frame's encoder. The texture is aurora::webgpu::present_source(), from Aurora's INTERNAL header lib/webgpu/gpu.hpp, so
 * this file is tied to the Aurora version it was built with. A compute pass copies the rectangle into a storage buffer as RGBA8
 * (textureLoad gives the channels in RGBA order whatever the texture's byte order), the buffer is copied into a mappable one, and after
 * the frame was submitted the mapping is requested. Aurora's render thread completes it in its own event processing; the callback copies
 * the bytes out and unmaps there. The main thread never calls into the GPU device: an earlier version that drove the instance's events
 * and unmapped from the main thread crashed the device now and then (Dawn objects are not safe to use from two threads at once).
 *
 * The picture is the EFB before Aurora draws the ImGui interface over the window, so the panels never end up in a capture.
 */
#include "sc_readback.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

/* SCENE_TRACE=1: one line per step of a read-back */
#define TRACE(...)                                                                                                                           \
    do {                                                                                                                                     \
        static const bool on_ = std::getenv("SCENE_TRACE") != nullptr;                                                                       \
        if (on_) {                                                                                                                           \
            std::printf("[readback] " __VA_ARGS__);                                                                                          \
            std::printf("\n");                                                                                                               \
            std::fflush(stdout);                                                                                                             \
        }                                                                                                                                    \
    } while (0)

#include <aurora/gfx.hpp>

#include "webgpu/gpu.hpp" /* INTERNAL (Aurora's lib/): present_source(), g_instance */

namespace tk {
namespace {

const char* const kWgsl = R"(
struct Params {
    x: u32,
    y: u32,
    w: u32,
    h: u32,
};
@group(0) @binding(0) var src: texture_2d<f32>;
@group(0) @binding(1) var<storage, read_write> dst: array<u32>;
@group(0) @binding(2) var<uniform> p: Params;

@compute @workgroup_size(8, 8, 1)
fn main(@builtin(global_invocation_id) gid: vec3<u32>) {
    if (gid.x >= p.w || gid.y >= p.h) {
        return;
    }
    let c = clamp(textureLoad(src, vec2<i32>(i32(p.x + gid.x), i32(p.y + gid.y)), 0), vec4<f32>(0.0), vec4<f32>(1.0));
    let u = vec4<u32>(c * 255.0 + vec4<f32>(0.5));
    dst[gid.y * p.w + gid.x] = u.x | (u.y << 8u) | (u.z << 16u) | (u.w << 24u);
}
)";

struct Payload {
    int x, y, w, h;
};

/* state: 0 idle, 1 queued (game thread pushed the task), 2 recorded, 3 mapping, 4 mapped, 5 failed */
std::atomic<int> g_state{ 0 };
std::mutex g_mu;
std::string g_fail;
std::vector<uint8_t> g_data; /* the last read, copied out of the mapped buffer (under g_mu) */
Payload g_pl{};
int g_src_w = 0, g_src_h = 0;

aurora::gfx::EncoderTaskId g_task = aurora::gfx::InvalidEncoderTask;
bool g_gpu_tried = false, g_gpu_ok = false;
wgpu::ComputePipeline g_pipe;
wgpu::BindGroupLayout g_bgl;
wgpu::Buffer g_params, g_storage, g_stage;
uint64_t g_size = 0;

void fail(const char* why)
{
    std::lock_guard<std::mutex> lk(g_mu);
    g_fail = why;
    g_state.store(5);
}

bool ensure_gpu(const wgpu::Device& dev)
{
    if (g_gpu_tried) {
        return g_gpu_ok;
    }
    g_gpu_tried = true;
    const wgpu::ShaderSourceWGSL wgsl{ wgpu::ShaderSourceWGSL::Init{ .code = kWgsl } };
    const wgpu::ShaderModuleDescriptor md{ .nextInChain = &wgsl, .label = "Scene capture shader" };
    wgpu::ShaderModule module = dev.CreateShaderModule(&md);
    const std::array entries{
        wgpu::BindGroupLayoutEntry{
            .binding = 0,
            .visibility = wgpu::ShaderStage::Compute,
            .texture = wgpu::TextureBindingLayout{ .sampleType = wgpu::TextureSampleType::Float, .viewDimension = wgpu::TextureViewDimension::e2D },
        },
        wgpu::BindGroupLayoutEntry{
            .binding = 1,
            .visibility = wgpu::ShaderStage::Compute,
            .buffer = wgpu::BufferBindingLayout{ .type = wgpu::BufferBindingType::Storage },
        },
        wgpu::BindGroupLayoutEntry{
            .binding = 2,
            .visibility = wgpu::ShaderStage::Compute,
            .buffer = wgpu::BufferBindingLayout{ .type = wgpu::BufferBindingType::Uniform },
        },
    };
    const wgpu::BindGroupLayoutDescriptor bgld{ .label = "Scene capture layout", .entryCount = entries.size(), .entries = entries.data() };
    g_bgl = dev.CreateBindGroupLayout(&bgld);
    const wgpu::PipelineLayoutDescriptor pld{ .bindGroupLayoutCount = 1, .bindGroupLayouts = &g_bgl };
    wgpu::PipelineLayout layout = dev.CreatePipelineLayout(&pld);
    const wgpu::ComputePipelineDescriptor cpd{
        .label = "Scene capture pipeline",
        .layout = layout,
        .compute = wgpu::ComputeState{ .module = module, .entryPoint = "main" },
    };
    g_pipe = dev.CreateComputePipeline(&cpd);
    const wgpu::BufferDescriptor pbd{ .label = "Scene capture params", .usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::Uniform, .size = 16 };
    g_params = dev.CreateBuffer(&pbd);
    g_gpu_ok = g_pipe && g_params;
    return g_gpu_ok;
}

bool ensure_buffers(const wgpu::Device& dev, uint64_t bytes)
{
    if (g_storage && g_size >= bytes) {
        return true;
    }
    const wgpu::BufferDescriptor sd{ .label = "Scene capture storage", .usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc, .size = bytes };
    const wgpu::BufferDescriptor md{ .label = "Scene capture stage", .usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst, .size = bytes };
    g_storage = dev.CreateBuffer(&sd);
    g_stage = dev.CreateBuffer(&md);
    g_size = (g_storage && g_stage) ? bytes : 0;
    return g_size != 0;
}

/* Render thread, at encode time. */
void task_cb(const aurora::gfx::EncoderTaskContext& ctx, const wgpu::CommandEncoder& cmd, const void* payload, size_t size, void*)
{
    Payload pl;

    if (size != sizeof(pl)) {
        return;
    }
    std::memcpy(&pl, payload, sizeof(pl));
    const auto& src = aurora::webgpu::present_source();

    if (!ensure_gpu(ctx.device)) {
        fail("the capture pipeline could not be created");
        return;
    }
    if (!src.texture || !src.view) {
        fail("there is no picture to read");
        return;
    }
    g_src_w = (int)src.size.width;
    g_src_h = (int)src.size.height;
    if (pl.x < 0 || pl.y < 0 || pl.w <= 0 || pl.h <= 0 || pl.x + pl.w > g_src_w || pl.y + pl.h > g_src_h) {
        fail("the rectangle is outside the picture");
        return;
    }
    const uint64_t bytes = (uint64_t)pl.w * (uint64_t)pl.h * 4;
    if (!ensure_buffers(ctx.device, bytes)) {
        fail("the read-back buffers could not be created");
        return;
    }
    const uint32_t params[4] = { (uint32_t)pl.x, (uint32_t)pl.y, (uint32_t)pl.w, (uint32_t)pl.h };
    ctx.queue.WriteBuffer(g_params, 0, params, sizeof(params));
    const std::array entries{
        wgpu::BindGroupEntry{ .binding = 0, .textureView = src.view },
        wgpu::BindGroupEntry{ .binding = 1, .buffer = g_storage, .size = bytes },
        wgpu::BindGroupEntry{ .binding = 2, .buffer = g_params, .size = sizeof(params) },
    };
    const wgpu::BindGroupDescriptor bgd{ .label = "Scene capture bind group", .layout = g_bgl, .entryCount = entries.size(), .entries = entries.data() };
    wgpu::BindGroup bg = ctx.device.CreateBindGroup(&bgd);
    const wgpu::ComputePassDescriptor cpd{ .label = "Scene capture pass" };
    const wgpu::ComputePassEncoder pass = cmd.BeginComputePass(&cpd);
    pass.SetPipeline(g_pipe);
    pass.SetBindGroup(0, bg);
    pass.DispatchWorkgroups(((uint32_t)pl.w + 7) / 8, ((uint32_t)pl.h + 7) / 8);
    pass.End();
    cmd.CopyBufferToBuffer(g_storage, 0, g_stage, 0, bytes);
    g_state.store(2);
    TRACE("task %dx%d at %d,%d recorded (src %dx%d)", pl.w, pl.h, pl.x, pl.y, g_src_w, g_src_h);
}

/* Render thread, after the frame was submitted. */
void after_cb(const aurora::gfx::EncoderTaskCompletionContext&, const void* payload, size_t size, void*)
{
    Payload pl;

    if (size != sizeof(pl) || g_state.load() != 2) {
        return;
    }
    std::memcpy(&pl, payload, sizeof(pl));
    const uint64_t bytes = (uint64_t)pl.w * (uint64_t)pl.h * 4;

    g_state.store(3);
    TRACE("after submit: mapping");
    /* The callback runs on Aurora's render thread (its own event processing): the bytes are copied and the buffer unmapped right there,
     * so the main thread never calls into the GPU device (Dawn objects are not safe to use from two threads at once). */
    g_stage.MapAsync(wgpu::MapMode::Read, 0, bytes, wgpu::CallbackMode::AllowSpontaneous, [bytes](wgpu::MapAsyncStatus status, wgpu::StringView) {
        if (status != wgpu::MapAsyncStatus::Success) {
            fail("the read-back mapping failed");
            return;
        }
        const void* p = g_stage.GetConstMappedRange(0, (size_t)bytes);
        if (p == nullptr) {
            g_stage.Unmap();
            fail("the mapped range was not available");
            return;
        }
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_data.assign((const uint8_t*)p, (const uint8_t*)p + bytes);
        }
        g_stage.Unmap();
        g_state.store(4);
        TRACE("mapped");
    });
}

} // namespace

bool readback_request(int x, int y, int w, int h, std::string& why)
{
    if (g_task == aurora::gfx::InvalidEncoderTask) {
        const aurora::gfx::EncoderTaskDescriptor d{ .label = "Scene capture", .callback = task_cb, .userdata = nullptr, .afterSubmit = after_cb };

        g_task = aurora::gfx::register_encoder_task_type(d);
        if (g_task == aurora::gfx::InvalidEncoderTask) {
            why = "the renderer refused the capture task";
            return false;
        }
    }
    int st = g_state.load();
    if (st != 0 && st != 5) {
        why = "a read is still in flight";
        return false;
    }
    g_pl = Payload{ x, y, w, h };
    TRACE("request %dx%d at %d,%d", w, h, x, y);
    g_state.store(1);
    if (!aurora::gfx::push_encoder_task(g_task, &g_pl, sizeof(g_pl))) {
        g_state.store(0);
        why = "the renderer could not queue the capture (no open render pass)";
        return false;
    }
    return true;
}

int readback_poll(std::vector<uint8_t>& rgba, std::string& why)
{
    int st = g_state.load();

    if (st == 5) {
        std::lock_guard<std::mutex> lk(g_mu);
        why = g_fail;
        g_state.store(0);
        return -1;
    }
    if (st != 4) {
        return 0; /* not encoded, submitted or mapped yet (Aurora's render thread completes the mapping) */
    }
    {
        std::lock_guard<std::mutex> lk(g_mu);
        rgba.swap(g_data);
        g_data.clear();
    }
    TRACE("poll: %zu bytes", rgba.size());
    g_state.store(0);
    return 1;
}

void readback_source_size(int& w, int& h)
{
    w = g_src_w;
    h = g_src_h;
}

} // namespace tk
