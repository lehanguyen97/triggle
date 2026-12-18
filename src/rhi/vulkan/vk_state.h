#pragma once

#include "rhi/rhi.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace rhi::vulkan {

inline constexpr uint32_t MAX_VERTEX_BUFFERS = 8;

inline bool validate_spirv_header(std::span<const std::byte> code) {
  if (code.size() < 5 * sizeof(uint32_t) || code.size() % sizeof(uint32_t) != 0) {
    return false;
  }
  uint32_t header[5]{};
  std::memcpy(header, code.data(), sizeof(header));
  return header[0] == SPIRV_MAGIC && header[3] != 0 && header[4] == 0;
}

inline Error validate_pipeline_bind_groups(size_t layout_count, uint32_t push_uniform_size) {
  if (push_uniform_size > MAX_PUSH_UNIFORM_SIZE) {
    return Error::Unsupported;
  }
  const size_t max_user_groups = push_uniform_size > 0 ? (MAX_BIND_GROUPS - 1) : MAX_BIND_GROUPS;
  if (layout_count > max_user_groups) {
    return Error::Unsupported;
  }
  return Error::Ok;
}

// Device-wide logical handle pool. A retired slot stays unavailable until reclaim().
class HandleTracker {
public:
  uint32_t allocate_raw();

  template <typename Tag> Handle<Tag> allocate() {
    return Handle<Tag>{allocate_raw()};
  }

  Error validate_raw(uint32_t raw) const;
  int get_index_raw(uint32_t raw) const;
  Error retire_raw(uint32_t raw);
  Error reclaim_raw(uint32_t raw);

  template <typename Tag> Error validate(Handle<Tag> handle) const {
    return validate_raw(handle.raw);
  }
  template <typename Tag> int get_index(Handle<Tag> handle) const {
    return get_index_raw(handle.raw);
  }
  template <typename Tag> Error retire(Handle<Tag> handle) {
    return retire_raw(handle.raw);
  }
  template <typename Tag> Error reclaim(Handle<Tag> handle) {
    return reclaim_raw(handle.raw);
  }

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

inline uint32_t HandleTracker::allocate_raw() {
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
    return (generation << 16u) | static_cast<uint32_t>(index);
  }
}

inline Error HandleTracker::validate_raw(uint32_t raw) const {
  if (raw == 0) {
    return Error::BadHandle;
  }
  const uint16_t index = static_cast<uint16_t>(raw & INDEX_MASK);
  if (static_cast<size_t>(index) >= slots_.size()) {
    return Error::BadHandle;
  }
  const Slot& slot = slots_[index];
  const uint16_t generation = static_cast<uint16_t>(raw >> 16u);
  if (slot.state != SlotState::Active || slot.generation != generation) {
    return Error::BadHandle;
  }
  return Error::Ok;
}

inline int HandleTracker::get_index_raw(uint32_t raw) const {
  if (validate_raw(raw) != Error::Ok) {
    return -1;
  }
  return static_cast<int>(raw & INDEX_MASK);
}

inline Error HandleTracker::retire_raw(uint32_t raw) {
  if (validate_raw(raw) != Error::Ok) {
    return Error::BadHandle;
  }
  const uint16_t index = static_cast<uint16_t>(raw & INDEX_MASK);
  slots_[index].state = SlotState::Pending;
  return Error::Ok;
}

inline Error HandleTracker::reclaim_raw(uint32_t raw) {
  if (raw == 0) {
    return Error::BadHandle;
  }
  const uint16_t index = static_cast<uint16_t>(raw & INDEX_MASK);
  if (static_cast<size_t>(index) >= slots_.size() || (raw >> 16u) == 0) {
    return Error::BadHandle;
  }
  Slot& slot = slots_[index];
  const uint16_t generation = static_cast<uint16_t>(raw >> 16u);
  if (slot.state != SlotState::Pending || slot.generation != generation) {
    return Error::BadHandle;
  }
  slot.state = SlotState::Free;
  free_indices_.push_back(index);
  return Error::Ok;
}

// Per-pass binding state. Errors are sticky until reset().
class CmdBindingState {
public:
  explicit CmdBindingState(const HandleTracker& handles);

