#include <gtest/gtest.h>

#include "rhi/rhi.h"
#include "rhi/vulkan/vk_state.h"

#include <cstdint>
#include <type_traits>

namespace {
constexpr uint32_t INDEX_MASK = 0xffffu;
} // namespace

TEST(rhi_handle_test, typed_handles) {
  static_assert(sizeof(rhi::Surface) == sizeof(uint32_t));
  static_assert(sizeof(rhi::Buffer) == sizeof(uint32_t));
  static_assert(sizeof(rhi::Texture) == sizeof(uint32_t));
  static_assert(sizeof(rhi::Sampler) == sizeof(uint32_t));
  static_assert(sizeof(rhi::Shader) == sizeof(uint32_t));
  static_assert(sizeof(rhi::BindGroupLayout) == sizeof(uint32_t));
  static_assert(sizeof(rhi::BindGroup) == sizeof(uint32_t));
  static_assert(sizeof(rhi::GraphicsPipeline) == sizeof(uint32_t));
  static_assert(sizeof(rhi::ComputePipeline) == sizeof(uint32_t));
  static_assert(sizeof(rhi::Fence) == sizeof(uint32_t));
  static_assert(sizeof(rhi::Readback) == sizeof(uint32_t));

  static_assert(std::is_trivially_copyable_v<rhi::Buffer>);
  static_assert(std::is_standard_layout_v<rhi::Buffer>);

  static_assert(!std::is_same_v<rhi::Surface, rhi::Texture>);
  static_assert(!std::is_same_v<rhi::Buffer, rhi::Texture>);
  static_assert(!std::is_same_v<rhi::Buffer, rhi::Sampler>);
  static_assert(!std::is_same_v<rhi::Buffer, rhi::Shader>);
  static_assert(!std::is_same_v<rhi::BindGroupLayout, rhi::BindGroup>);
  static_assert(!std::is_same_v<rhi::GraphicsPipeline, rhi::ComputePipeline>);
  static_assert(!std::is_same_v<rhi::Fence, rhi::Readback>);

  const rhi::Buffer null_buffer{};
  EXPECT_FALSE(static_cast<bool>(null_buffer));
  EXPECT_EQ(null_buffer.raw, 0u);
  EXPECT_EQ(null_buffer, rhi::Buffer{});

  const rhi::Buffer buf_a{0x00010002u};
  const rhi::Buffer buf_b{0x00010002u};
  const rhi::Buffer buf_c{0x00020002u};
  EXPECT_TRUE(static_cast<bool>(buf_a));
  EXPECT_EQ(buf_a, buf_b);
  EXPECT_NE(buf_a, buf_c);
  EXPECT_NE(buf_a, null_buffer);

  const rhi::BufferUsage usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::CopyDst;
  EXPECT_EQ(usage & rhi::BufferUsage::Vertex, rhi::BufferUsage::Vertex);
  EXPECT_EQ(usage & rhi::BufferUsage::Index, rhi::BufferUsage::None);

  const rhi::TextureUsage tex_usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::CopyDst;
  EXPECT_EQ(tex_usage & rhi::TextureUsage::Sampled, rhi::TextureUsage::Sampled);
  EXPECT_EQ(tex_usage & rhi::TextureUsage::Storage, rhi::TextureUsage::None);

  const rhi::ShaderStage stage = rhi::ShaderStage::Vertex | rhi::ShaderStage::Fragment;
  EXPECT_EQ(stage & rhi::ShaderStage::Vertex, rhi::ShaderStage::Vertex);
  EXPECT_EQ(stage & rhi::ShaderStage::Compute, rhi::ShaderStage::None);
}

