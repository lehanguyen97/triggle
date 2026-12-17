#include "vk_device.h"

#include "vk_common.h"
#include "vk_context.h"
#include "vk_state.h"
#include "vk_swapchain.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr VkDeviceSize BUFFER_COPY_ALIGNMENT = 4;
constexpr uint32_t DESCRIPTOR_SET_COUNT = 1024;
constexpr uint32_t INVALID_IMAGE_INDEX = std::numeric_limits<uint32_t>::max();
constexpr uint32_t INVALID_FRAME_INDEX = rhi::vulkan::MAX_FRAMES_IN_FLIGHT;
constexpr size_t PUSH_CONSTANT_SIZE = 128;

RErr map_vk_result(rhi::vulkan::VulkanContext& context, VkResult result) {
  if (result == VK_ERROR_DEVICE_LOST) {
    context.mark_device_lost();
  }
  return rhi::vulkan::vk_result_to_r_err(result);
}

VkDeviceSize align_up(VkDeviceSize value, VkDeviceSize alignment) {
  if (value > std::numeric_limits<VkDeviceSize>::max() - (alignment - 1)) {
    return 0;
  }
  return (value + alignment - 1) & ~(alignment - 1);
}

uint32_t read_spv_word(const uint8_t* words, size_t index) {
  uint32_t value = 0;
  std::memcpy(&value, words + index * sizeof(uint32_t), sizeof(value));
  return value;
}

bool spv_string_equals(const uint8_t* words, size_t byte_count, uint32_t offset, const char* expected) {
  if (offset >= byte_count) {
    return false;
  }
  const uint8_t* start = words + offset;
  const void* terminator = std::memchr(start, 0, byte_count - offset);
  if (terminator == nullptr) {
    return false;
  }
  const auto* end = static_cast<const uint8_t*>(terminator);
  const size_t expected_size = std::strlen(expected);
  return static_cast<size_t>(end - start) == expected_size && std::memcmp(start, expected, expected_size) == 0;
}

bool validate_combined_spv(const RShaderBlob& blob) {
  if (blob.spv == nullptr || blob.spv_size < 5 * sizeof(uint32_t) || blob.spv_size % sizeof(uint32_t) != 0 ||
    blob.spv_size > std::numeric_limits<uint32_t>::max() ||
    reinterpret_cast<uintptr_t>(blob.spv) % alignof(uint32_t) != 0) {
    return false;
  }

  const size_t word_count = blob.spv_size / sizeof(uint32_t);
  if (read_spv_word(blob.spv, 0) != 0x07230203u || read_spv_word(blob.spv, 3) == 0 || read_spv_word(blob.spv, 4) != 0) {
    return false;
  }

  bool vertex_entry_found = false;
  bool fragment_entry_found = false;

  size_t word_index = 5;
  while (word_index < word_count) {
    const uint32_t instruction = read_spv_word(blob.spv, word_index);
    const uint16_t opcode = static_cast<uint16_t>(instruction & 0xffffu);
    const uint16_t word_size = static_cast<uint16_t>(instruction >> 16u);
    if (word_size == 0 || word_size > word_count - word_index) {
      return false;
    }
    if (opcode == 15) { // OpEntryPoint
      if (word_size < 4) {
        return false;
      }
      const uint32_t execution_model = read_spv_word(blob.spv, word_index + 1);
      const uint32_t name_offset = static_cast<uint32_t>((word_index + 3) * sizeof(uint32_t));
      if (execution_model == 0 && spv_string_equals(blob.spv, blob.spv_size, name_offset, blob.vs_entry)) {
        vertex_entry_found = true;
      }
      if (execution_model == 4 && spv_string_equals(blob.spv, blob.spv_size, name_offset, blob.fs_entry)) {
        fragment_entry_found = true;
      }
    }
    word_index += word_size;
  }
  return vertex_entry_found && fragment_entry_found;
}

VkImageMemoryBarrier2 make_color_barrier(VkImage image, VkImageLayout old_layout, VkImageLayout new_layout,
  VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage,
  VkAccessFlags2 dst_access) {
  VkImageMemoryBarrier2 barrier{
    .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
    .pNext = nullptr,
    .srcStageMask = src_stage,
    .srcAccessMask = src_access,
    .dstStageMask = dst_stage,
    .dstAccessMask = dst_access,
    .oldLayout = old_layout,
    .newLayout = new_layout,
    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .image = image,
    .subresourceRange{
      .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
      .baseMipLevel = 0,
      .levelCount = 1,
      .baseArrayLayer = 0,
      .layerCount = 1,
    },
  };
  return barrier;
}

} // namespace

struct VulkanDevice::Impl {
  enum class Phase { Idle, CmdAcquired, SwapchainAcquired, PassActive, PassEnded, Submitted };

  enum class ResourceKind : uint8_t { Buffer, Shader, Pipeline, Group };

  struct NativeResource {
    RResourceHandle handle{};
    ResourceKind kind{ResourceKind::Buffer};
    VkBuffer buffer{VK_NULL_HANDLE};
    VmaAllocation allocation{VK_NULL_HANDLE};
    VkShaderModule shader_module{VK_NULL_HANDLE};
    VkPipeline pipeline{VK_NULL_HANDLE};
    VkDescriptorSet descriptor_set{VK_NULL_HANDLE};
  };

  struct BufferSlot {
    RBufferHandle handle{};
    VkBuffer buffer{VK_NULL_HANDLE};
    VmaAllocation allocation{VK_NULL_HANDLE};
    VkDeviceSize allocation_size{0};
    size_t size{0};
    RUse use{};
    bool host_visible{false};
    bool host_coherent{false};
    void* mapped{nullptr};
  };

  struct ShaderSlot {
    RShaderHandle handle{};
    VkShaderModule module{VK_NULL_HANDLE};
    std::string vertex_entry;
    std::string fragment_entry;
    RShaderLayout layout{};
  };

  struct PipelineSlot {
    RPipelineHandle handle{};
    VkPipeline pipeline{VK_NULL_HANDLE};
    VkFormat format{VK_FORMAT_UNDEFINED};
    RShaderHandle shader{};
  };

  struct GroupSlot {
    RGroupHandle handle{};
    VkDescriptorSet descriptor_set{VK_NULL_HANDLE};
    RBufferHandle uniform_buffer{};
  };

  struct UploadResources {
    VkCommandPool pool{VK_NULL_HANDLE};
    VkCommandBuffer buffer{VK_NULL_HANDLE};
    VkFence fence{VK_NULL_HANDLE};
  };

  struct Frame {
    VkFence fence{VK_NULL_HANDLE};
    VkSemaphore acquire_semaphore{VK_NULL_HANDLE};
    VkCommandPool pool{VK_NULL_HANDLE};
    VkCommandBuffer buffer{VK_NULL_HANDLE};
    std::vector<NativeResource> retired;
    bool fence_dirty{false};
    bool acquire_semaphore_dirty{false};
  };

  class VulkanCmd final : public ::Cmd {
  public:
    explicit VulkanCmd(Impl& impl) : impl_(impl), bindings_(impl.handles_) {}

    void begin_render_pass(const RPassDesc& pass) override;
    void bind_pipeline(RPipelineHandle pipeline) override;
    void bind_group(uint8_t group, RGroupHandle handle) override;
    void bind_vertex(RBufferHandle vertex) override;
    void bind_index(RBufferHandle index) override;
    void push_vertex_uniform(uint8_t slot, const void* data, size_t size) override;
    void push_fragment_uniform(uint8_t slot, const void* data, size_t size) override;
    void draw_indexed(uint32_t base, uint32_t count, uint32_t instances) override;
    void end_pass() override;

  private:
    friend struct Impl;

    RErr require_pass();
    RErr fail(RErr error);

    Impl& impl_;
    rhi::vulkan::CmdBindingState bindings_;
    RErr error_{RErr::Ok};
    bool pass_active_{false};
  };

  Impl();
  ~Impl() = default;

  RDeviceState state() const {
    return device_state_;
  }
  RErr init(void* sdl_window);
  void shutdown();
  RErr resize(uint32_t width, uint32_t height);
  RBufferHandle create_buffer(const RBufferDesc& desc);
  RShaderHandle create_shader(const RShaderBlob& blob, const RShaderLayout& layout);
  RPipelineHandle create_pipeline(const RPipelineDesc& desc);
  RGroupHandle create_group(uint8_t group, const RGroupResource* res, size_t n);
  RErr upload_buffer(RBufferHandle dst, size_t off, const void* data, size_t size);
  RErr destroy(RResourceHandle handle);
  ::Cmd* acquire_cmd();
  bool acquire_swapchain(RTextureHandle* out);
  RErr submit(::Cmd* cmd);
  RErr cancel(::Cmd* cmd);
  RErr present();

  RErr state_error() const;
  bool is_active(const VulkanCmd* cmd) const;
  void reset_cmd(VulkanCmd& cmd);
  void increment_swapchain_generation();

  RErr create_fixed_descriptor_resources();
  RErr create_upload_resources();
  RErr create_frame_resources();
  RErr recreate_dirty_frame_sync();
  RErr recreate_upload_fence();

  template <typename Slot>
  RErr validate_slot(RResourceHandle handle, ResourceKind kind, const std::vector<Slot>& slots, const Slot*& out) const;

  template <typename Slot>
  RErr validate_slot(RResourceHandle handle, ResourceKind kind, std::vector<Slot>& slots, Slot*& out);

  template <typename Slot> bool ensure_slot(std::vector<Slot>& slots, size_t index);

  NativeResource take_buffer(BufferSlot& slot);
  NativeResource take_shader(ShaderSlot& slot);
  NativeResource take_pipeline(PipelineSlot& slot);
  NativeResource take_group(GroupSlot& slot);
  void defer_destroy(NativeResource resource);
  void destroy_native(const NativeResource& resource);
  void drain_frame(uint32_t frame_index);
  RErr wait_and_drain_frame(uint32_t frame_index);
  void drain_live_resources();

  RErr upload_device_local(BufferSlot& dst, size_t off, const void* data, size_t size);
  RErr readback_preflight(bool& supported, VkFormat& format);
  bool supports_swapchain_readback();
  RErr readback_swapchain(VulkanSwapchainReadback& readback, bool& supported);

  rhi::vulkan::VulkanContext context_;
  rhi::vulkan::VulkanSwapchain swapchain_;
  rhi::vulkan::HandleTracker handles_;
  std::array<VulkanCmd, rhi::vulkan::MAX_FRAMES_IN_FLIGHT> commands_;
  std::vector<BufferSlot> buffers_;
  std::vector<ShaderSlot> shaders_;
  std::vector<PipelineSlot> pipelines_;
  std::vector<GroupSlot> groups_;

  VkDescriptorSetLayout descriptor_set_layout_{VK_NULL_HANDLE};
  VkPipelineLayout pipeline_layout_{VK_NULL_HANDLE};
  VkDescriptorPool descriptor_pool_{VK_NULL_HANDLE};
  UploadResources upload_;
  std::array<Frame, rhi::vulkan::MAX_FRAMES_IN_FLIGHT> frames_;

