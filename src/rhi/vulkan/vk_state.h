#pragma once

#include "rhi/rhi.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rhi::vulkan {

// Device-wide logical handles only. Native resources and completion queues stay
// in the backend; a retired slot remains unavailable until reclaim(handle).
class HandleTracker {
public:
  RHandle allocate();
  RErr validate(RHandle handle) const;
  int get_index(RHandle handle) const;
  RErr retire(RHandle handle);
  RErr reclaim(RHandle handle);

private:
  enum class SlotState : uint8_t { Free, Active, Pending, Retired };
  struct Slot {
    uint16_t generation = 0;
    SlotState state = SlotState::Free;
  };

  static constexpr uint32_t INDEX_MASK = 0xffffu;
  static constexpr uint32_t INDEX_COUNT = INDEX_MASK + 1u;

  std::vector<Slot> slots_;
  std::vector<uint16_t> free_indices_;
};

inline RHandle HandleTracker::allocate() {
  while (true) {
    if (free_indices_.empty()) {
      if (slots_.size() >= INDEX_COUNT) {
        return 0;
      }
      const auto index = static_cast<uint16_t>(slots_.size());
      slots_.push_back(Slot{});
      free_indices_.push_back(index);
    }

    const uint16_t index = free_indices_.back();
    free_indices_.pop_back();
    Slot& slot = slots_[index];
    const uint32_t generation = static_cast<uint32_t>(slot.generation) + 1u;
    if (generation > INDEX_MASK) {
      slot.state = SlotState::Retired;
      continue;
    }

    slot.generation = static_cast<uint16_t>(generation);
    slot.state = SlotState::Active;
    return (static_cast<RHandle>(generation) << 16u) | static_cast<RHandle>(index);
  }
}

inline RErr HandleTracker::validate(RHandle handle) const {
  if (handle == 0) {
    return RErr::BadHandle;
  }
  const uint16_t index = static_cast<uint16_t>(handle & INDEX_MASK);
  if (static_cast<size_t>(index) >= slots_.size()) {
    return RErr::BadHandle;
  }
  const Slot& slot = slots_[index];
  const uint16_t generation = static_cast<uint16_t>(handle >> 16u);
  if (slot.state != SlotState::Active || slot.generation != generation) {
    return RErr::BadHandle;
  }
  return RErr::Ok;
}

inline int HandleTracker::get_index(RHandle handle) const {
  if (validate(handle) != RErr::Ok) {
    return -1;
  }
  return static_cast<int>(handle & INDEX_MASK);
}

inline RErr HandleTracker::retire(RHandle handle) {
  if (validate(handle) != RErr::Ok) {
    return RErr::BadHandle;
  }
  const uint16_t index = static_cast<uint16_t>(handle & INDEX_MASK);
  slots_[index].state = SlotState::Pending;
  return RErr::Ok;
}

inline RErr HandleTracker::reclaim(RHandle handle) {
  if (handle == 0) {
    return RErr::BadHandle;
  }
  const uint16_t index = static_cast<uint16_t>(handle & INDEX_MASK);
  if (static_cast<size_t>(index) >= slots_.size() || (handle >> 16u) == 0) {
    return RErr::BadHandle;
  }
  Slot& slot = slots_[index];
  const uint16_t generation = static_cast<uint16_t>(handle >> 16u);
  if (slot.state != SlotState::Pending || slot.generation != generation) {
    return RErr::BadHandle;
  }
  slot.state = SlotState::Free;
  free_indices_.push_back(index);
  return RErr::Ok;
}

// One instance per command buffer. All failures are sticky until reset(), and
// callers skip the corresponding native command when a method returns an error.
class CmdBindingState {
public:
  explicit CmdBindingState(const HandleTracker& handles);

  RErr bind_pipeline(RHandle pipeline);
  RErr bind_group(uint8_t group, RHandle handle);
  RErr bind_vertex(RHandle vertex);
  RErr bind_index(RHandle index);
  RErr validate_draw();
  void reset();

  RHandle pipeline() const {
    return pipeline_;
  }
  const std::array<RHandle, 2>& groups() const {
    return groups_;
  }
  RHandle vertex() const {
    return vertex_;
  }
  RHandle index() const {
    return index_;
  }
  RErr error() const {
    return error_;
  }

private:
  RErr fail(RErr error);

  const HandleTracker& handles_;
  RHandle pipeline_ = 0;
  std::array<RHandle, 2> groups_{};
  RHandle vertex_ = 0;
  RHandle index_ = 0;
  RErr error_ = RErr::Ok;
};

inline CmdBindingState::CmdBindingState(const HandleTracker& handles) : handles_(handles) {}

inline RErr CmdBindingState::bind_pipeline(RHandle pipeline) {
  if (error_ != RErr::Ok) {
    return error_;
  }
  if (handles_.validate(pipeline) != RErr::Ok) {
    return fail(RErr::BadHandle);
  }
  pipeline_ = pipeline;
  groups_.fill(0);
  return RErr::Ok;
}

inline RErr CmdBindingState::bind_group(uint8_t group, RHandle handle) {
  if (error_ != RErr::Ok) {
    return error_;
  }
  if (group >= groups_.size()) {
    return fail(RErr::BadState);
  }
  if (handles_.validate(handle) != RErr::Ok) {
    return fail(RErr::BadHandle);
  }
  groups_[group] = handle;
  return RErr::Ok;
}

inline RErr CmdBindingState::bind_vertex(RHandle vertex) {
  if (error_ != RErr::Ok) {
    return error_;
  }
  if (handles_.validate(vertex) != RErr::Ok) {
    return fail(RErr::BadHandle);
  }
  vertex_ = vertex;
  return RErr::Ok;
}

inline RErr CmdBindingState::bind_index(RHandle index) {
  if (error_ != RErr::Ok) {
    return error_;
  }
  if (handles_.validate(index) != RErr::Ok) {
    return fail(RErr::BadHandle);
  }
  index_ = index;
  return RErr::Ok;
}

inline RErr CmdBindingState::validate_draw() {
  if (error_ != RErr::Ok) {
    return error_;
  }
  if (pipeline_ == 0 || groups_[0] == 0 || vertex_ == 0 || index_ == 0) {
    return fail(RErr::BadState);
  }
  if (handles_.validate(pipeline_) != RErr::Ok || handles_.validate(groups_[0]) != RErr::Ok ||
    handles_.validate(vertex_) != RErr::Ok || handles_.validate(index_) != RErr::Ok ||
    (groups_[1] != 0 && handles_.validate(groups_[1]) != RErr::Ok)) {
    return fail(RErr::BadHandle);
  }
  return RErr::Ok;
}

inline void CmdBindingState::reset() {
  pipeline_ = 0;
  groups_.fill(0);
  vertex_ = 0;
  index_ = 0;
  error_ = RErr::Ok;
}

inline RErr CmdBindingState::fail(RErr error) {
  if (error_ == RErr::Ok) {
    error_ = error;
  }
  return error_;
}

} // namespace rhi::vulkan