  Error bind_pipeline(GraphicsPipeline pipeline);
  Error bind_group(uint32_t set, BindGroup group);
  Error bind_vertex_buffer(uint32_t slot, Buffer buffer);
  Error bind_index_buffer(Buffer buffer, IndexType type);
  Error validate_draw(bool indexed);
  void reset();

  GraphicsPipeline pipeline() const {
    return pipeline_;
  }
  const std::array<BindGroup, MAX_BIND_GROUPS>& groups() const {
    return groups_;
  }
  const std::array<Buffer, MAX_VERTEX_BUFFERS>& vertex_buffers() const {
    return vertex_buffers_;
  }
  Buffer index_buffer() const {
    return index_buffer_;
  }
  IndexType index_type() const {
    return index_type_;
  }
  Error error() const {
    return error_;
  }

private:
  Error fail(Error error);

  const HandleTracker& handles_;
  GraphicsPipeline pipeline_{};
  std::array<BindGroup, MAX_BIND_GROUPS> groups_{};
  std::array<Buffer, MAX_VERTEX_BUFFERS> vertex_buffers_{};
  Buffer index_buffer_{};
  IndexType index_type_ = IndexType::Uint16;
  Error error_ = Error::Ok;
};

inline CmdBindingState::CmdBindingState(const HandleTracker& handles) : handles_(handles) {}

inline Error CmdBindingState::bind_pipeline(GraphicsPipeline pipeline) {
  if (error_ != Error::Ok) {
    return error_;
  }
  if (handles_.validate(pipeline) != Error::Ok) {
    return fail(Error::BadHandle);
  }
  pipeline_ = pipeline;
  groups_.fill({});
  return Error::Ok;
}

inline Error CmdBindingState::bind_group(uint32_t set, BindGroup group) {
  if (error_ != Error::Ok) {
    return error_;
  }
  if (set >= MAX_BIND_GROUPS) {
    return fail(Error::BadState);
  }
  if (handles_.validate(group) != Error::Ok) {
    return fail(Error::BadHandle);
  }
  groups_[set] = group;
  return Error::Ok;
}

inline Error CmdBindingState::bind_vertex_buffer(uint32_t slot, Buffer buffer) {
  if (error_ != Error::Ok) {
    return error_;
  }
  if (slot >= MAX_VERTEX_BUFFERS) {
    return fail(Error::BadState);
  }
  if (handles_.validate(buffer) != Error::Ok) {
    return fail(Error::BadHandle);
  }
  vertex_buffers_[slot] = buffer;
  return Error::Ok;
}

inline Error CmdBindingState::bind_index_buffer(Buffer buffer, IndexType type) {
  if (error_ != Error::Ok) {
    return error_;
  }
  if (handles_.validate(buffer) != Error::Ok) {
    return fail(Error::BadHandle);
  }
  index_buffer_ = buffer;
  index_type_ = type;
  return Error::Ok;
}

inline Error CmdBindingState::validate_draw(bool indexed) {
  if (error_ != Error::Ok) {
    return error_;
  }
  if (!pipeline_) {
    return fail(Error::BadState);
  }
  if (handles_.validate(pipeline_) != Error::Ok) {
    return fail(Error::BadHandle);
  }
  for (const BindGroup& group : groups_) {
    if (group && handles_.validate(group) != Error::Ok) {
      return fail(Error::BadHandle);
    }
  }
  for (const Buffer& vb : vertex_buffers_) {
    if (vb && handles_.validate(vb) != Error::Ok) {
      return fail(Error::BadHandle);
    }
  }
  if (indexed) {
    if (!index_buffer_) {
      return fail(Error::BadState);
    }
    if (handles_.validate(index_buffer_) != Error::Ok) {
      return fail(Error::BadHandle);
    }
  }
  return Error::Ok;
}

inline void CmdBindingState::reset() {
  pipeline_ = {};
  groups_.fill({});
  vertex_buffers_.fill({});
  index_buffer_ = {};
  index_type_ = IndexType::Uint16;
  error_ = Error::Ok;
}

inline Error CmdBindingState::fail(Error error) {
  if (error_ == Error::Ok) {
    error_ = error;
  }
  return error_;
}

} // namespace rhi::vulkan
