#pragma once

#include "vk_common.h"
#include "vk_context.h"
#include "vk_device.h"
#include "vk_state.h"
#include "vk_swapchain.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace rhi::vulkan {

inline constexpr VkDeviceSize BUFFER_ALIGNMENT = 4;
inline constexpr uint32_t MAX_COMMAND_SLOTS = 8;
inline constexpr uint32_t DESCRIPTOR_POOL_MAX_SETS = 256;
// Bit 15 in the 16-bit index space distinguishes ephemeral swapchain Texture handles from pool textures.
inline constexpr uint32_t SWAPCHAIN_TEXTURE_BIT = 0x8000u;

template <typename Tag, typename Data> class SlotPool {
public:
  Handle<Tag> allocate(Data&& value) {
    const Handle<Tag> handle = tracker_.allocate<Tag>();
    if (!handle) {
      return {};
    }
    const size_t index = static_cast<size_t>(handle.raw & 0xffffu);
    if (index >= items_.size()) {
      items_.resize(index + 1);
      raws_.resize(index + 1, 0);
    }
    items_[index] = std::move(value);
    raws_[index] = handle.raw;
    return handle;
  }

  Data* get(Handle<Tag> handle) {
    if (tracker_.validate(handle) != Error::Ok) {
      return nullptr;
    }
    const size_t index = static_cast<size_t>(handle.raw & 0xffffu);
    if (index >= items_.size() || raws_[index] != handle.raw) {
      return nullptr;
    }
    return &items_[index];
  }

  const Data* get(Handle<Tag> handle) const {
    if (tracker_.validate(handle) != Error::Ok) {
      return nullptr;
    }
    const size_t index = static_cast<size_t>(handle.raw & 0xffffu);
    if (index >= items_.size() || raws_[index] != handle.raw) {
      return nullptr;
    }
    return &items_[index];
  }

  bool retire(Handle<Tag> handle, Data& out_data) {
    if (tracker_.validate(handle) != Error::Ok) {
      return false;
    }
    const size_t index = static_cast<size_t>(handle.raw & 0xffffu);
    if (index >= items_.size() || raws_[index] != handle.raw) {
      return false;
    }
    if (tracker_.retire(handle) != Error::Ok) {
      return false;
    }
    out_data = std::move(items_[index]);
    items_[index] = Data{};
    raws_[index] = 0;
    return true;
  }

  void reclaim(Handle<Tag> handle) {
    (void)tracker_.reclaim(handle);
  }

  template <typename Fn> void drain_all(Fn&& fn) {
    for (size_t i = 0; i < raws_.size(); ++i) {
      if (raws_[i] == 0) {
        continue;
      }
      const Handle<Tag> handle{raws_[i]};
      Data item = std::move(items_[i]);
      items_[i] = Data{};
      raws_[i] = 0;
      if (tracker_.retire(handle) == Error::Ok) {
        fn(handle, item);
        (void)tracker_.reclaim(handle);
      }
    }
  }

private:
  HandleTracker tracker_;
  std::vector<Data> items_;
  std::vector<uint32_t> raws_;
};

struct VulkanDevice::Impl {
  struct SurfaceData {
    std::unique_ptr<VulkanSwapchain> swapchain;
  };

  struct BufferData {
    VkBuffer buffer{VK_NULL_HANDLE};
    VmaAllocation allocation{VK_NULL_HANDLE};
    uint64_t size{0};
    BufferUsage usage{BufferUsage::None};
  };

  struct TextureData {
    VkImage image{VK_NULL_HANDLE};
    VmaAllocation allocation{VK_NULL_HANDLE};
    VkImageView view{VK_NULL_HANDLE};
    Format format{Format::Undefined};
    TextureDimension dimension{TextureDimension::D2};
    uint32_t width{0};
    uint32_t height{0};
    uint32_t depth_or_layers{1};
    uint32_t mip_levels{1};
    TextureUsage usage{TextureUsage::None};
    VkImageLayout current_layout{VK_IMAGE_LAYOUT_UNDEFINED};
  };

  struct SamplerData {
    VkSampler sampler{VK_NULL_HANDLE};
  };

  struct ShaderData {
    VkShaderModule module{VK_NULL_HANDLE};
  };