  RDeviceState device_state_{RDeviceState::Idle};
  Phase phase_{Phase::Idle};
  uint32_t current_frame_{0};
  uint32_t last_submitted_frame_{INVALID_FRAME_INDEX};
  uint32_t submitted_image_index_{INVALID_IMAGE_INDEX};
  RTextureHandle acquired_handle_{};
  uint16_t swapchain_generation_{1};
  RErr pending_error_{RErr::Ok};
  bool swapchain_recreate_pending_{false};
  bool shutdown_started_{false};
  bool shutdown_complete_{false};
};

VulkanDevice::Impl::Impl() : swapchain_(context_), commands_{VulkanCmd{*this}, VulkanCmd{*this}} {}

RErr VulkanDevice::Impl::VulkanCmd::fail(RErr error) {
  if (error_ == RErr::Ok) {
    error_ = error;
  }
  return error_;
}

RErr VulkanDevice::Impl::VulkanCmd::require_pass() {
  if (error_ != RErr::Ok) {
    return error_;
  }
  if (!impl_.is_active(this) || impl_.phase_ != Phase::PassActive || !pass_active_) {
    return fail(RErr::BadState);
  }
  return RErr::Ok;
}

void VulkanDevice::Impl::VulkanCmd::begin_render_pass(const RPassDesc& pass) {
  if (error_ != RErr::Ok) {
    return;
  }
  if (!impl_.is_active(this) || impl_.phase_ != Phase::SwapchainAcquired || pass.depth ||
    (pass.color && pass.color != impl_.acquired_handle_) || !impl_.swapchain_.has_current_image() ||
    (pass.load_c != RLoad::Clear && pass.load_c != RLoad::Load && pass.load_c != RLoad::DontCare) ||
    (pass.load_d != RLoad::Clear && pass.load_d != RLoad::Load && pass.load_d != RLoad::DontCare) ||
    (pass.store_c != RStore::Store && pass.store_c != RStore::Discard) ||
    (pass.store_d != RStore::Store && pass.store_d != RStore::Discard)) {
    fail(RErr::BadState);
    return;
  }

  VkImageMemoryBarrier2 barrier = make_color_barrier(impl_.swapchain_.current_image(),
    pass.load_c == RLoad::Load ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_UNDEFINED,
    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
  VkDependencyInfo dependency{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .pNext = nullptr,
    .dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT,
    .memoryBarrierCount = 0,
    .pMemoryBarriers = nullptr,
    .bufferMemoryBarrierCount = 0,
    .pBufferMemoryBarriers = nullptr,
    .imageMemoryBarrierCount = 1,
    .pImageMemoryBarriers = &barrier,
  };
  vkCmdPipelineBarrier2(impl_.frames_[impl_.current_frame_].buffer, &dependency);

  VkRenderingAttachmentInfo color_attachment{
    .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
    .pNext = nullptr,
    .imageView = impl_.swapchain_.current_image_view(),
    .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
    .resolveMode = VK_RESOLVE_MODE_NONE,
    .resolveImageView = VK_NULL_HANDLE,
    .resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    .loadOp = pass.load_c == RLoad::Clear ? VK_ATTACHMENT_LOAD_OP_CLEAR
      : pass.load_c == RLoad::Load        ? VK_ATTACHMENT_LOAD_OP_LOAD
                                          : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
    .storeOp = pass.store_c == RStore::Store ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
    .clearValue{
      .color{{pass.clear_c[0], pass.clear_c[1], pass.clear_c[2], pass.clear_c[3]}},
    },
  };
  const VkExtent2D extent = impl_.swapchain_.extent();
  VkRenderingInfo rendering{
    .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
    .pNext = nullptr,
    .flags = 0,
    .renderArea{
      .offset{0, 0},
      .extent = extent,
    },
    .layerCount = 1,
    .viewMask = 0,
    .colorAttachmentCount = 1,
    .pColorAttachments = &color_attachment,
    .pDepthAttachment = nullptr,
    .pStencilAttachment = nullptr,
  };
  const VkCommandBuffer command_buffer = impl_.frames_[impl_.current_frame_].buffer;
  vkCmdBeginRendering(command_buffer, &rendering);

  const VkViewport viewport{
    .x = 0.0F,
    .y = 0.0F,
    .width = static_cast<float>(extent.width),
    .height = static_cast<float>(extent.height),
    .minDepth = 0.0F,
    .maxDepth = 1.0F,
  };
  const VkRect2D scissor{
    .offset{0, 0},
    .extent = extent,
  };
  vkCmdSetViewport(command_buffer, 0, 1, &viewport);
  vkCmdSetScissor(command_buffer, 0, 1, &scissor);

  pass_active_ = true;
  impl_.phase_ = Phase::PassActive;
}

void VulkanDevice::Impl::VulkanCmd::bind_pipeline(RPipelineHandle handle) {
  if (require_pass() != RErr::Ok) {
    return;
  }
  PipelineSlot* slot = nullptr;
  const RErr result = impl_.validate_slot(handle, ResourceKind::Pipeline, impl_.pipelines_, slot);
  if (result != RErr::Ok) {
    fail(result);
    return;
  }
  if (slot->format != impl_.swapchain_.format()) {
    fail(RErr::BadState);
    return;
  }
  if (bindings_.bind_pipeline(handle) != RErr::Ok) {
    fail(bindings_.error());
    return;
  }
  vkCmdBindPipeline(impl_.frames_[impl_.current_frame_].buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, slot->pipeline);
}

void VulkanDevice::Impl::VulkanCmd::bind_group(uint8_t group, RGroupHandle handle) {
  if (require_pass() != RErr::Ok) {
    return;
  }
  if (group != 0) {
    fail(RErr::BadState);
    return;
  }
  GroupSlot* slot = nullptr;
  const RErr result = impl_.validate_slot(handle, ResourceKind::Group, impl_.groups_, slot);
  if (result != RErr::Ok) {
    fail(result);
    return;
  }
  if (bindings_.bind_group(group, handle) != RErr::Ok) {
    fail(bindings_.error());
    return;
  }
  vkCmdBindDescriptorSets(impl_.frames_[impl_.current_frame_].buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
    impl_.pipeline_layout_, 0, 1, &slot->descriptor_set, 0, nullptr);
}

void VulkanDevice::Impl::VulkanCmd::bind_vertex(RBufferHandle handle) {
  if (require_pass() != RErr::Ok) {
    return;
  }
  BufferSlot* slot = nullptr;
  RErr result = impl_.validate_slot(handle, ResourceKind::Buffer, impl_.buffers_, slot);
  if (result == RErr::Ok && slot->use != RUse::Vertex) {
    result = RErr::BadState;
  }
  if (result != RErr::Ok) {
    fail(result);
    return;
  }
  if (bindings_.bind_vertex(handle) != RErr::Ok) {
    fail(bindings_.error());
    return;
  }
  const VkDeviceSize vertex_offset = 0;
  vkCmdBindVertexBuffers(impl_.frames_[impl_.current_frame_].buffer, 0, 1, &slot->buffer, &vertex_offset);
}

void VulkanDevice::Impl::VulkanCmd::bind_index(RBufferHandle handle) {
  if (require_pass() != RErr::Ok) {
    return;
  }
  BufferSlot* slot = nullptr;
  RErr result = impl_.validate_slot(handle, ResourceKind::Buffer, impl_.buffers_, slot);
  if (result == RErr::Ok && slot->use != RUse::Index) {
    result = RErr::BadState;
  }
  if (result != RErr::Ok) {
    fail(result);
    return;
  }
  if (bindings_.bind_index(handle) != RErr::Ok) {
    fail(bindings_.error());
    return;
  }
  vkCmdBindIndexBuffer(impl_.frames_[impl_.current_frame_].buffer, slot->buffer, 0, VK_INDEX_TYPE_UINT16);
}

void VulkanDevice::Impl::VulkanCmd::push_vertex_uniform(uint8_t slot, const void* data, size_t size) {
  if (require_pass() != RErr::Ok) {
    return;
  }
  if (slot != 0 || data == nullptr || size == 0 || size > PUSH_CONSTANT_SIZE) {
    fail(RErr::BadState);
    return;
  }
  vkCmdPushConstants(impl_.frames_[impl_.current_frame_].buffer, impl_.pipeline_layout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
    size, data);
}

void VulkanDevice::Impl::VulkanCmd::push_fragment_uniform(uint8_t slot, const void* data, size_t size) {
  if (require_pass() != RErr::Ok) {
    return;
  }
  if (slot != 0 || data == nullptr || size == 0 || size > PUSH_CONSTANT_SIZE) {
    fail(RErr::BadState);
    return;
  }
  vkCmdPushConstants(impl_.frames_[impl_.current_frame_].buffer, impl_.pipeline_layout_, VK_SHADER_STAGE_FRAGMENT_BIT,
    0, size, data);
}

void VulkanDevice::Impl::VulkanCmd::draw_indexed(uint32_t base, uint32_t count, uint32_t instances) {
  if (require_pass() != RErr::Ok) {
    return;
  }
  if (count == 0 || instances == 0) {
    fail(RErr::BadState);
    return;
  }
  const RErr draw_result = bindings_.validate_draw();
  if (draw_result != RErr::Ok) {
    fail(draw_result);
    return;
  }

  PipelineSlot* pipeline = nullptr;
  GroupSlot* group = nullptr;
  BufferSlot* vertex = nullptr;
  BufferSlot* index = nullptr;
  if (impl_.validate_slot(bindings_.pipeline(), ResourceKind::Pipeline, impl_.pipelines_, pipeline) != RErr::Ok ||
    impl_.validate_slot(bindings_.groups()[0], ResourceKind::Group, impl_.groups_, group) != RErr::Ok ||
    impl_.validate_slot(bindings_.vertex(), ResourceKind::Buffer, impl_.buffers_, vertex) != RErr::Ok ||
    impl_.validate_slot(bindings_.index(), ResourceKind::Buffer, impl_.buffers_, index) != RErr::Ok ||
    vertex->use != RUse::Vertex || index->use != RUse::Index || pipeline->format != impl_.swapchain_.format()) {
    fail(RErr::BadState);
    return;
  }
  (void)group;
  vkCmdDrawIndexed(impl_.frames_[impl_.current_frame_].buffer, count, instances, base, 0, 0);
}

void VulkanDevice::Impl::VulkanCmd::end_pass() {
  if (require_pass() != RErr::Ok) {
    return;
  }
  VkImageMemoryBarrier2 barrier =
    make_color_barrier(impl_.swapchain_.current_image(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
      VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0);
  VkDependencyInfo dependency{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .pNext = nullptr,
    .dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT,
    .memoryBarrierCount = 0,
    .pMemoryBarriers = nullptr,
    .bufferMemoryBarrierCount = 0,
    .pBufferMemoryBarriers = nullptr,
    .imageMemoryBarrierCount = 1,
    .pImageMemoryBarriers = &barrier,
  };
  const VkCommandBuffer command_buffer = impl_.frames_[impl_.current_frame_].buffer;
  vkCmdEndRendering(command_buffer);
  vkCmdPipelineBarrier2(command_buffer, &dependency);
  pass_active_ = false;
  impl_.phase_ = Phase::PassEnded;
}

RErr VulkanDevice::Impl::state_error() const {
  if (shutdown_started_) {
    return RErr::BadState;
  }
  if (context_.is_lost()) {
    return RErr::DeviceLost;
  }
  if (pending_error_ != RErr::Ok) {
    return pending_error_;
  }
  if (!context_.is_initialized()) {
    return RErr::BadState;
  }
  return RErr::Ok;
}

bool VulkanDevice::Impl::is_active(const VulkanCmd* cmd) const {
  return current_frame_ < commands_.size() && cmd == &commands_[current_frame_];
}

void VulkanDevice::Impl::reset_cmd(VulkanCmd& cmd) {
  cmd.bindings_.reset();
  cmd.error_ = RErr::Ok;
  cmd.pass_active_ = false;
}

void VulkanDevice::Impl::increment_swapchain_generation() {
  swapchain_generation_ = swapchain_generation_ == std::numeric_limits<uint16_t>::max()
    ? 1
    : static_cast<uint16_t>(swapchain_generation_ + 1);
}

template <typename Slot>
RErr VulkanDevice::Impl::validate_slot(RResourceHandle handle, ResourceKind kind, const std::vector<Slot>& slots,
  const Slot*& out) const {
  (void)kind;
  out = nullptr;
  if (handles_.validate(handle) != RErr::Ok) {
    return RErr::BadHandle;
  }
  const size_t index = static_cast<size_t>(handle.raw & 0xffffu);
  if (index >= slots.size() || slots[index].handle.raw != handle.raw) {
    return RErr::BadHandle;
  }
  out = &slots[index];
  return RErr::Ok;
}

template <typename Slot>
RErr VulkanDevice::Impl::validate_slot(RResourceHandle handle, ResourceKind kind, std::vector<Slot>& slots,
  Slot*& out) {
  const Slot* const_slot = nullptr;
  const RErr result = validate_slot(handle, kind, static_cast<const std::vector<Slot>&>(slots), const_slot);
  out = const_cast<Slot*>(const_slot);
  return result;
}

template <typename Slot> bool VulkanDevice::Impl::ensure_slot(std::vector<Slot>& slots, size_t index) {
  try {
    slots.resize(index + 1);
    return true;
  } catch (const std::bad_alloc&) {
    return false;
  }
}

VulkanDevice::Impl::NativeResource VulkanDevice::Impl::take_buffer(BufferSlot& slot) {
  NativeResource resource{};
  resource.handle = slot.handle;
  resource.kind = ResourceKind::Buffer;
  resource.buffer = slot.buffer;
  resource.allocation = slot.allocation;
  slot = {};
  return resource;
}

VulkanDevice::Impl::NativeResource VulkanDevice::Impl::take_shader(ShaderSlot& slot) {
  NativeResource resource{};
  resource.handle = slot.handle;
  resource.kind = ResourceKind::Shader;
  resource.shader_module = slot.module;
  slot = {};
  return resource;
}

VulkanDevice::Impl::NativeResource VulkanDevice::Impl::take_pipeline(PipelineSlot& slot) {
  NativeResource resource{};
  resource.handle = slot.handle;
  resource.kind = ResourceKind::Pipeline;
  resource.pipeline = slot.pipeline;
  slot = {};
  return resource;
}

VulkanDevice::Impl::NativeResource VulkanDevice::Impl::take_group(GroupSlot& slot) {
  NativeResource resource{};
  resource.handle = slot.handle;
  resource.kind = ResourceKind::Group;
  resource.descriptor_set = slot.descriptor_set;
  slot = {};
  return resource;
}

void VulkanDevice::Impl::defer_destroy(NativeResource resource) {
  const bool command_active = phase_ == Phase::CmdAcquired || phase_ == Phase::SwapchainAcquired ||
    phase_ == Phase::PassActive || phase_ == Phase::PassEnded;
  const uint32_t frame_index =
    command_active ? current_frame_ : (last_submitted_frame_ == INVALID_FRAME_INDEX ? 0 : last_submitted_frame_);
  frames_[frame_index].retired.push_back(std::move(resource));
}

void VulkanDevice::Impl::destroy_native(const NativeResource& resource) {
  if (context_.device == VK_NULL_HANDLE) {
    return;
  }
  switch (resource.kind) {
  case ResourceKind::Buffer:
    if (resource.buffer != VK_NULL_HANDLE && resource.allocation != VK_NULL_HANDLE &&
      context_.allocator != VK_NULL_HANDLE) {
      vmaDestroyBuffer(context_.allocator, resource.buffer, resource.allocation);
    }
    break;
  case ResourceKind::Shader:
    if (resource.shader_module != VK_NULL_HANDLE) {
      vkDestroyShaderModule(context_.device, resource.shader_module, nullptr);
    }
    break;
  case ResourceKind::Pipeline:
    if (resource.pipeline != VK_NULL_HANDLE) {
      vkDestroyPipeline(context_.device, resource.pipeline, nullptr);
    }
    break;
  case ResourceKind::Group:
    if (resource.descriptor_set != VK_NULL_HANDLE && descriptor_pool_ != VK_NULL_HANDLE) {
      (void)vkFreeDescriptorSets(context_.device, descriptor_pool_, 1, &resource.descriptor_set);
    }
    break;
  }
  (void)handles_.reclaim(resource.handle);
}

void VulkanDevice::Impl::drain_frame(uint32_t frame_index) {
  Frame& frame = frames_[frame_index];
  for (const NativeResource& resource : frame.retired) {
    destroy_native(resource);
  }
  frame.retired.clear();
}

RErr VulkanDevice::Impl::wait_and_drain_frame(uint32_t frame_index) {
  Frame& frame = frames_[frame_index];
  if (frame.fence == VK_NULL_HANDLE || frame.fence_dirty) {
    pending_error_ = RErr::BadState;
    return pending_error_;
  }
  const VkResult result = vkWaitForFences(context_.device, 1, &frame.fence, VK_TRUE, UINT64_MAX);
  if (result != VK_SUCCESS) {
    pending_error_ = map_vk_result(context_, result);
    return pending_error_;
  }
  drain_frame(frame_index);
  return RErr::Ok;
}

void VulkanDevice::Impl::drain_live_resources() {
  for (BufferSlot& slot : buffers_) {
    if (!slot.handle) {
      continue;
    }
    const RBufferHandle handle = slot.handle;
    NativeResource resource = take_buffer(slot);
    if (handles_.retire(handle) == RErr::Ok) {
      destroy_native(resource);
    }
  }
  for (ShaderSlot& slot : shaders_) {
    if (!slot.handle) {
      continue;
    }
    const RShaderHandle handle = slot.handle;
    NativeResource resource = take_shader(slot);
    if (handles_.retire(handle) == RErr::Ok) {
      destroy_native(resource);
    }
  }
  for (PipelineSlot& slot : pipelines_) {
    if (!slot.handle) {
      continue;
    }
    const RPipelineHandle handle = slot.handle;
    NativeResource resource = take_pipeline(slot);
    if (handles_.retire(handle) == RErr::Ok) {
      destroy_native(resource);
    }
  }
  for (GroupSlot& slot : groups_) {
    if (!slot.handle) {
      continue;
    }
    const RGroupHandle handle = slot.handle;
    NativeResource resource = take_group(slot);
    if (handles_.retire(handle) == RErr::Ok) {
      destroy_native(resource);
    }
  }
}

RErr VulkanDevice::Impl::create_fixed_descriptor_resources() {
  VkDescriptorSetLayoutBinding binding{
    .binding = 0,
    .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
    .descriptorCount = 1,
    .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
    .pImmutableSamplers = nullptr,
  };
  VkDescriptorSetLayoutCreateInfo layout_info{
    .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .bindingCount = 1,
    .pBindings = &binding,
  };
  VkResult result = vkCreateDescriptorSetLayout(context_.device, &layout_info, nullptr, &descriptor_set_layout_);
  if (result != VK_SUCCESS) {
    return map_vk_result(context_, result);
  }

  const VkPushConstantRange push_range{
    .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
    .offset = 0,
    .size = PUSH_CONSTANT_SIZE,
  };
  VkPipelineLayoutCreateInfo pipeline_layout_info{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .setLayoutCount = 1,
    .pSetLayouts = &descriptor_set_layout_,
    .pushConstantRangeCount = 1,
    .pPushConstantRanges = &push_range,
  };
  result = vkCreatePipelineLayout(context_.device, &pipeline_layout_info, nullptr, &pipeline_layout_);
  if (result != VK_SUCCESS) {
    return map_vk_result(context_, result);
  }

  const VkDescriptorPoolSize pool_size{
    .type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
    .descriptorCount = DESCRIPTOR_SET_COUNT,
  };
  VkDescriptorPoolCreateInfo pool_info{
    .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
    .pNext = nullptr,
    .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
    .maxSets = DESCRIPTOR_SET_COUNT,
    .poolSizeCount = 1,
    .pPoolSizes = &pool_size,
  };
  result = vkCreateDescriptorPool(context_.device, &pool_info, nullptr, &descriptor_pool_);
  return result == VK_SUCCESS ? RErr::Ok : map_vk_result(context_, result);
}

RErr VulkanDevice::Impl::create_upload_resources() {
  VkCommandPoolCreateInfo pool_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
    .pNext = nullptr,
    .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
    .queueFamilyIndex = context_.queue_family,
  };
  VkResult result = vkCreateCommandPool(context_.device, &pool_info, nullptr, &upload_.pool);
  if (result != VK_SUCCESS) {
    return map_vk_result(context_, result);
  }
  VkCommandBufferAllocateInfo allocate_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
    .pNext = nullptr,
    .commandPool = upload_.pool,
    .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
    .commandBufferCount = 1,
  };
  result = vkAllocateCommandBuffers(context_.device, &allocate_info, &upload_.buffer);
  if (result != VK_SUCCESS) {
    return map_vk_result(context_, result);
  }
  VkFenceCreateInfo fence_info{
    .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
    .pNext = nullptr,
    .flags = VK_FENCE_CREATE_SIGNALED_BIT,
  };
  result = vkCreateFence(context_.device, &fence_info, nullptr, &upload_.fence);
  return result == VK_SUCCESS ? RErr::Ok : map_vk_result(context_, result);
}

