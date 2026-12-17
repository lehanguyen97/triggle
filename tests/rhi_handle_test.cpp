#include <gtest/gtest.h>

#include "rhi/rhi.h"
#include "rhi/vulkan/vk_state.h"

#include <cstdint>
#include <type_traits>

namespace {
constexpr uint32_t INDEX_MASK = 0xffffu;
} // namespace

TEST(rhi_handle_test, typed_handles) {
  static_assert(sizeof(RBufferHandle) == sizeof(uint32_t));
  static_assert(sizeof(RTextureHandle) == sizeof(uint32_t));
  static_assert(sizeof(RSamplerHandle) == sizeof(uint32_t));
  static_assert(sizeof(RShaderHandle) == sizeof(uint32_t));
  static_assert(sizeof(RPipelineHandle) == sizeof(uint32_t));
  static_assert(sizeof(RGroupHandle) == sizeof(uint32_t));
  static_assert(std::is_trivially_copyable_v<RBufferHandle>);
  static_assert(std::is_standard_layout_v<RBufferHandle>);

  static_assert(!std::is_same_v<RBufferHandle, RTextureHandle>);
  static_assert(!std::is_same_v<RBufferHandle, RSamplerHandle>);
  static_assert(!std::is_same_v<RBufferHandle, RShaderHandle>);
  static_assert(!std::is_same_v<RBufferHandle, RPipelineHandle>);
  static_assert(!std::is_same_v<RBufferHandle, RGroupHandle>);
  static_assert(!std::is_same_v<RTextureHandle, RSamplerHandle>);
  static_assert(!std::is_same_v<RShaderHandle, RPipelineHandle>);
  static_assert(!std::is_same_v<RPipelineHandle, RGroupHandle>);

  static_assert(std::is_convertible_v<RBufferHandle, RGroupResource>);
  static_assert(std::is_convertible_v<RTextureHandle, RGroupResource>);
  static_assert(std::is_convertible_v<RSamplerHandle, RGroupResource>);
  static_assert(!std::is_convertible_v<RShaderHandle, RGroupResource>);
  static_assert(!std::is_convertible_v<RPipelineHandle, RGroupResource>);
  static_assert(!std::is_convertible_v<RGroupHandle, RGroupResource>);
  static_assert(!std::is_convertible_v<uint32_t, RGroupResource>);

  static_assert(std::is_convertible_v<RBufferHandle, RResourceHandle>);
  static_assert(std::is_convertible_v<RTextureHandle, RResourceHandle>);
  static_assert(std::is_convertible_v<RSamplerHandle, RResourceHandle>);
  static_assert(std::is_convertible_v<RShaderHandle, RResourceHandle>);
  static_assert(std::is_convertible_v<RPipelineHandle, RResourceHandle>);
  static_assert(std::is_convertible_v<RGroupHandle, RResourceHandle>);
  static_assert(!std::is_convertible_v<uint32_t, RResourceHandle>);

  const RBufferHandle null_buffer{};
  EXPECT_FALSE(static_cast<bool>(null_buffer));
  EXPECT_EQ(null_buffer.raw, 0u);
  EXPECT_EQ(null_buffer, RBufferHandle{});

  const RBufferHandle buf_a{0x00010002u};
  const RBufferHandle buf_b{0x00010002u};
  const RBufferHandle buf_c{0x00020002u};
  EXPECT_TRUE(static_cast<bool>(buf_a));
  EXPECT_EQ(buf_a, buf_b);
  EXPECT_NE(buf_a, buf_c);
  EXPECT_NE(buf_a, null_buffer);

  const RGroupResource group_res = buf_a;
  EXPECT_TRUE(static_cast<bool>(group_res));
  EXPECT_EQ(group_res.raw, buf_a.raw);

  const RResourceHandle any_res = buf_a;
  EXPECT_TRUE(static_cast<bool>(any_res));
  EXPECT_EQ(any_res.raw, buf_a.raw);
}