  struct BindGroupLayoutData {
    VkDescriptorSetLayout layout{VK_NULL_HANDLE};
    std::vector<BindingDesc> entries;
    uint32_t dynamic_offset_count{0};
  };

  struct BindGroupData {
    VkDescriptorSet set{VK_NULL_HANDLE};
    VkDescriptorPool pool{VK_NULL_HANDLE};
    BindGroupLayout layout_handle{};
    uint32_t dynamic_offset_count{0};
  };

  struct GraphicsPipelineData {
    VkPipeline pipeline{VK_NULL_HANDLE};
    VkPipelineLayout layout{VK_NULL_HANDLE};
    uint32_t push_uniform_size{0};
    VkShaderStageFlags push_uniform_stages{0};
    std::vector<Format> color_formats;
    Format depth_format{Format::Undefined};
    uint32_t bind_group_count{0};
  };

  struct ComputePipelineData {
    VkPipeline pipeline{VK_NULL_HANDLE};
    VkPipelineLayout layout{VK_NULL_HANDLE};
    uint32_t push_uniform_size{0};
    uint32_t bind_group_count{0};
  };

  struct FenceData {
    uint64_t serial{0};
  };

  struct ReadbackData {
    VkBuffer buffer{VK_NULL_HANDLE};
    VmaAllocation allocation{VK_NULL_HANDLE};
    void* mapped{nullptr};
    uint64_t size{0};
    bool host_coherent{false};
    uint64_t submit_serial{0}; // 0 while unsubmitted
    bool submitted{false};
  };

  struct StagingAllocation {
    VkBuffer buffer{VK_NULL_HANDLE};
    VmaAllocation allocation{VK_NULL_HANDLE};
  };

  enum class DeferredKind : uint8_t {
    Surface,
    Buffer,
    Texture,
    Sampler,
    Shader,
    BindGroupLayout,
    BindGroup,
    GraphicsPipeline,
    ComputePipeline,
    Readback,
  };

  struct DeferredDestroy {
    uint64_t retire_after_serial{0};
    DeferredKind kind{DeferredKind::Buffer};
    uint32_t handle_raw{0};
    SurfaceData surface{};
    BufferData buffer{};
    TextureData texture{};
    SamplerData sampler{};
    ShaderData shader{};
    BindGroupLayoutData bind_group_layout{};
    BindGroupData bind_group{};
    GraphicsPipelineData graphics_pipeline{};
    ComputePipelineData compute_pipeline{};
    ReadbackData readback{};
  };

  struct AcquiredSwapchain {
    Surface surface_handle{};
    Texture texture_handle{};
    uint32_t image_index{0};
    VkImage image{VK_NULL_HANDLE};
    VkImageView view{VK_NULL_HANDLE};
    VkSemaphore render_complete{VK_NULL_HANDLE};
    VkExtent2D extent{};
    Format format{Format::Undefined};
    VkImageLayout current_layout{VK_IMAGE_LAYOUT_UNDEFINED};
    bool supports_transfer_src{false};
  };

  struct CommandSlot;

  class VulkanCopyPass final : public CopyPass {
  public:
    explicit VulkanCopyPass(Impl& impl) : impl_(impl) {}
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

  class VulkanRenderPass final : public RenderPass {
  public:
    explicit VulkanRenderPass(Impl& impl) : impl_(impl) {}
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

  class VulkanComputePass final : public ComputePass {
  public:
    explicit VulkanComputePass(Impl& impl) : impl_(impl) {}
    void bind_pipeline(ComputePipeline pipeline) override;
    void bind_group(uint32_t set, BindGroup group, std::span<const uint32_t> dynamic_offsets) override;
    void push_uniform(std::span<const std::byte> data) override;
    void dispatch(uint32_t groups_x, uint32_t groups_y, uint32_t groups_z) override;
    void end() override;

  private:
    Impl& impl_;
  };

  enum class PassKind : uint8_t { None, Copy, Render, Compute };

  class VulkanCommandBuffer final : public CommandBuffer {
  public:
    explicit VulkanCommandBuffer(Impl& impl) : impl_(impl) {}
    SwapchainImage acquire_swapchain(Surface surface) override;
    CopyPass* begin_copy_pass() override;
    RenderPass* begin_render_pass(const RenderPassDesc& desc) override;
    ComputePass* begin_compute_pass() override;

