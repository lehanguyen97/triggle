#pragma once

#include "rhi/webgpu/webgpu_device.h"

#include <webgpu/webgpu.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace rhi::webgpu {

inline constexpr uint32_t HANDLE_INDEX_MASK = 0xffffu;
// Bit 15 in the 16-bit index space distinguishes ephemeral swapchain Texture handles from pool textures.
inline constexpr uint32_t SWAPCHAIN_TEXTURE_BIT = 0x8000u;
inline constexpr uint64_t UPLOAD_ALIGN = 4u;
inline constexpr uint32_t TEXTURE_ROW_ALIGN = 256u;
inline constexpr uint32_t PUSH_UNIFORM_ALIGN = 256u;
inline constexpr uint32_t PUSH_RING_SLOTS = 256u;
inline constexpr uint64_t PUSH_RING_SIZE = static_cast<uint64_t>(PUSH_UNIFORM_ALIGN) * PUSH_RING_SLOTS;

template <typename Tag, typename Data> class SlotPool {
public:
  Handle<Tag> allocate(Data&& value) {
    uint16_t index = 0;
    if (!free_indices_.empty()) {
      index = free_indices_.back();
      free_indices_.pop_back();
    } else {
      if (slots_.size() >= SWAPCHAIN_TEXTURE_BIT) {
        return {};
      }
      index = static_cast<uint16_t>(slots_.size());
      slots_.push_back(Entry{});
    }
    Entry& entry = slots_[index];
    uint32_t gen = static_cast<uint32_t>(entry.generation) + 1u;
    if (gen > HANDLE_INDEX_MASK) {
      gen = 1u;
    }
    entry.generation = static_cast<uint16_t>(gen);
    entry.active = true;
    entry.data = std::move(value);
    return Handle<Tag>{(gen << 16u) | static_cast<uint32_t>(index)};
  }

  Data* get(Handle<Tag> handle) {
    if (!handle) {
      return nullptr;
    }
    const uint16_t index = static_cast<uint16_t>(handle.raw & HANDLE_INDEX_MASK);
    const uint16_t gen = static_cast<uint16_t>(handle.raw >> 16u);
    if (index >= slots_.size() || !slots_[index].active || slots_[index].generation != gen) {
      return nullptr;
    }
    return &slots_[index].data;
  }

  const Data* get(Handle<Tag> handle) const {
    if (!handle) {
      return nullptr;
    }
    const uint16_t index = static_cast<uint16_t>(handle.raw & HANDLE_INDEX_MASK);
    const uint16_t gen = static_cast<uint16_t>(handle.raw >> 16u);
    if (index >= slots_.size() || !slots_[index].active || slots_[index].generation != gen) {
      return nullptr;
    }
    return &slots_[index].data;
  }

  bool remove(Handle<Tag> handle, Data& out_data) {
    if (!handle) {
      return false;
    }
    const uint16_t index = static_cast<uint16_t>(handle.raw & HANDLE_INDEX_MASK);
    const uint16_t gen = static_cast<uint16_t>(handle.raw >> 16u);
    if (index >= slots_.size() || !slots_[index].active || slots_[index].generation != gen) {
      return false;
    }
    out_data = std::move(slots_[index].data);
    slots_[index].data = Data{};
    slots_[index].active = false;
    free_indices_.push_back(index);
    return true;
  }

  template <typename Fn> void drain_all(Fn&& fn) {
    for (Entry& entry : slots_) {
      if (!entry.active) {
        continue;
      }
      fn(entry.data);
      entry.data = Data{};
      entry.active = false;
    }
    free_indices_.clear();
  }

private:
  struct Entry {
    uint16_t generation = 0;
    bool active = false;
    Data data{};
  };

  std::vector<Entry> slots_;
  std::vector<uint16_t> free_indices_;
};

struct DeviceErrorCallbackState {
  DeviceErrorFn callback;
};

struct WebGPUDevice::InitHandles {
  WGPUInstance instance{nullptr};
  WGPUAdapter adapter{nullptr};
  WGPUDevice device{nullptr};
  WGPUQueue queue{nullptr};
  std::shared_ptr<DeviceErrorCallbackState> device_error_callback;
};

struct BootstrapState {
  WGPUInstance instance{nullptr};
  WGPUAdapter adapter{nullptr};
  DeviceReadyFn on_ready;
  DeviceErrorFn on_error;
  std::shared_ptr<DeviceErrorCallbackState> device_error_callback;
  bool cancelled{false};
  bool enable_validation{true};
  std::string app_name;