TEST(rhi_handle_test, handle_state) {
  using rhi::vulkan::HandleTracker;

  HandleTracker tracker;
  EXPECT_EQ(tracker.validate(RResourceHandle{}), RErr::BadHandle);
  EXPECT_EQ(tracker.get_index(RResourceHandle{}), -1);
  EXPECT_EQ(tracker.retire(RResourceHandle{}), RErr::BadHandle);
  EXPECT_EQ(tracker.reclaim(RResourceHandle{}), RErr::BadHandle);

  const RBufferHandle first = tracker.allocate<RBufferTag>();
  EXPECT_TRUE(static_cast<bool>(first));
  EXPECT_EQ((first.raw >> 16u), 1u);
  EXPECT_EQ(tracker.validate(first), RErr::Ok);
  EXPECT_EQ(tracker.get_index(first), static_cast<int>(first.raw & INDEX_MASK));

  const RBufferHandle wrong_generation{first.raw ^ 0x00010000u};
  EXPECT_EQ(tracker.validate(wrong_generation), RErr::BadHandle);
  EXPECT_EQ(tracker.get_index(wrong_generation), -1);
  EXPECT_EQ(tracker.validate(RBufferHandle{0x0001ffffu}), RErr::BadHandle);

  EXPECT_EQ(tracker.retire(first), RErr::Ok);
  EXPECT_EQ(tracker.validate(first), RErr::BadHandle);
  EXPECT_EQ(tracker.get_index(first), -1);
  EXPECT_EQ(tracker.retire(first), RErr::BadHandle);

  const RBufferHandle other = tracker.allocate<RBufferTag>();
  EXPECT_TRUE(static_cast<bool>(other));
  EXPECT_NE((other.raw & INDEX_MASK), (first.raw & INDEX_MASK));
  EXPECT_EQ(tracker.validate(other), RErr::Ok);
  EXPECT_EQ(tracker.reclaim(first), RErr::Ok);
  EXPECT_EQ(tracker.reclaim(first), RErr::BadHandle);

  const RBufferHandle reused = tracker.allocate<RBufferTag>();
  EXPECT_TRUE(static_cast<bool>(reused));
  EXPECT_EQ((reused.raw & INDEX_MASK), (first.raw & INDEX_MASK));
  EXPECT_EQ((reused.raw >> 16u), 2u);
  EXPECT_EQ(tracker.validate(reused), RErr::Ok);
  EXPECT_EQ(tracker.get_index(reused), static_cast<int>(first.raw & INDEX_MASK));
  EXPECT_EQ(tracker.retire(first), RErr::BadHandle);
  EXPECT_EQ(tracker.reclaim(first), RErr::BadHandle);
  EXPECT_EQ(tracker.validate(other), RErr::Ok);

  HandleTracker full_tracker;
  for (uint32_t index = 0; index <= INDEX_MASK; ++index) {
    const RBufferHandle handle = full_tracker.allocate<RBufferTag>();
    EXPECT_TRUE(static_cast<bool>(handle));
    EXPECT_EQ((handle.raw & INDEX_MASK), index);
    EXPECT_EQ((handle.raw >> 16u), 1u);
    EXPECT_EQ(full_tracker.validate(handle), RErr::Ok);
  }
  EXPECT_FALSE(static_cast<bool>(full_tracker.allocate<RBufferTag>()));

  HandleTracker wrapping_tracker;
  RBufferHandle handle = wrapping_tracker.allocate<RBufferTag>();
  for (uint32_t generation = 1; generation <= INDEX_MASK; ++generation) {
    EXPECT_EQ((handle.raw >> 16u), generation);
    EXPECT_EQ(wrapping_tracker.validate(handle), RErr::Ok);
    EXPECT_EQ(wrapping_tracker.retire(handle), RErr::Ok);
    EXPECT_EQ(wrapping_tracker.validate(handle), RErr::BadHandle);
    EXPECT_EQ(wrapping_tracker.reclaim(handle), RErr::Ok);
    if (generation != INDEX_MASK) {
      handle = wrapping_tracker.allocate<RBufferTag>();
      EXPECT_TRUE(static_cast<bool>(handle));
    }
  }

  const uint16_t retired_index = static_cast<uint16_t>(handle.raw & INDEX_MASK);
  const RBufferHandle replacement = wrapping_tracker.allocate<RBufferTag>();
  EXPECT_TRUE(static_cast<bool>(replacement));
  EXPECT_EQ((replacement.raw >> 16u), 1u);
  EXPECT_NE((replacement.raw & INDEX_MASK), retired_index);
  EXPECT_EQ(wrapping_tracker.validate(replacement), RErr::Ok);
  EXPECT_EQ(wrapping_tracker.validate(handle), RErr::BadHandle);
  EXPECT_EQ(wrapping_tracker.get_index(handle), -1);
  EXPECT_EQ(wrapping_tracker.retire(handle), RErr::BadHandle);
  EXPECT_EQ(wrapping_tracker.reclaim(handle), RErr::BadHandle);
}