  private:
    Impl& impl_;
  };

  struct CommandSlot {
    VkCommandPool pool{VK_NULL_HANDLE};
    VkCommandBuffer buffer{VK_NULL_HANDLE};
    VkFence fence{VK_NULL_HANDLE};
    VkSemaphore acquire_semaphore{VK_NULL_HANDLE};
    bool acquire_semaphore_dirty{false};
    bool in_flight{false};
    uint64_t submit_serial{0};
    std::vector<StagingAllocation> stagings;
    std::vector<AcquiredSwapchain> acquired_swapchains;
    std::vector<Readback> pending_readbacks;
    PassKind active_pass{PassKind::None};
    Error sticky_error{Error::Ok};
    GraphicsPipeline bound_graphics_pipeline{};
    ComputePipeline bound_compute_pipeline{};
    bool index_buffer_bound{false};
    bool compute_dispatched{false};
    std::vector<Texture> active_render_color_textures;
    Texture active_render_depth_texture{};
  };

  struct ResolvedTexture {
    VkImage image{VK_NULL_HANDLE};
    VkImageView view{VK_NULL_HANDLE};
    Format format{Format::Undefined};
    uint32_t width{0};
    uint32_t height{0};
    uint32_t depth_or_layers{1};
    uint32_t mip_levels{1};
    TextureUsage usage{TextureUsage::None};
    VkImageLayout* current_layout{nullptr};
    bool is_swapchain{false};
    bool supports_transfer_src{false};
  };

  Impl();
  ~Impl();

  Error init(const DeviceDesc& desc, std::string& error_message);
  void shutdown();
  void tick();

  bool create_descriptor_pool(VkDescriptorPool& out_pool);
  bool allocate_descriptor_set(VkDescriptorSetLayout layout, VkDescriptorSet& out_set, VkDescriptorPool& out_pool);
  CommandSlot* allocate_command_slot();
  bool recreate_acquire_semaphore(CommandSlot& slot);
  void release_stagings(CommandSlot& slot);
  void poll_submissions();
  void destroy_deferred_entry(DeferredDestroy& entry);
  void enqueue_destroy(DeferredDestroy&& entry);
  void flush_deferred_destroys();

  bool resolve_texture(Texture handle, ResolvedTexture& out);
  bool create_staging_buffer(uint64_t size, VkBufferUsageFlags usage, bool random_access, VkBuffer& out_buf,
    VmaAllocation& out_alloc, void*& out_mapped, bool& out_coherent);

  VulkanContext context_;
  std::vector<VkDescriptorPool> descriptor_pools_;

  SlotPool<SurfaceTag, SurfaceData> surfaces_;
  SlotPool<BufferTag, BufferData> buffers_;
  SlotPool<TextureTag, TextureData> textures_;
  SlotPool<SamplerTag, SamplerData> samplers_;
  SlotPool<ShaderTag, ShaderData> shaders_;
  SlotPool<BindGroupLayoutTag, BindGroupLayoutData> bind_group_layouts_;
  SlotPool<BindGroupTag, BindGroupData> bind_groups_;
  SlotPool<GraphicsPipelineTag, GraphicsPipelineData> graphics_pipelines_;
  SlotPool<ComputePipelineTag, ComputePipelineData> compute_pipelines_;
  SlotPool<FenceTag, FenceData> fences_;
  SlotPool<ReadbackTag, ReadbackData> readbacks_;

  std::vector<std::unique_ptr<CommandSlot>> command_slots_;
  CommandSlot* active_slot_{nullptr};
  VulkanCommandBuffer command_buffer_;
  VulkanCopyPass copy_pass_;
  VulkanRenderPass render_pass_;
  VulkanComputePass compute_pass_;

  std::vector<DeferredDestroy> deferred_destroys_;
  uint64_t next_submit_serial_{1};
  uint64_t last_submitted_serial_{0};
  uint64_t completed_serial_{0};
  uint16_t swapchain_generation_{1};
  bool shutdown_done_{false};
};

} // namespace rhi::vulkan