  ~BootstrapState() {
    if (adapter) {
      wgpuAdapterRelease(adapter);
      adapter = nullptr;
    }
    if (instance) {
      wgpuInstanceRelease(instance);
      instance = nullptr;
    }
  }
};

struct WebGPUDevice::Impl {
  struct SurfaceData {
    WGPUSurface surface{nullptr};
    WGPUTextureFormat native_format{WGPUTextureFormat_Undefined};
    uint32_t width{800};
    uint32_t height{600};
    bool zero_size{false};
  };

  struct BufferData {
    WGPUBuffer buffer{nullptr};
    uint64_t size{0};
    uint64_t aligned_size{0};
    BufferUsage usage{BufferUsage::None};
  };

  struct TextureData {
    WGPUTexture texture{nullptr};
    WGPUTextureView view{nullptr};
    Format format{Format::Undefined};
    uint32_t width{0};
    uint32_t height{0};
    uint32_t depth_or_layers{1};
    uint32_t mip_levels{1};
    TextureUsage usage{TextureUsage::None};
  };

  struct SamplerData {
    WGPUSampler sampler{nullptr};
  };

  struct ShaderData {
    WGPUShaderModule module{nullptr};
  };

  struct BindGroupLayoutData {
    WGPUBindGroupLayout layout{nullptr};
    uint32_t dynamic_offset_count{0};
  };

  struct BindGroupData {
    WGPUBindGroup group{nullptr};
    uint32_t dynamic_offset_count{0};
  };

  struct GraphicsPipelineData {
    WGPURenderPipeline pipeline{nullptr};
    uint32_t push_uniform_size{0};
    uint32_t bind_group_count{0};
  };

  struct ComputePipelineData {
    WGPUComputePipeline pipeline{nullptr};
    uint32_t push_uniform_size{0};
    uint32_t bind_group_count{0};
  };

  struct FenceState {
    bool signaled{false};
  };

  struct FenceData {
    std::shared_ptr<FenceState> state;
  };

  struct ReadbackState {
    WGPUBuffer buffer{nullptr};
    uint64_t size{0};
    bool submitted{false};
    bool map_requested{false};
    bool mapped_ready{false};
    bool failed{false};
    bool destroyed{false};
  };

  struct ReadbackData {
    std::shared_ptr<ReadbackState> state;
  };

  struct WorkDonePayload {
    std::shared_ptr<FenceState> fence_state;
    std::vector<std::shared_ptr<ReadbackState>> readbacks;
  };

  enum class PassKind : uint8_t { None, Copy, Render, Compute };

  class WebGPUCopyPass final : public CopyPass {
  public:
    explicit WebGPUCopyPass(Impl& impl) : impl_(impl) {}
    void upload_buffer(Buffer dst, uint64_t dst_offset, std::span<const std::byte> data) override;
    void upload_texture(Texture dst, const TextureRegion& region, std::span<const std::byte> data,
      uint32_t src_row_pitch) override;
    void copy_buffer(Buffer src, uint64_t src_offset, Buffer dst, uint64_t dst_offset, uint64_t size) override;
    void copy_texture_to_buffer(Texture src, const TextureRegion& region, Buffer dst, uint64_t dst_offset,
      uint32_t dst_row_pitch) override;
    Readback readback_buffer(Buffer src, uint64_t src_offset, uint64_t size) override;
    void end() override;

  private:
    Impl& impl_;
  };

  class WebGPURenderPass final : public RenderPass {
  public:
    explicit WebGPURenderPass(Impl& impl) : impl_(impl) {}
    void bind_pipeline(GraphicsPipeline pipeline) override;
    void bind_group(uint32_t set, BindGroup group, std::span<const uint32_t> dynamic_offsets) override;
    void push_uniform(std::span<const std::byte> data) override;
    void bind_vertex_buffer(uint32_t slot, Buffer buffer, uint64_t offset) override;
    void bind_index_buffer(Buffer buffer, IndexType type, uint64_t offset) override;
    void set_viewport(float x, float y, float width, float height, float min_depth, float max_depth) override;
    void set_scissor(int32_t x, int32_t y, uint32_t width, uint32_t height) override;
    void draw(uint32_t vertex_count, uint32_t instance_count, uint32_t first_vertex, uint32_t first_instance) override;
    void draw_indexed(uint32_t index_count, uint32_t instance_count, uint32_t first_index, int32_t vertex_offset,
      uint32_t first_instance) override;
    void end() override;