RErr VulkanDevice::Impl::create_frame_resources() {
  const VkSemaphoreCreateInfo semaphore_info{
    .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
  };
  const VkFenceCreateInfo fence_info{
    .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
    .pNext = nullptr,
    .flags = VK_FENCE_CREATE_SIGNALED_BIT,
  };
  VkCommandPoolCreateInfo pool_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
    .pNext = nullptr,
    .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
    .queueFamilyIndex = context_.queue_family,
  };
  for (Frame& frame : frames_) {
    VkResult result = vkCreateFence(context_.device, &fence_info, nullptr, &frame.fence);
    if (result != VK_SUCCESS) {
      return map_vk_result(context_, result);
    }
    result = vkCreateSemaphore(context_.device, &semaphore_info, nullptr, &frame.acquire_semaphore);
    if (result != VK_SUCCESS) {
      return map_vk_result(context_, result);
    }
    result = vkCreateCommandPool(context_.device, &pool_info, nullptr, &frame.pool);
    if (result != VK_SUCCESS) {
      return map_vk_result(context_, result);
    }
    VkCommandBufferAllocateInfo allocate_info{
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .pNext = nullptr,
      .commandPool = frame.pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1,
    };
    result = vkAllocateCommandBuffers(context_.device, &allocate_info, &frame.buffer);
    if (result != VK_SUCCESS) {
      return map_vk_result(context_, result);
    }
  }
  return RErr::Ok;
}

