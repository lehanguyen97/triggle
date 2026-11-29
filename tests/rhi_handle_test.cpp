#include <gtest/gtest.h>

#include "rhi/vulkan/vk_state.h"

#include <cstdint>

namespace {
constexpr uint32_t INDEX_MASK = 0xffffu;
} // namespace

TEST(rhi_handle_test, handle_state) {
  using rhi::vulkan::HandleTracker;

  HandleTracker tracker;
  EXPECT_EQ(tracker.validate(0), RErr::BadHandle);
  EXPECT_EQ(tracker.get_index(0), -1);
  EXPECT_EQ(tracker.retire(0), RErr::BadHandle);
  EXPECT_EQ(tracker.reclaim(0), RErr::BadHandle);

  const RHandle first = tracker.allocate();
  EXPECT_NE(first, 0);
  EXPECT_EQ((first >> 16u), 1u);
  EXPECT_EQ(tracker.validate(first), RErr::Ok);
  EXPECT_EQ(tracker.get_index(first), static_cast<int>(first & INDEX_MASK));

  const RHandle wrong_generation = first ^ 0x00010000u;
  EXPECT_EQ(tracker.validate(wrong_generation), RErr::BadHandle);
  EXPECT_EQ(tracker.get_index(wrong_generation), -1);
  EXPECT_EQ(tracker.validate(0x0001ffffu), RErr::BadHandle);

  EXPECT_EQ(tracker.retire(first), RErr::Ok);
  EXPECT_EQ(tracker.validate(first), RErr::BadHandle);
  EXPECT_EQ(tracker.get_index(first), -1);
  EXPECT_EQ(tracker.retire(first), RErr::BadHandle);

  const RHandle other = tracker.allocate();
  EXPECT_NE(other, 0);
  EXPECT_NE((other & INDEX_MASK), (first & INDEX_MASK));
  EXPECT_EQ(tracker.validate(other), RErr::Ok);
  EXPECT_EQ(tracker.reclaim(first), RErr::Ok);
  EXPECT_EQ(tracker.reclaim(first), RErr::BadHandle);

  const RHandle reused = tracker.allocate();
  EXPECT_NE(reused, 0);
  EXPECT_EQ((reused & INDEX_MASK), (first & INDEX_MASK));
  EXPECT_EQ((reused >> 16u), 2u);
  EXPECT_EQ(tracker.validate(reused), RErr::Ok);
  EXPECT_EQ(tracker.get_index(reused), static_cast<int>(first & INDEX_MASK));
  EXPECT_EQ(tracker.retire(first), RErr::BadHandle);
  EXPECT_EQ(tracker.reclaim(first), RErr::BadHandle);
  EXPECT_EQ(tracker.validate(other), RErr::Ok);

  HandleTracker full_tracker;
  for (uint32_t index = 0; index <= INDEX_MASK; ++index) {
    const RHandle handle = full_tracker.allocate();
    EXPECT_NE(handle, 0);
    EXPECT_EQ((handle & INDEX_MASK), index);
    EXPECT_EQ((handle >> 16u), 1u);
    EXPECT_EQ(full_tracker.validate(handle), RErr::Ok);
  }
  EXPECT_EQ(full_tracker.allocate(), 0);

  HandleTracker wrapping_tracker;
  RHandle handle = wrapping_tracker.allocate();
  for (uint32_t generation = 1; generation <= INDEX_MASK; ++generation) {
    EXPECT_EQ((handle >> 16u), generation);
    EXPECT_EQ(wrapping_tracker.validate(handle), RErr::Ok);
    EXPECT_EQ(wrapping_tracker.retire(handle), RErr::Ok);
    EXPECT_EQ(wrapping_tracker.validate(handle), RErr::BadHandle);
    EXPECT_EQ(wrapping_tracker.reclaim(handle), RErr::Ok);
    if (generation != INDEX_MASK) {
      handle = wrapping_tracker.allocate();
      EXPECT_NE(handle, 0);
    }
  }

  const uint16_t retired_index = static_cast<uint16_t>(handle & INDEX_MASK);
  const RHandle replacement = wrapping_tracker.allocate();
  EXPECT_NE(replacement, 0);
  EXPECT_EQ((replacement >> 16u), 1u);
  EXPECT_NE((replacement & INDEX_MASK), retired_index);
  EXPECT_EQ(wrapping_tracker.validate(replacement), RErr::Ok);
  EXPECT_EQ(wrapping_tracker.validate(handle), RErr::BadHandle);
  EXPECT_EQ(wrapping_tracker.get_index(handle), -1);
  EXPECT_EQ(wrapping_tracker.retire(handle), RErr::BadHandle);
  EXPECT_EQ(wrapping_tracker.reclaim(handle), RErr::BadHandle);
}
