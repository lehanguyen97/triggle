#pragma once

#include <glm/glm.hpp>
#include <optional>

#include "picking.h"

class Camera {
public:
  static constexpr float MIN_DIST = 4.0F;
  static constexpr float MAX_DIST = 25.0F;

  glm::vec3 target{0.0F};
  float yaw = 0.0F;
  float pitch = 0.9F;
  float dist = 12.0F;
  float aspect = 1.0F;

  Camera() = default;

  void orbit(float delta_yaw, float delta_pitch);
  void zoom(float delta);
  void set_aspect(float new_aspect);

  glm::mat4 view_proj() const;
  std::optional<PickRay> pick_ray(float pixel_x, float pixel_y, int framebuffer_width, int framebuffer_height) const;

  static std::optional<PickRay> screen_ray(float pixel_x, float pixel_y, int framebuffer_width, int framebuffer_height,
    const glm::mat4& view_proj);

private:
  static float clamped_dist(float distance);
};