RErr VulkanDevice::Impl::recreate_dirty_frame_sync() {
  const VkSemaphoreCreateInfo semaphore_info{
    .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
  };
  const VkFenceCreateInfo fence_info{
    .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
    .pNext = nullptr,
    .flags = VK_FENCE_CREATE_SIGNALED_BIT,
  };
  for (Frame& frame : frames_) {
    if (frame.fence_dirty) {
      if (frame.fence != VK_NULL_HANDLE) {
        vkDestroyFence(context_.device, frame.fence, nullptr);
        frame.fence = VK_NULL_HANDLE;
      }
      const VkResult result = vkCreateFence(context_.device, &fence_info, nullptr, &frame.fence);
      if (result != VK_SUCCESS) {
        return map_vk_result(context_, result);
      }
      frame.fence_dirty = false;
    }
    if (frame.acquire_semaphore_dirty) {
      if (frame.acquire_semaphore != VK_NULL_HANDLE) {
        vkDestroySemaphore(context_.device, frame.acquire_semaphore, nullptr);
        frame.acquire_semaphore = VK_NULL_HANDLE;
      }
      const VkResult result = vkCreateSemaphore(context_.device, &semaphore_info, nullptr, &frame.acquire_semaphore);
      if (result != VK_SUCCESS) {
        return map_vk_result(context_, result);
      }
      frame.acquire_semaphore_dirty = false;
    }
  }
  return RErr::Ok;
}

RErr VulkanDevice::Impl::recreate_upload_fence() {
  if (upload_.fence != VK_NULL_HANDLE) {
    vkDestroyFence(context_.device, upload_.fence, nullptr);
    upload_.fence = VK_NULL_HANDLE;
  }
  const VkFenceCreateInfo fence_info{
    .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
    .pNext = nullptr,
    .flags = VK_FENCE_CREATE_SIGNALED_BIT,
  };
  return map_vk_result(context_, vkCreateFence(context_.device, &fence_info, nullptr, &upload_.fence));
}

RErr VulkanDevice::Impl::init(void* sdl_window) {
  if (shutdown_started_ || context_.is_initialized()) {
    return RErr::BadState;
  }
  RErr result = context_.init(static_cast<SDL_Window*>(sdl_window));
  if (result != RErr::Ok) {
    shutdown();
    device_state_ = RDeviceState::Failed;
    return result;
  }
  result = create_fixed_descriptor_resources();
  if (result == RErr::Ok) {
    result = create_upload_resources();
  }
  if (result == RErr::Ok) {
    result = create_frame_resources();
  }
  if (result == RErr::Ok) {
    result = swapchain_.create();
  }
  if (result != RErr::Ok) {
    shutdown();
    device_state_ = RDeviceState::Failed;
    return result;
  }
  swapchain_generation_ = 1;
  pending_error_ = RErr::Ok;
  device_state_ = RDeviceState::Ready;
  return RErr::Ok;
}

void VulkanDevice::Impl::shutdown() {
  if (shutdown_complete_) {
    device_state_ = RDeviceState::Idle;
    return;
  }
  shutdown_started_ = true;
  device_state_ = RDeviceState::Idle;
  phase_ = Phase::Idle;
  acquired_handle_ = {};
  submitted_image_index_ = INVALID_IMAGE_INDEX;

  if (context_.device != VK_NULL_HANDLE && !context_.is_lost()) {
    const VkResult result = vkDeviceWaitIdle(context_.device);
    if (result == VK_ERROR_DEVICE_LOST) {
      context_.mark_device_lost();
    }
  }

  for (uint32_t frame_index = 0; frame_index < frames_.size(); ++frame_index) {
    drain_frame(frame_index);
  }
  drain_live_resources();

  if (context_.device != VK_NULL_HANDLE) {
    if (upload_.pool != VK_NULL_HANDLE) {
      vkDestroyCommandPool(context_.device, upload_.pool, nullptr);
      upload_.pool = VK_NULL_HANDLE;
    }
    if (upload_.fence != VK_NULL_HANDLE) {
      vkDestroyFence(context_.device, upload_.fence, nullptr);
      upload_.fence = VK_NULL_HANDLE;
    }
    upload_.buffer = VK_NULL_HANDLE;

    for (Frame& frame : frames_) {
      if (frame.pool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(context_.device, frame.pool, nullptr);
        frame.pool = VK_NULL_HANDLE;
      }
      if (frame.fence != VK_NULL_HANDLE) {
        vkDestroyFence(context_.device, frame.fence, nullptr);
        frame.fence = VK_NULL_HANDLE;
      }
      if (frame.acquire_semaphore != VK_NULL_HANDLE) {
        vkDestroySemaphore(context_.device, frame.acquire_semaphore, nullptr);
        frame.acquire_semaphore = VK_NULL_HANDLE;
      }
      frame.buffer = VK_NULL_HANDLE;
      frame.retired.clear();
    }

    if (descriptor_pool_ != VK_NULL_HANDLE) {
      vkDestroyDescriptorPool(context_.device, descriptor_pool_, nullptr);
      descriptor_pool_ = VK_NULL_HANDLE;
    }
    if (descriptor_set_layout_ != VK_NULL_HANDLE) {
      vkDestroyDescriptorSetLayout(context_.device, descriptor_set_layout_, nullptr);
      descriptor_set_layout_ = VK_NULL_HANDLE;
    }
    if (pipeline_layout_ != VK_NULL_HANDLE) {
      vkDestroyPipelineLayout(context_.device, pipeline_layout_, nullptr);
      pipeline_layout_ = VK_NULL_HANDLE;
    }
  }

  swapchain_.shutdown();
  context_.shutdown();
  buffers_.clear();
  shaders_.clear();
  pipelines_.clear();
  groups_.clear();
  pending_error_ = RErr::BadState;
  swapchain_recreate_pending_ = false;
  shutdown_complete_ = true;
}

RErr VulkanDevice::Impl::resize(uint32_t width, uint32_t height) {
  if (shutdown_started_) {
    return RErr::BadState;
  }
  if (context_.is_lost()) {
    pending_error_ = RErr::DeviceLost;
    return pending_error_;
  }
  if (!context_.is_initialized() || phase_ != Phase::Idle) {
    return RErr::BadState;
  }

  if (width == 0 || height == 0) {
    const RErr result = swapchain_.resize(0, 0);
    if (result == RErr::Ok) {
      pending_error_ = RErr::Ok;
      swapchain_recreate_pending_ = false;
      acquired_handle_ = {};
      increment_swapchain_generation();
    } else {
      pending_error_ = result;
    }
    return result;
  }

  RErr result = swapchain_.resize(width, height);
  if (result == RErr::Ok) {
    result = recreate_dirty_frame_sync();
  }
  if (result != RErr::Ok) {
    pending_error_ = result;
    return result;
  }

  pending_error_ = RErr::Ok;
  swapchain_recreate_pending_ = false;
  acquired_handle_ = {};
  submitted_image_index_ = INVALID_IMAGE_INDEX;
  increment_swapchain_generation();
  return RErr::Ok;
}

