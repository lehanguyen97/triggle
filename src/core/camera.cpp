#include "camera.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace {
constexpr float VERTICAL_FOV_DEGREES = 45.0F;
constexpr float NEAR_PLANE = 0.1F;
constexpr float FAR_PLANE = 100.0F;

bool finite_vec3(const glm::vec3& value) {
  return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool unproject_to_world(const glm::mat4& inverse_view_proj, const glm::vec4& clip_position, glm::vec3& world) {
  const glm::vec4 homogeneous = inverse_view_proj * clip_position;
  if (!std::isfinite(homogeneous.w) || homogeneous.w == 0.0F) {
    return false;
  }
  world = glm::vec3(homogeneous) / homogeneous.w;
  return finite_vec3(world);
}
} // namespace

float Camera::clamped_dist(float distance) {
  return std::clamp(distance, MIN_DIST, MAX_DIST);
}

void Camera::orbit(float delta_yaw, float delta_pitch) {
  yaw += delta_yaw;
  pitch += delta_pitch;
}

void Camera::zoom(float delta) {
  dist = clamped_dist(dist - delta);
}

void Camera::set_aspect(float new_aspect) {
  if (new_aspect > 0.0F && std::isfinite(new_aspect)) {
    aspect = new_aspect;
  }
}

glm::mat4 Camera::view_proj() const {
  const float distance = clamped_dist(dist);
  const float cos_pitch = std::cos(pitch);
  const glm::vec3 position = target +
    glm::vec3(distance * cos_pitch * std::sin(yaw), distance * std::sin(pitch), distance * cos_pitch * std::cos(yaw));
  const glm::mat4 view = glm::lookAt(position, target, glm::vec3(0.0F, 1.0F, 0.0F));
  const glm::mat4 projection = glm::perspective(glm::radians(VERTICAL_FOV_DEGREES), aspect, NEAR_PLANE, FAR_PLANE);
  return projection * view;
}

std::optional<PickRay> Camera::pick_ray(float pixel_x, float pixel_y, int framebuffer_width,
  int framebuffer_height) const {
  return screen_ray(pixel_x, pixel_y, framebuffer_width, framebuffer_height, view_proj());
}

std::optional<PickRay> Camera::screen_ray(float pixel_x, float pixel_y, int framebuffer_width, int framebuffer_height,
  const glm::mat4& view_proj) {
  if (framebuffer_width <= 0 || framebuffer_height <= 0 || !std::isfinite(pixel_x) || !std::isfinite(pixel_y)) {
    return std::nullopt;
  }
  const float determinant = glm::determinant(view_proj);
  if (!std::isfinite(determinant) || determinant == 0.0F) {
    return std::nullopt;
  }

  const float ndc_x = 2.0F * pixel_x / static_cast<float>(framebuffer_width) - 1.0F;
  const float ndc_y = 1.0F - 2.0F * pixel_y / static_cast<float>(framebuffer_height);
  const glm::mat4 inverse_view_proj = glm::inverse(view_proj);
  glm::vec3 near_world{};
  glm::vec3 far_world{};
  if (!unproject_to_world(inverse_view_proj, glm::vec4(ndc_x, ndc_y, 0.0F, 1.0F), near_world) ||
    !unproject_to_world(inverse_view_proj, glm::vec4(ndc_x, ndc_y, 1.0F, 1.0F), far_world)) {
    return std::nullopt;
  }

  const glm::vec3 direction = far_world - near_world;
  const float direction_length_squared = glm::dot(direction, direction);
  if (!std::isfinite(direction_length_squared) || direction_length_squared <= 0.0F) {
    return std::nullopt;
  }
  return PickRay{near_world, direction / std::sqrt(direction_length_squared)};
}