TEST(rhi_handle_test, handle_state) {
  using rhi::vulkan::HandleTracker;

  HandleTracker tracker;
  EXPECT_EQ(tracker.validate(rhi::Buffer{}), rhi::Error::BadHandle);
  EXPECT_EQ(tracker.get_index(rhi::Buffer{}), -1);
  EXPECT_EQ(tracker.retire(rhi::Buffer{}), rhi::Error::BadHandle);
  EXPECT_EQ(tracker.reclaim(rhi::Buffer{}), rhi::Error::BadHandle);

  const rhi::Buffer first = tracker.allocate<rhi::BufferTag>();
  EXPECT_TRUE(static_cast<bool>(first));
  EXPECT_EQ((first.raw >> 16u), 1u);
  EXPECT_EQ(tracker.validate(first), rhi::Error::Ok);
  EXPECT_EQ(tracker.get_index(first), static_cast<int>(first.raw & INDEX_MASK));

  const rhi::Buffer wrong_generation{first.raw ^ 0x00010000u};
  EXPECT_EQ(tracker.validate(wrong_generation), rhi::Error::BadHandle);
  EXPECT_EQ(tracker.get_index(wrong_generation), -1);
  EXPECT_EQ(tracker.validate(rhi::Buffer{0x0001ffffu}), rhi::Error::BadHandle);

  EXPECT_EQ(tracker.retire(first), rhi::Error::Ok);
  EXPECT_EQ(tracker.validate(first), rhi::Error::BadHandle);
  EXPECT_EQ(tracker.get_index(first), -1);
  EXPECT_EQ(tracker.retire(first), rhi::Error::BadHandle);

  const rhi::Buffer other = tracker.allocate<rhi::BufferTag>();
  EXPECT_TRUE(static_cast<bool>(other));
  EXPECT_NE((other.raw & INDEX_MASK), (first.raw & INDEX_MASK));
  EXPECT_EQ(tracker.validate(other), rhi::Error::Ok);
  EXPECT_EQ(tracker.reclaim(first), rhi::Error::Ok);
  EXPECT_EQ(tracker.reclaim(first), rhi::Error::BadHandle);

  const rhi::Buffer reused = tracker.allocate<rhi::BufferTag>();
  EXPECT_TRUE(static_cast<bool>(reused));
  EXPECT_EQ((reused.raw & INDEX_MASK), (first.raw & INDEX_MASK));
  EXPECT_EQ((reused.raw >> 16u), 2u);
  EXPECT_EQ(tracker.validate(reused), rhi::Error::Ok);
  EXPECT_EQ(tracker.get_index(reused), static_cast<int>(first.raw & INDEX_MASK));
  EXPECT_EQ(tracker.retire(first), rhi::Error::BadHandle);
  EXPECT_EQ(tracker.reclaim(first), rhi::Error::BadHandle);
  EXPECT_EQ(tracker.validate(other), rhi::Error::Ok);

  HandleTracker full_tracker;
  for (uint32_t index = 0; index <= INDEX_MASK; ++index) {
    const rhi::Buffer handle = full_tracker.allocate<rhi::BufferTag>();
    EXPECT_TRUE(static_cast<bool>(handle));
    EXPECT_EQ((handle.raw & INDEX_MASK), index);
    EXPECT_EQ((handle.raw >> 16u), 1u);
    EXPECT_EQ(full_tracker.validate(handle), rhi::Error::Ok);
  }
  EXPECT_FALSE(static_cast<bool>(full_tracker.allocate<rhi::BufferTag>()));

  HandleTracker wrapping_tracker;
  rhi::Buffer handle = wrapping_tracker.allocate<rhi::BufferTag>();
  for (uint32_t generation = 1; generation <= INDEX_MASK; ++generation) {
    EXPECT_EQ((handle.raw >> 16u), generation);
    EXPECT_EQ(wrapping_tracker.validate(handle), rhi::Error::Ok);
    EXPECT_EQ(wrapping_tracker.retire(handle), rhi::Error::Ok);
    EXPECT_EQ(wrapping_tracker.validate(handle), rhi::Error::BadHandle);
    EXPECT_EQ(wrapping_tracker.reclaim(handle), rhi::Error::Ok);
    if (generation != INDEX_MASK) {
      handle = wrapping_tracker.allocate<rhi::BufferTag>();
      EXPECT_TRUE(static_cast<bool>(handle));
    }
  }

  const uint16_t retired_index = static_cast<uint16_t>(handle.raw & INDEX_MASK);
  const rhi::Buffer replacement = wrapping_tracker.allocate<rhi::BufferTag>();
  EXPECT_TRUE(static_cast<bool>(replacement));
  EXPECT_EQ((replacement.raw >> 16u), 1u);
  EXPECT_NE((replacement.raw & INDEX_MASK), retired_index);
  EXPECT_EQ(wrapping_tracker.validate(replacement), rhi::Error::Ok);
  EXPECT_EQ(wrapping_tracker.validate(handle), rhi::Error::BadHandle);
  EXPECT_EQ(wrapping_tracker.get_index(handle), -1);
  EXPECT_EQ(wrapping_tracker.retire(handle), rhi::Error::BadHandle);
  EXPECT_EQ(wrapping_tracker.reclaim(handle), rhi::Error::BadHandle);
}