RBufferHandle VulkanDevice::Impl::create_buffer(const RBufferDesc& desc) {
  if (state_error() != RErr::Ok || desc.size == 0 || desc.size > std::numeric_limits<VkDeviceSize>::max() ||
    (desc.use != RUse::Vertex && desc.use != RUse::Index && desc.use != RUse::Uniform)) {
    return {};
  }
  const VkDeviceSize allocation_size = align_up(static_cast<VkDeviceSize>(desc.size), BUFFER_COPY_ALIGNMENT);
  if (allocation_size == 0) {
    return {};
  }

  VkBufferUsageFlags usage =
    desc.host_visible ? 0 : VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  if (desc.use == RUse::Vertex) {
    usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
  } else if (desc.use == RUse::Index) {
    usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
  } else {
    usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
  }

  VkBufferCreateInfo buffer_info{
    .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .size = allocation_size,
    .usage = usage,
    .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    .queueFamilyIndexCount = 0,
    .pQueueFamilyIndices = nullptr,
  };
  VmaAllocationCreateInfo allocation_info{};
  allocation_info.usage = desc.host_visible ? VMA_MEMORY_USAGE_UNKNOWN : VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  if (desc.host_visible) {
    allocation_info.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    allocation_info.preferredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    allocation_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  }

  VkBuffer buffer = VK_NULL_HANDLE;
  VmaAllocation allocation = VK_NULL_HANDLE;
  VmaAllocationInfo mapped_info{};
  const VkResult result =
    vmaCreateBuffer(context_.allocator, &buffer_info, &allocation_info, &buffer, &allocation, &mapped_info);
  if (result != VK_SUCCESS) {
    (void)map_vk_result(context_, result);
    return {};
  }

  const RBufferHandle handle = handles_.allocate<RBufferTag>();
  if (!handle) {
    vmaDestroyBuffer(context_.allocator, buffer, allocation);
    return {};
  }
  const size_t index = static_cast<size_t>(handle.raw & 0xffffu);
  if (!ensure_slot(buffers_, index)) {
    vmaDestroyBuffer(context_.allocator, buffer, allocation);
    (void)handles_.retire(handle);
    (void)handles_.reclaim(handle);
    return {};
  }

  BufferSlot& slot = buffers_[index];
  slot.handle = handle;
  slot.buffer = buffer;
  slot.allocation = allocation;
  slot.allocation_size = allocation_size;
  slot.size = desc.size;
  slot.use = desc.use;
  slot.host_visible = desc.host_visible;
  slot.mapped = mapped_info.pMappedData;
  if (desc.host_visible) {
    VkMemoryPropertyFlags memory_flags = 0;
    (void)vmaGetAllocationMemoryProperties(context_.allocator, allocation, &memory_flags);
    slot.host_coherent = (memory_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
  }
  return handle;
}

RShaderHandle VulkanDevice::Impl::create_shader(const RShaderBlob& blob, const RShaderLayout& layout) {
  if (state_error() != RErr::Ok || blob.vs_entry == nullptr || blob.fs_entry == nullptr || blob.vs_entry[0] == '\0' ||
    blob.fs_entry[0] == '\0' || layout.groups[0].slot_count != 0 || layout.groups[1].slot_count != 0 ||
    !validate_combined_spv(blob)) {
    return {};
  }

  std::string vertex_entry;
  std::string fragment_entry;
  try {
    vertex_entry.assign(blob.vs_entry);
    fragment_entry.assign(blob.fs_entry);
  } catch (const std::bad_alloc&) {
    return {};
  }

  VkShaderModuleCreateInfo module_info{
    .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .codeSize = blob.spv_size,
    .pCode = reinterpret_cast<const uint32_t*>(blob.spv),
  };
  VkShaderModule module = VK_NULL_HANDLE;
  const VkResult result = vkCreateShaderModule(context_.device, &module_info, nullptr, &module);
  if (result != VK_SUCCESS) {
    (void)map_vk_result(context_, result);
    return {};
  }
  const RShaderHandle handle = handles_.allocate<RShaderTag>();
  if (!handle) {
    vkDestroyShaderModule(context_.device, module, nullptr);
    return {};
  }
  const size_t index = static_cast<size_t>(handle.raw & 0xffffu);
  if (!ensure_slot(shaders_, index)) {
    vkDestroyShaderModule(context_.device, module, nullptr);
    (void)handles_.retire(handle);
    (void)handles_.reclaim(handle);
    return {};
  }
  ShaderSlot& slot = shaders_[index];
  slot.handle = handle;
  slot.module = module;
  slot.vertex_entry = std::move(vertex_entry);
  slot.fragment_entry = std::move(fragment_entry);
  slot.layout = layout;
  return handle;
}

RPipelineHandle VulkanDevice::Impl::create_pipeline(const RPipelineDesc& desc) {
  if (state_error() != RErr::Ok || desc.attr_count == 0 ||
    desc.attr_count > sizeof(desc.attrs) / sizeof(desc.attrs[0]) || desc.stride == 0 || desc.depth_test ||
    desc.depth_write || desc.blend || desc.cull > 2) {
    return {};
  }
  const VkFormat color_format = swapchain_.format();
  if (color_format == VK_FORMAT_UNDEFINED) {
    return {};
  }
  ShaderSlot* shader = nullptr;
  if (validate_slot(desc.shader, ResourceKind::Shader, shaders_, shader) != RErr::Ok) {
    return {};
  }

  VkFormatProperties format_properties{};
  vkGetPhysicalDeviceFormatProperties(context_.physical_device, color_format, &format_properties);
  if ((format_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) == 0) {
    return {};
  }

  constexpr std::array<VkFormat, 4> attribute_formats{{
    VK_FORMAT_R32_SFLOAT,
    VK_FORMAT_R32G32_SFLOAT,
    VK_FORMAT_R32G32B32_SFLOAT,
    VK_FORMAT_R32G32B32A32_SFLOAT,
  }};
  std::array<VkVertexInputAttributeDescription, 8> attributes{};
  std::array<bool, 8> used_locations{};
  uint32_t packed_offset = 0;
  for (uint32_t index = 0; index < desc.attr_count; ++index) {
    const RVertexAttr& attr = desc.attrs[index];
    if (attr.slot >= attributes.size() || attr.fmt >= attribute_formats.size() || used_locations[attr.slot]) {
      return {};
    }
    const uint32_t attribute_size = (static_cast<uint32_t>(attr.fmt) + 1u) * sizeof(float);
    if (packed_offset > std::numeric_limits<uint32_t>::max() - attribute_size) {
      return {};
    }
    used_locations[attr.slot] = true;
    attributes[index] = {
      .location = attr.slot,
      .binding = 0,
      .format = attribute_formats[attr.fmt],
      .offset = packed_offset,
    };
    packed_offset += attribute_size;
  }
  if (desc.stride < packed_offset) {
    return {};
  }

  VkVertexInputBindingDescription binding{
    .binding = 0,
    .stride = desc.stride,
    .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
  };
  VkPipelineVertexInputStateCreateInfo vertex_input{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .vertexBindingDescriptionCount = 1,
    .pVertexBindingDescriptions = &binding,
    .vertexAttributeDescriptionCount = desc.attr_count,
    .pVertexAttributeDescriptions = attributes.data(),
  };
  VkPipelineInputAssemblyStateCreateInfo input_assembly{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    .primitiveRestartEnable = VK_FALSE,
  };
  const std::array<VkDynamicState, 2> dynamic_states{{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR}};
  VkPipelineViewportStateCreateInfo viewport_state{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .viewportCount = 1,
    .pViewports = nullptr,
    .scissorCount = 1,
    .pScissors = nullptr,
  };
  VkPipelineDynamicStateCreateInfo dynamic_state{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .dynamicStateCount = static_cast<uint32_t>(dynamic_states.size()),
    .pDynamicStates = dynamic_states.data(),
  };
  VkPipelineRasterizationStateCreateInfo rasterization{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .depthClampEnable = VK_FALSE,
    .rasterizerDiscardEnable = VK_FALSE,
    .polygonMode = VK_POLYGON_MODE_FILL,
    .cullMode = desc.double_sided || desc.cull == 0 ? VK_CULL_MODE_NONE
      : desc.cull == 1                              ? VK_CULL_MODE_FRONT_BIT
                                                    : VK_CULL_MODE_BACK_BIT,
    .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
    .depthBiasEnable = VK_FALSE,
    .depthBiasConstantFactor = 0.0F,
    .depthBiasClamp = 0.0F,
    .depthBiasSlopeFactor = 0.0F,
    .lineWidth = 1.0F,
  };
  VkPipelineMultisampleStateCreateInfo multisample{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    .sampleShadingEnable = VK_FALSE,
    .minSampleShading = 0.0F,
    .pSampleMask = nullptr,
    .alphaToCoverageEnable = VK_FALSE,
    .alphaToOneEnable = VK_FALSE,
  };
  const VkPipelineColorBlendAttachmentState blend_attachment{
    .blendEnable = VK_FALSE,
    .srcColorBlendFactor = VK_BLEND_FACTOR_ZERO,
    .dstColorBlendFactor = VK_BLEND_FACTOR_ZERO,
    .colorBlendOp = VK_BLEND_OP_ADD,
    .srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
    .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
    .alphaBlendOp = VK_BLEND_OP_ADD,
    .colorWriteMask =
      VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
  };
  VkPipelineColorBlendStateCreateInfo color_blend{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .logicOpEnable = VK_FALSE,
    .logicOp = VK_LOGIC_OP_NO_OP,
    .attachmentCount = 1,
    .pAttachments = &blend_attachment,
    .blendConstants{0.0F, 0.0F, 0.0F, 0.0F},
  };
  VkPipelineRenderingCreateInfo rendering{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
    .pNext = nullptr,
    .viewMask = 0,
    .colorAttachmentCount = 1,
    .pColorAttachmentFormats = &color_format,
    .depthAttachmentFormat = VK_FORMAT_UNDEFINED,
    .stencilAttachmentFormat = VK_FORMAT_UNDEFINED,
  };
  const std::array<VkPipelineShaderStageCreateInfo, 2> stages{{
    {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .pNext = nullptr,
      .flags = 0,
      .stage = VK_SHADER_STAGE_VERTEX_BIT,
      .module = shader->module,
      .pName = shader->vertex_entry.c_str(),
      .pSpecializationInfo = nullptr,
    },
    {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .pNext = nullptr,
      .flags = 0,
      .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
      .module = shader->module,
      .pName = shader->fragment_entry.c_str(),
      .pSpecializationInfo = nullptr,
    },
  }};
  VkGraphicsPipelineCreateInfo pipeline_info{
    .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
    .pNext = &rendering,
    .flags = 0,
    .stageCount = static_cast<uint32_t>(stages.size()),
    .pStages = stages.data(),
    .pVertexInputState = &vertex_input,
    .pInputAssemblyState = &input_assembly,
    .pTessellationState = nullptr,
    .pViewportState = &viewport_state,
    .pRasterizationState = &rasterization,
    .pMultisampleState = &multisample,
    .pDepthStencilState = nullptr,
    .pColorBlendState = &color_blend,
    .pDynamicState = &dynamic_state,
    .layout = pipeline_layout_,
    .renderPass = VK_NULL_HANDLE,
    .subpass = 0,
    .basePipelineHandle = VK_NULL_HANDLE,
    .basePipelineIndex = -1,
  };
  VkPipeline pipeline = VK_NULL_HANDLE;
  const VkResult result =
    vkCreateGraphicsPipelines(context_.device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipeline);
  if (result != VK_SUCCESS) {
    (void)map_vk_result(context_, result);
    return {};
  }
  const RPipelineHandle handle = handles_.allocate<RPipelineTag>();
  if (!handle) {
    vkDestroyPipeline(context_.device, pipeline, nullptr);
    return {};
  }
  const size_t index = static_cast<size_t>(handle.raw & 0xffffu);
  if (!ensure_slot(pipelines_, index)) {
    vkDestroyPipeline(context_.device, pipeline, nullptr);
    (void)handles_.retire(handle);
    (void)handles_.reclaim(handle);
    return {};
  }
  PipelineSlot& slot = pipelines_[index];
  slot.handle = handle;
  slot.pipeline = pipeline;
  slot.format = color_format;
  slot.shader = desc.shader;
  return handle;
}

RGroupHandle VulkanDevice::Impl::create_group(uint8_t group, const RGroupResource* res, size_t n) {
  if (state_error() != RErr::Ok || group != 0 || res == nullptr || n != 1 || descriptor_pool_ == VK_NULL_HANDLE) {
    return {};
  }
  BufferSlot* buffer = nullptr;
  if (validate_slot(RResourceHandle(res[0].raw), ResourceKind::Buffer, buffers_, buffer) != RErr::Ok ||
    buffer->use != RUse::Uniform) {
    return {};
  }

  VkDescriptorSetAllocateInfo allocate_info{
    .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
    .pNext = nullptr,
    .descriptorPool = descriptor_pool_,
    .descriptorSetCount = 1,
    .pSetLayouts = &descriptor_set_layout_,
  };
  VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
  VkResult result = vkAllocateDescriptorSets(context_.device, &allocate_info, &descriptor_set);
  if (result != VK_SUCCESS) {
    (void)map_vk_result(context_, result);
    return {};
  }
  const VkDescriptorBufferInfo buffer_info{
    .buffer = buffer->buffer,
    .offset = 0,
    .range = static_cast<VkDeviceSize>(buffer->size),
  };
  VkWriteDescriptorSet write{
    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
    .pNext = nullptr,
    .dstSet = descriptor_set,
    .dstBinding = 0,
    .dstArrayElement = 0,
    .descriptorCount = 1,
    .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
    .pImageInfo = nullptr,
    .pBufferInfo = &buffer_info,
    .pTexelBufferView = nullptr,
  };
  vkUpdateDescriptorSets(context_.device, 1, &write, 0, nullptr);

  const RGroupHandle handle = handles_.allocate<RGroupTag>();
  if (!handle) {
    (void)vkFreeDescriptorSets(context_.device, descriptor_pool_, 1, &descriptor_set);
    return {};
  }
  const size_t index = static_cast<size_t>(handle.raw & 0xffffu);
  if (!ensure_slot(groups_, index)) {
    (void)vkFreeDescriptorSets(context_.device, descriptor_pool_, 1, &descriptor_set);
    (void)handles_.retire(handle);
    (void)handles_.reclaim(handle);
    return {};
  }
  GroupSlot& slot = groups_[index];
  slot.handle = handle;
  slot.descriptor_set = descriptor_set;
  slot.uniform_buffer = RBufferHandle{res[0].raw};
  return handle;
}

RErr VulkanDevice::Impl::upload_device_local(BufferSlot& dst, size_t off, const void* data, size_t size) {
  if (upload_.pool == VK_NULL_HANDLE || upload_.buffer == VK_NULL_HANDLE || upload_.fence == VK_NULL_HANDLE) {
    return RErr::BadState;
  }
  VkResult result = vkWaitForFences(context_.device, 1, &upload_.fence, VK_TRUE, UINT64_MAX);
  if (result != VK_SUCCESS) {
    pending_error_ = map_vk_result(context_, result);
    return pending_error_;
  }

  const size_t prefix = off % BUFFER_COPY_ALIGNMENT;
  const size_t aligned_offset = off - prefix;
  const size_t padded_size =
    align_up(static_cast<VkDeviceSize>(prefix) + static_cast<VkDeviceSize>(size), BUFFER_COPY_ALIGNMENT);
  if (padded_size == 0 || aligned_offset > dst.allocation_size ||
    padded_size > dst.allocation_size - static_cast<VkDeviceSize>(aligned_offset)) {
    return RErr::BadState;
  }
  const bool needs_readback =
    prefix != 0 || padded_size != static_cast<VkDeviceSize>(prefix) + static_cast<VkDeviceSize>(size);

  VkBufferCreateInfo staging_info{
    .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .size = padded_size,
    .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
    .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    .queueFamilyIndexCount = 0,
    .pQueueFamilyIndices = nullptr,
  };
  VmaAllocationCreateInfo staging_allocation_info{};
  staging_allocation_info.usage = VMA_MEMORY_USAGE_UNKNOWN;
  staging_allocation_info.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
  staging_allocation_info.preferredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  staging_allocation_info.flags =
    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VkBuffer staging_buffer = VK_NULL_HANDLE;
  VmaAllocation staging_allocation = VK_NULL_HANDLE;
  VmaAllocationInfo staging_mapped_info{};
  result = vmaCreateBuffer(context_.allocator, &staging_info, &staging_allocation_info, &staging_buffer,
    &staging_allocation, &staging_mapped_info);
  if (result != VK_SUCCESS) {
    return map_vk_result(context_, result);
  }
  if (staging_mapped_info.pMappedData == nullptr) {
    vmaDestroyBuffer(context_.allocator, staging_buffer, staging_allocation);
    return RErr::BadState;
  }

  auto destroy_staging = [&]() { vmaDestroyBuffer(context_.allocator, staging_buffer, staging_allocation); };
  auto begin_upload_commands = [&]() -> RErr {
    VkResult begin_result = vkResetCommandBuffer(upload_.buffer, 0);
    if (begin_result != VK_SUCCESS) {
      return map_vk_result(context_, begin_result);
    }
    const VkCommandBufferBeginInfo begin_info{
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .pNext = nullptr,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
      .pInheritanceInfo = nullptr,
    };
    begin_result = vkBeginCommandBuffer(upload_.buffer, &begin_info);
    return begin_result == VK_SUCCESS ? RErr::Ok : map_vk_result(context_, begin_result);
  };
  auto submit_upload_commands = [&]() -> RErr {
    VkResult submit_result = vkEndCommandBuffer(upload_.buffer);
    if (submit_result != VK_SUCCESS) {
      return map_vk_result(context_, submit_result);
    }
    submit_result = vkResetFences(context_.device, 1, &upload_.fence);
    if (submit_result != VK_SUCCESS) {
      pending_error_ = map_vk_result(context_, submit_result);
      if (!context_.is_lost()) {
        (void)recreate_upload_fence();
      }
      return pending_error_;
    }
    const VkSubmitInfo submit_info{
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .pNext = nullptr,
      .waitSemaphoreCount = 0,
      .pWaitSemaphores = nullptr,
      .pWaitDstStageMask = nullptr,
      .commandBufferCount = 1,
      .pCommandBuffers = &upload_.buffer,
      .signalSemaphoreCount = 0,
      .pSignalSemaphores = nullptr,
    };
    submit_result = vkQueueSubmit(context_.queue, 1, &submit_info, upload_.fence);
    if (submit_result != VK_SUCCESS) {
      pending_error_ = map_vk_result(context_, submit_result);
      if (!context_.is_lost()) {
        (void)recreate_upload_fence();
      }
      return pending_error_;
    }
    submit_result = vkWaitForFences(context_.device, 1, &upload_.fence, VK_TRUE, UINT64_MAX);
    if (submit_result != VK_SUCCESS) {
      pending_error_ = map_vk_result(context_, submit_result);
      return pending_error_;
    }
    return RErr::Ok;
  };

  VkMemoryPropertyFlags staging_memory_flags = 0;
  (void)vmaGetAllocationMemoryProperties(context_.allocator, staging_allocation, &staging_memory_flags);
  const bool staging_coherent = (staging_memory_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;

  VkPipelineStageFlags2 consumer_stage = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT;
  VkAccessFlags2 consumer_access = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT;
  if (dst.use == RUse::Index) {
    consumer_access = VK_ACCESS_2_INDEX_READ_BIT;
  } else if (dst.use == RUse::Uniform) {
    consumer_stage = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    consumer_access = VK_ACCESS_2_UNIFORM_READ_BIT;
  }
  auto record_destination_pre_barrier = [&](bool readback, bool after_readback) {
    VkBufferMemoryBarrier2 barrier{
      .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
      .pNext = nullptr,
      .srcStageMask = readback || !after_readback ? consumer_stage : VK_PIPELINE_STAGE_2_TRANSFER_BIT,
      .srcAccessMask = readback || !after_readback ? consumer_access : VK_ACCESS_2_TRANSFER_READ_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
      .dstAccessMask = readback ? VK_ACCESS_2_TRANSFER_READ_BIT : VK_ACCESS_2_TRANSFER_WRITE_BIT,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .buffer = dst.buffer,
      .offset = static_cast<VkDeviceSize>(aligned_offset),
      .size = padded_size,
    };
    VkDependencyInfo dependency{
      .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
      .pNext = nullptr,
      .dependencyFlags = 0,
      .memoryBarrierCount = 0,
      .pMemoryBarriers = nullptr,
      .bufferMemoryBarrierCount = 1,
      .pBufferMemoryBarriers = &barrier,
      .imageMemoryBarrierCount = 0,
      .pImageMemoryBarriers = nullptr,
    };
    vkCmdPipelineBarrier2(upload_.buffer, &dependency);
  };

  if (needs_readback) {
    const RErr begin_result = begin_upload_commands();
    if (begin_result != RErr::Ok) {
      destroy_staging();
      return begin_result;
    }
    const VkBufferCopy readback{
      .srcOffset = static_cast<VkDeviceSize>(aligned_offset),
      .dstOffset = 0,
      .size = padded_size,
    };
    record_destination_pre_barrier(true, false);
    vkCmdCopyBuffer(upload_.buffer, dst.buffer, staging_buffer, 1, &readback);
    const RErr readback_result = submit_upload_commands();
    if (readback_result != RErr::Ok) {
      destroy_staging();
      return readback_result;
    }
    if (!staging_coherent) {
      result = vmaInvalidateAllocation(context_.allocator, staging_allocation, 0, VK_WHOLE_SIZE);
      if (result != VK_SUCCESS) {
        destroy_staging();
        return map_vk_result(context_, result);
      }
    }
  }

  auto* staging_bytes = static_cast<uint8_t*>(staging_mapped_info.pMappedData);
  std::memcpy(staging_bytes + prefix, data, size);
  if (!staging_coherent) {
    result = vmaFlushAllocation(context_.allocator, staging_allocation, 0, VK_WHOLE_SIZE);
    if (result != VK_SUCCESS) {
      destroy_staging();
      return map_vk_result(context_, result);
    }
  }

  const RErr begin_result = begin_upload_commands();
  if (begin_result != RErr::Ok) {
    destroy_staging();
    return begin_result;
  }
  const VkBufferCopy copy{
    .srcOffset = 0,
    .dstOffset = static_cast<VkDeviceSize>(aligned_offset),
    .size = padded_size,
  };
  record_destination_pre_barrier(false, needs_readback);
  vkCmdCopyBuffer(upload_.buffer, staging_buffer, dst.buffer, 1, &copy);

  VkBufferMemoryBarrier2 destination_barrier{
    .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
    .pNext = nullptr,
    .srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
    .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
    .dstStageMask = consumer_stage,
    .dstAccessMask = consumer_access,
    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .buffer = dst.buffer,
    .offset = static_cast<VkDeviceSize>(aligned_offset),
    .size = padded_size,
  };
  VkDependencyInfo destination_dependency{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .pNext = nullptr,
    .dependencyFlags = 0,
    .memoryBarrierCount = 0,
    .pMemoryBarriers = nullptr,
    .bufferMemoryBarrierCount = 1,
    .pBufferMemoryBarriers = &destination_barrier,
    .imageMemoryBarrierCount = 0,
    .pImageMemoryBarriers = nullptr,
  };
  vkCmdPipelineBarrier2(upload_.buffer, &destination_dependency);
  const RErr upload_result = submit_upload_commands();
  destroy_staging();
  return upload_result;
}

RErr VulkanDevice::Impl::upload_buffer(RBufferHandle handle, size_t off, const void* data, size_t size) {
  BufferSlot* slot = nullptr;
  const RErr handle_result = validate_slot(handle, ResourceKind::Buffer, buffers_, slot);
  if (handle_result != RErr::Ok) {
    return handle_result;
  }
  const RErr state = state_error();
  if (state != RErr::Ok) {
    return state;
  }
  if (off > slot->size || size > slot->size - off || (size != 0 && data == nullptr)) {
    return RErr::BadState;
  }
  if (size == 0) {
    return RErr::Ok;
  }

  std::array<VkFence, rhi::vulkan::MAX_FRAMES_IN_FLIGHT> frame_fences{};
  for (uint32_t frame_index = 0; frame_index < frames_.size(); ++frame_index) {
    const Frame& frame = frames_[frame_index];
    if (frame.fence == VK_NULL_HANDLE || frame.fence_dirty) {
      return RErr::BadState;
    }
    frame_fences[frame_index] = frame.fence;
  }
  const VkResult wait_result = vkWaitForFences(context_.device, static_cast<uint32_t>(frame_fences.size()),
    frame_fences.data(), VK_TRUE, UINT64_MAX);
  if (wait_result != VK_SUCCESS) {
    pending_error_ = map_vk_result(context_, wait_result);
    return pending_error_;
  }

  if (slot->host_visible) {
    if (slot->mapped == nullptr) {
      return RErr::BadState;
    }
    auto* bytes = static_cast<uint8_t*>(slot->mapped);
    std::memcpy(bytes + off, data, size);
    if (!slot->host_coherent) {
      const VkResult result = vmaFlushAllocation(context_.allocator, slot->allocation, 0, VK_WHOLE_SIZE);
      return result == VK_SUCCESS ? RErr::Ok : map_vk_result(context_, result);
    }
    return RErr::Ok;
  }
  return upload_device_local(*slot, off, data, size);
}

RErr VulkanDevice::Impl::readback_preflight(bool& supported, VkFormat& format) {
  supported = true;
  VkSurfaceCapabilitiesKHR capabilities{};
  VkResult result =
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context_.physical_device, context_.surface, &capabilities);
  if (result != VK_SUCCESS) {
    return map_vk_result(context_, result);
  }
  if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) == 0) {
    supported = false;
    return RErr::BadState;
  }

  format = swapchain_.format();
  if (format != VK_FORMAT_B8G8R8A8_SRGB && format != VK_FORMAT_R8G8B8A8_SRGB) {
    return RErr::BadState;
  }
  VkFormatProperties format_properties{};
  vkGetPhysicalDeviceFormatProperties(context_.physical_device, format, &format_properties);
  if ((format_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT) == 0) {
    supported = false;
    return RErr::BadState;
  }
  return RErr::Ok;
}