  private:
    Impl& impl_;
  };

  class WebGPUComputePass final : public ComputePass {
  public:
    explicit WebGPUComputePass(Impl& impl) : impl_(impl) {}
    void bind_pipeline(ComputePipeline pipeline) override;
    void bind_group(uint32_t set, BindGroup group, std::span<const uint32_t> dynamic_offsets) override;
    void push_uniform(std::span<const std::byte> data) override;
    void dispatch(uint32_t groups_x, uint32_t groups_y, uint32_t groups_z) override;
    void end() override;

  private:
    Impl& impl_;
  };

  class WebGPUCommandBuffer final : public CommandBuffer {
  public:
    explicit WebGPUCommandBuffer(Impl& impl) : impl_(impl) {}
    SwapchainImage acquire_swapchain(Surface surface) override;
    CopyPass* begin_copy_pass() override;
    RenderPass* begin_render_pass(const RenderPassDesc& desc) override;
    ComputePass* begin_compute_pass() override;

  private:
    Impl& impl_;
  };

  struct ActiveCmd {
    bool active{false};
    bool broken{false};
    PassKind pass_kind{PassKind::None};
    WGPUCommandEncoder encoder{nullptr};
    WGPURenderPassEncoder render_pass{nullptr};
    WGPUComputePassEncoder compute_pass{nullptr};
    Surface acquired_surface{};
    Texture swapchain_texture_handle{};
    WGPUTexture acquired_surface_texture{nullptr};
    WGPUTextureView acquired_surface_view{nullptr};
    GraphicsPipeline bound_graphics_pipeline{};
    ComputePipeline bound_compute_pipeline{};
    std::vector<WGPUBuffer> staging_buffers;
    std::vector<std::shared_ptr<ReadbackState>> pending_readbacks;
  };

  explicit Impl(const InitHandles& handles);
  ~Impl();

  void shutdown();
  void configure_surface(SurfaceData& surf);
  bool ensure_push_uniform_resources();
  bool ensure_empty_bind_group_layout();
  bool write_push_uniform(std::span<const std::byte> data, uint32_t& out_dynamic_offset);
  void cleanup_active_cmd();

  static void on_fence_work_done(WGPUQueueWorkDoneStatus status, WGPUStringView message, void* userdata1,
    void* userdata2);
  static void on_user_readback_mapped(WGPUMapAsyncStatus status, WGPUStringView message, void* userdata1,
    void* userdata2);

  WGPUInstance instance{nullptr};
  WGPUAdapter adapter{nullptr};
  WGPUDevice device{nullptr};
  WGPUQueue queue{nullptr};
  std::shared_ptr<DeviceErrorCallbackState> device_error_callback;

  WGPUBindGroupLayout empty_bgl{nullptr};
  WGPUBindGroupLayout push_bgl{nullptr};
  WGPUBuffer push_ring_buffer{nullptr};
  WGPUBindGroup push_bg{nullptr};
  uint32_t push_ring_cursor{0};

  SlotPool<SurfaceTag, SurfaceData> surfaces;
  SlotPool<BufferTag, BufferData> buffers;
  SlotPool<TextureTag, TextureData> textures;
  SlotPool<SamplerTag, SamplerData> samplers;
  SlotPool<ShaderTag, ShaderData> shaders;
  SlotPool<BindGroupLayoutTag, BindGroupLayoutData> bind_group_layouts;
  SlotPool<BindGroupTag, BindGroupData> bind_groups;
  SlotPool<GraphicsPipelineTag, GraphicsPipelineData> graphics_pipelines;
  SlotPool<ComputePipelineTag, ComputePipelineData> compute_pipelines;
  SlotPool<FenceTag, FenceData> fences;
  SlotPool<ReadbackTag, ReadbackData> readbacks;

  uint16_t swapchain_generation{1};
  ActiveCmd cmd;
  WebGPUCommandBuffer command_buffer;
  WebGPUCopyPass copy_pass;
  WebGPURenderPass render_pass;
  WebGPUComputePass compute_pass;
  bool shutdown_done{false};
};

} // namespace rhi::webgpu