bool VulkanDevice::Impl::supports_swapchain_readback() {
  bool supported = false;
  VkFormat format = VK_FORMAT_UNDEFINED;
  return readback_preflight(supported, format) == RErr::Ok && supported;
}

RErr VulkanDevice::Impl::readback_swapchain(VulkanSwapchainReadback& readback, bool& supported) {
  supported = true;
  readback = {};
  if (phase_ != Phase::Submitted || last_submitted_frame_ == INVALID_FRAME_INDEX ||
    submitted_image_index_ == INVALID_IMAGE_INDEX || !swapchain_.has_current_image() ||
    swapchain_.current_image_index() != submitted_image_index_) {
    return RErr::BadState;
  }
  const RErr state = state_error();
  if (state != RErr::Ok) {
    return state;
  }

  VkFormat format = VK_FORMAT_UNDEFINED;
  const RErr preflight = readback_preflight(supported, format);
  if (preflight != RErr::Ok) {
    return preflight;
  }
  const VulkanReadbackFormat readback_format =
    format == VK_FORMAT_R8G8B8A8_SRGB ? VulkanReadbackFormat::Rgba8Srgb : VulkanReadbackFormat::Bgra8Srgb;
  VkResult result = VK_SUCCESS;

  const VkExtent2D extent = swapchain_.extent();
  const VkImage image = swapchain_.current_image();
  if (extent.width == 0 || extent.height == 0 || image == VK_NULL_HANDLE || upload_.pool == VK_NULL_HANDLE ||
    upload_.buffer == VK_NULL_HANDLE || upload_.fence == VK_NULL_HANDLE) {
    return RErr::BadState;
  }

  const RErr frame_wait_result = wait_and_drain_frame(last_submitted_frame_);
  if (frame_wait_result != RErr::Ok) {
    return frame_wait_result;
  }
  result = vkWaitForFences(context_.device, 1, &upload_.fence, VK_TRUE, UINT64_MAX);
  if (result != VK_SUCCESS) {
    pending_error_ = map_vk_result(context_, result);
    return pending_error_;
  }

  const VkDeviceSize row_pitch =
    align_up(static_cast<VkDeviceSize>(extent.width) * sizeof(uint32_t), BUFFER_COPY_ALIGNMENT);
  if (row_pitch == 0 || extent.height > std::numeric_limits<VkDeviceSize>::max() / row_pitch ||
    row_pitch > std::numeric_limits<uint32_t>::max()) {
    return RErr::BadState;
  }
  const VkDeviceSize byte_count = row_pitch * static_cast<VkDeviceSize>(extent.height);
  if (byte_count > readback.pixels.max_size()) {
    return RErr::BadState;
  }
  try {
    readback.pixels.resize(static_cast<size_t>(byte_count));
  } catch (const std::bad_alloc&) {
    return RErr::OOM;
  }

  VkBufferCreateInfo staging_info{
    .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
    .pNext = nullptr,
    .flags = 0,
    .size = byte_count,
    .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
    .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    .queueFamilyIndexCount = 0,
    .pQueueFamilyIndices = nullptr,
  };
  VmaAllocationCreateInfo staging_allocation_info{};
  staging_allocation_info.usage = VMA_MEMORY_USAGE_UNKNOWN;
  staging_allocation_info.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
  staging_allocation_info.preferredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  staging_allocation_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VkBuffer staging_buffer = VK_NULL_HANDLE;
  VmaAllocation staging_allocation = VK_NULL_HANDLE;
  VmaAllocationInfo staging_mapped_info{};
  result = vmaCreateBuffer(context_.allocator, &staging_info, &staging_allocation_info, &staging_buffer,
    &staging_allocation, &staging_mapped_info);
  if (result != VK_SUCCESS) {
    return map_vk_result(context_, result);
  }
  if (staging_mapped_info.pMappedData == nullptr) {
    vmaDestroyBuffer(context_.allocator, staging_buffer, staging_allocation);
    return RErr::BadState;
  }

  auto fail_with_cleanup = [&](RErr error) {
    vmaDestroyBuffer(context_.allocator, staging_buffer, staging_allocation);
    return error;
  };

  result = vkResetCommandBuffer(upload_.buffer, 0);
  if (result != VK_SUCCESS) {
    return fail_with_cleanup(map_vk_result(context_, result));
  }
  const VkCommandBufferBeginInfo begin_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
    .pNext = nullptr,
    .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    .pInheritanceInfo = nullptr,
  };
  result = vkBeginCommandBuffer(upload_.buffer, &begin_info);
  if (result != VK_SUCCESS) {
    return fail_with_cleanup(map_vk_result(context_, result));
  }

  VkImageMemoryBarrier2 transfer_barrier = make_color_barrier(image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
  VkDependencyInfo transfer_dependency{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .pNext = nullptr,
    .dependencyFlags = 0,
    .memoryBarrierCount = 0,
    .pMemoryBarriers = nullptr,
    .bufferMemoryBarrierCount = 0,
    .pBufferMemoryBarriers = nullptr,
    .imageMemoryBarrierCount = 1,
    .pImageMemoryBarriers = &transfer_barrier,
  };
  vkCmdPipelineBarrier2(upload_.buffer, &transfer_dependency);

  const VkBufferImageCopy copy{
    .bufferOffset = 0,
    .bufferRowLength = static_cast<uint32_t>(row_pitch / sizeof(uint32_t)),
    .bufferImageHeight = extent.height,
    .imageSubresource{
      .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
      .mipLevel = 0,
      .baseArrayLayer = 0,
      .layerCount = 1,
    },
    .imageOffset{0, 0, 0},
    .imageExtent{extent.width, extent.height, 1},
  };
  vkCmdCopyImageToBuffer(upload_.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging_buffer, 1, &copy);

  VkImageMemoryBarrier2 present_barrier = make_color_barrier(image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0);
  VkBufferMemoryBarrier2 host_barrier{
    .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
    .pNext = nullptr,
    .srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
    .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
    .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT,
    .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT,
    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .buffer = staging_buffer,
    .offset = 0,
    .size = byte_count,
  };
  VkDependencyInfo host_dependency{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .pNext = nullptr,
    .dependencyFlags = 0,
    .memoryBarrierCount = 0,
    .pMemoryBarriers = nullptr,
    .bufferMemoryBarrierCount = 1,
    .pBufferMemoryBarriers = &host_barrier,
    .imageMemoryBarrierCount = 1,
    .pImageMemoryBarriers = &present_barrier,
  };
  vkCmdPipelineBarrier2(upload_.buffer, &host_dependency);

  result = vkEndCommandBuffer(upload_.buffer);
  if (result != VK_SUCCESS) {
    return fail_with_cleanup(map_vk_result(context_, result));
  }
  result = vkResetFences(context_.device, 1, &upload_.fence);
  if (result != VK_SUCCESS) {
    pending_error_ = map_vk_result(context_, result);
    if (!context_.is_lost()) {
      (void)recreate_upload_fence();
    }
    return fail_with_cleanup(pending_error_);
  }
  const VkCommandBufferSubmitInfo command_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
    .pNext = nullptr,
    .commandBuffer = upload_.buffer,
    .deviceMask = 0,
  };
  const VkSubmitInfo2 submit_info{
    .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
    .pNext = nullptr,
    .flags = 0,
    .waitSemaphoreInfoCount = 0,
    .pWaitSemaphoreInfos = nullptr,
    .commandBufferInfoCount = 1,
    .pCommandBufferInfos = &command_info,
    .signalSemaphoreInfoCount = 0,
    .pSignalSemaphoreInfos = nullptr,
  };
  result = vkQueueSubmit2(context_.queue, 1, &submit_info, upload_.fence);
  if (result != VK_SUCCESS) {
    pending_error_ = map_vk_result(context_, result);
    if (!context_.is_lost()) {
      (void)recreate_upload_fence();
    }
    return fail_with_cleanup(pending_error_);
  }
  result = vkWaitForFences(context_.device, 1, &upload_.fence, VK_TRUE, UINT64_MAX);
  if (result != VK_SUCCESS) {
    pending_error_ = map_vk_result(context_, result);
    return fail_with_cleanup(pending_error_);
  }

  VkMemoryPropertyFlags staging_memory_flags = 0;
  (void)vmaGetAllocationMemoryProperties(context_.allocator, staging_allocation, &staging_memory_flags);
  if ((staging_memory_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) == 0) {
    result = vmaInvalidateAllocation(context_.allocator, staging_allocation, 0, VK_WHOLE_SIZE);
    if (result != VK_SUCCESS) {
      return fail_with_cleanup(map_vk_result(context_, result));
    }
  }
  std::memcpy(readback.pixels.data(), staging_mapped_info.pMappedData, static_cast<size_t>(byte_count));
  readback.width = extent.width;
  readback.height = extent.height;
  readback.row_pitch = static_cast<uint32_t>(row_pitch);
  readback.format = readback_format;
  vmaDestroyBuffer(context_.allocator, staging_buffer, staging_allocation);
  return RErr::Ok;
}

RErr VulkanDevice::Impl::destroy(RResourceHandle handle) {
  BufferSlot* buffer = nullptr;
  if (validate_slot(handle, ResourceKind::Buffer, buffers_, buffer) == RErr::Ok) {
    if (state_error() != RErr::Ok) {
      return state_error();
    }
    if (handles_.retire(handle) != RErr::Ok) {
      return RErr::BadHandle;
    }
    NativeResource resource = take_buffer(*buffer);
    defer_destroy(std::move(resource));
    return RErr::Ok;
  }
  ShaderSlot* shader = nullptr;
  if (validate_slot(handle, ResourceKind::Shader, shaders_, shader) == RErr::Ok) {
    if (state_error() != RErr::Ok) {
      return state_error();
    }
    if (handles_.retire(handle) != RErr::Ok) {
      return RErr::BadHandle;
    }
    NativeResource resource = take_shader(*shader);
    defer_destroy(std::move(resource));
    return RErr::Ok;
  }
  PipelineSlot* pipeline = nullptr;
  if (validate_slot(handle, ResourceKind::Pipeline, pipelines_, pipeline) == RErr::Ok) {
    if (state_error() != RErr::Ok) {
      return state_error();
    }
    if (handles_.retire(handle) != RErr::Ok) {
      return RErr::BadHandle;
    }
    NativeResource resource = take_pipeline(*pipeline);
    defer_destroy(std::move(resource));
    return RErr::Ok;
  }
  GroupSlot* group = nullptr;
  if (validate_slot(handle, ResourceKind::Group, groups_, group) == RErr::Ok) {
    if (state_error() != RErr::Ok) {
      return state_error();
    }
    if (handles_.retire(handle) != RErr::Ok) {
      return RErr::BadHandle;
    }
    NativeResource resource = take_group(*group);
    defer_destroy(std::move(resource));
    return RErr::Ok;
  }
  return RErr::BadHandle;
}

::Cmd* VulkanDevice::Impl::acquire_cmd() {
  if (phase_ != Phase::Idle) {
    return nullptr;
  }
  if (state_error() != RErr::Ok) {
    return nullptr;
  }
  reset_cmd(commands_[current_frame_]);
  phase_ = Phase::CmdAcquired;
  return &commands_[current_frame_];
}

bool VulkanDevice::Impl::acquire_swapchain(RTextureHandle* out) {
  if (out == nullptr) {
    return false;
  }
  *out = {};
  if (phase_ != Phase::CmdAcquired || !is_active(&commands_[current_frame_])) {
    return false;
  }
  if (swapchain_recreate_pending_) {
    return false;
  }
  if (state_error() != RErr::Ok) {
    return false;
  }
  Frame& frame = frames_[current_frame_];
  const RErr wait_result = wait_and_drain_frame(current_frame_);
  if (wait_result != RErr::Ok) {
    return false;
  }

  const rhi::vulkan::SwapchainAcquireResult acquire_result = swapchain_.acquire(frame.acquire_semaphore);
  if (acquire_result == rhi::vulkan::SwapchainAcquireResult::OutOfDate ||
    acquire_result == rhi::vulkan::SwapchainAcquireResult::Suspended) {
    if (acquire_result == rhi::vulkan::SwapchainAcquireResult::OutOfDate) {
      swapchain_recreate_pending_ = true;
    }
    return false;
  }
  if (acquire_result == rhi::vulkan::SwapchainAcquireResult::Fatal) {
    pending_error_ = context_.is_lost() ? RErr::DeviceLost : RErr::BadState;
    return false;
  }

  const VkResult reset_result = vkResetCommandBuffer(frame.buffer, 0);
  if (reset_result != VK_SUCCESS) {
    pending_error_ = map_vk_result(context_, reset_result);
    frame.acquire_semaphore_dirty = true;
    return false;
  }
  const VkCommandBufferBeginInfo begin_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
    .pNext = nullptr,
    .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    .pInheritanceInfo = nullptr,
  };
  const VkResult begin_result = vkBeginCommandBuffer(frame.buffer, &begin_info);
  if (begin_result != VK_SUCCESS) {
    pending_error_ = map_vk_result(context_, begin_result);
    frame.acquire_semaphore_dirty = true;
    return false;
  }

  if (!swapchain_.has_current_image() || swapchain_.current_image_index() > 0xffffu) {
    pending_error_ = RErr::BadState;
    frame.acquire_semaphore_dirty = true;
    return false;
  }
  acquired_handle_ = RTextureHandle{
    (static_cast<uint32_t>(swapchain_generation_) << 16u) | swapchain_.current_image_index(),
  };
  *out = acquired_handle_;
  if (acquire_result == rhi::vulkan::SwapchainAcquireResult::Suboptimal) {
    swapchain_recreate_pending_ = true;
  }
  phase_ = Phase::SwapchainAcquired;
  return true;
}

RErr VulkanDevice::Impl::cancel(::Cmd* command) {
  const bool command_active = phase_ == Phase::CmdAcquired || phase_ == Phase::SwapchainAcquired ||
    phase_ == Phase::PassActive || phase_ == Phase::PassEnded;
  if (!command_active || command == nullptr || !is_active(static_cast<const VulkanCmd*>(command))) {
    return RErr::BadState;
  }

  Frame& frame = frames_[current_frame_];
  if (phase_ != Phase::CmdAcquired) {
    if (context_.device != VK_NULL_HANDLE && !context_.is_lost() && frame.buffer != VK_NULL_HANDLE) {
      const VkResult reset_result = vkResetCommandBuffer(frame.buffer, 0);
      if (reset_result != VK_SUCCESS) {
        pending_error_ = map_vk_result(context_, reset_result);
      }
    }
    // Canceling after acquiring a swapchain image leaves its semaphore signaled
    // and the image unpresented; require swapchain recreation before the next draw.
    frame.acquire_semaphore_dirty = true;
    swapchain_recreate_pending_ = true;
  }

  reset_cmd(commands_[current_frame_]);
  acquired_handle_ = {};
  phase_ = Phase::Idle;
  return RErr::Ok;
}

RErr VulkanDevice::Impl::submit(::Cmd* command) {
  if (command == nullptr || command != static_cast<::Cmd*>(&commands_[current_frame_]) || phase_ != Phase::PassEnded) {
    return RErr::BadState;
  }
  VulkanCmd& cmd = static_cast<VulkanCmd&>(*command);
  if (cmd.error_ != RErr::Ok) {
    frames_[current_frame_].acquire_semaphore_dirty = true;
    return cmd.error_;
  }
  if (cmd.bindings_.error() != RErr::Ok) {
    frames_[current_frame_].acquire_semaphore_dirty = true;
    return cmd.bindings_.error();
  }
  const RErr state = state_error();
  if (state != RErr::Ok) {
    frames_[current_frame_].acquire_semaphore_dirty = true;
    return state;
  }
  if (!swapchain_.has_current_image()) {
    frames_[current_frame_].acquire_semaphore_dirty = true;
    return RErr::BadState;
  }

  Frame& frame = frames_[current_frame_];
  const VkResult end_result = vkEndCommandBuffer(frame.buffer);
  if (end_result != VK_SUCCESS) {
    frame.acquire_semaphore_dirty = true;
    pending_error_ = map_vk_result(context_, end_result);
    return pending_error_;
  }

  VkSemaphoreSubmitInfo wait_info{
    .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
    .pNext = nullptr,
    .semaphore = frame.acquire_semaphore,
    .value = 0,
    .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    .deviceIndex = 0,
  };
  const VkSemaphoreSubmitInfo signal_info{
    .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
    .pNext = nullptr,
    .semaphore = swapchain_.current_render_complete_semaphore(),
    .value = 0,
    .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    .deviceIndex = 0,
  };
  VkCommandBufferSubmitInfo command_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
    .pNext = nullptr,
    .commandBuffer = frame.buffer,
    .deviceMask = 0,
  };
  VkSubmitInfo2 submit_info{
    .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
    .pNext = nullptr,
    .flags = 0,
    .waitSemaphoreInfoCount = 1,
    .pWaitSemaphoreInfos = &wait_info,
    .commandBufferInfoCount = 1,
    .pCommandBufferInfos = &command_info,
    .signalSemaphoreInfoCount = 1,
    .pSignalSemaphoreInfos = &signal_info,
  };

  const VkResult reset_result = vkResetFences(context_.device, 1, &frame.fence);
  if (reset_result != VK_SUCCESS) {
    frame.fence_dirty = true;
    frame.acquire_semaphore_dirty = true;
    pending_error_ = map_vk_result(context_, reset_result);
    return pending_error_;
  }
  const VkResult submit_result = vkQueueSubmit2(context_.queue, 1, &submit_info, frame.fence);
  if (submit_result != VK_SUCCESS) {
    frame.fence_dirty = true;
    frame.acquire_semaphore_dirty = true;
    pending_error_ = map_vk_result(context_, submit_result);
    phase_ = Phase::Idle;
    return pending_error_;
  }

  frame.acquire_semaphore_dirty = false;
  frame.fence_dirty = false;
  submitted_image_index_ = swapchain_.current_image_index();
  last_submitted_frame_ = current_frame_;
  current_frame_ = (current_frame_ + 1u) % frames_.size();
  phase_ = Phase::Submitted;
  return RErr::Ok;
}

RErr VulkanDevice::Impl::present() {
  if (phase_ != Phase::Submitted) {
    return RErr::BadState;
  }
  const RErr state = state_error();
  if (state != RErr::Ok) {
    return state;
  }
  if (!swapchain_.has_current_image() || submitted_image_index_ != swapchain_.current_image_index()) {
    return RErr::BadState;
  }

  const VkSemaphore render_complete = swapchain_.current_render_complete_semaphore();
  const VkSwapchainKHR swapchain = swapchain_.handle();
  VkResult image_result = VK_SUCCESS;
  const VkPresentInfoKHR present_info{
    .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
    .pNext = nullptr,
    .waitSemaphoreCount = 1,
    .pWaitSemaphores = &render_complete,
    .swapchainCount = 1,
    .pSwapchains = &swapchain,
    .pImageIndices = &submitted_image_index_,
    .pResults = &image_result,
  };
  const VkResult present_result = vkQueuePresentKHR(context_.queue, &present_info);
  const VkResult effective_result = present_result == VK_SUCCESS ? image_result : present_result;
  if (effective_result == VK_SUCCESS) {
    phase_ = Phase::Idle;
    submitted_image_index_ = INVALID_IMAGE_INDEX;
    return RErr::Ok;
  }
  if (effective_result == VK_SUBOPTIMAL_KHR || effective_result == VK_ERROR_OUT_OF_DATE_KHR) {
#if defined(TRIGGLE_VULKAN_DEBUG) && TRIGGLE_VULKAN_DEBUG == 1
    SDL_Log("RHI present %s", effective_result == VK_SUBOPTIMAL_KHR ? "suboptimal" : "out-of-date");
#endif
    swapchain_recreate_pending_ = true;
    phase_ = Phase::Idle;
    submitted_image_index_ = INVALID_IMAGE_INDEX;
    return RErr::Ok;
  }

  pending_error_ = map_vk_result(context_, effective_result);
  return pending_error_;
}

bool VulkanDevice::supports_swapchain_readback() {
  return impl_->supports_swapchain_readback();
}

RErr VulkanDevice::readback_swapchain(VulkanSwapchainReadback& readback) {
  bool supported = false;
  return impl_->readback_swapchain(readback, supported);
}

VulkanDevice::VulkanDevice() : impl_(std::make_unique<Impl>()) {}

VulkanDevice::~VulkanDevice() {
  shutdown();
}

void VulkanDevice::shutdown() {
  if (impl_) {
    impl_->shutdown();
  }
}

RDeviceState VulkanDevice::state() const {
  return impl_->state();
}

RErr VulkanDevice::init(void* sdl_window) {
  return impl_->init(sdl_window);
}

RErr VulkanDevice::resize(uint32_t w, uint32_t h) {
  return impl_->resize(w, h);
}

RBufferHandle VulkanDevice::create_buffer(const RBufferDesc& desc) {
  return impl_->create_buffer(desc);
}

RTextureHandle VulkanDevice::create_texture(const RTextureDesc&) {
  return {};
}

RSamplerHandle VulkanDevice::create_sampler(const RSamplerDesc&) {
  return {};
}

RShaderHandle VulkanDevice::create_shader(const RShaderBlob& blob, const RShaderLayout& layout) {
  return impl_->create_shader(blob, layout);
}

RPipelineHandle VulkanDevice::create_pipeline(const RPipelineDesc& desc) {
  return impl_->create_pipeline(desc);
}

RGroupHandle VulkanDevice::create_group(uint8_t group, const RGroupResource* res, size_t n) {
  return impl_->create_group(group, res, n);
}

RErr VulkanDevice::upload_buffer(RBufferHandle dst, size_t off, const void* data, size_t size) {
  return impl_->upload_buffer(dst, off, data, size);
}

RErr VulkanDevice::upload_texture(RTextureHandle, uint8_t, uint32_t, uint32_t, uint32_t, uint32_t, const void*) {
  return RErr::BadState;
}

RErr VulkanDevice::destroy(RResourceHandle handle) {
  return impl_->destroy(handle);
}

Cmd* VulkanDevice::acquire_cmd() {
  return impl_->acquire_cmd();
}

bool VulkanDevice::acquire_swapchain(RTextureHandle* out) {
  return impl_->acquire_swapchain(out);
}

RErr VulkanDevice::submit(Cmd* cmd) {
  return impl_->submit(cmd);
}

RErr VulkanDevice::cancel(Cmd* cmd) {
  return impl_->cancel(cmd);
}

RErr VulkanDevice::present() {
  return impl_->present();
}

int VulkanDevice::get_index(RResourceHandle) {
  return -1;
}
