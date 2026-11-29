#include <gtest/gtest.h>

#include "camera.h"

#include <cmath>
#include <limits>

namespace {
void check_near(float actual, float expected, float tolerance = 1.0e-5F) {
  EXPECT_NEAR(actual, expected, tolerance);
}

void check_vec_near(const glm::vec3& actual, const glm::vec3& expected, float tolerance = 1.0e-5F) {
  EXPECT_NEAR(glm::length(actual - expected), 0.0F, tolerance);
}

float matrix_difference(const glm::mat4& left, const glm::mat4& right) {
  float difference = 0.0F;
  for (int column = 0; column < 4; ++column) {
    for (int row = 0; row < 4; ++row) {
      difference += std::abs(left[column][row] - right[column][row]);
    }
  }
  return difference;
}

void check_mat_near(const glm::mat4& left, const glm::mat4& right, float tolerance = 1.0e-5F) {
  EXPECT_NEAR(matrix_difference(left, right), 0.0F, tolerance);
}
} // namespace

TEST(camera_test, camera_center_and_corner_rays) {
  Camera camera;
  camera.target = glm::vec3(0.0F);
  camera.yaw = 0.0F;
  camera.pitch = 0.0F;
  camera.dist = 10.0F;
  camera.aspect = 1.0F;
  const glm::mat4 view_proj = camera.view_proj();

  const std::optional<PickRay> center = camera.pick_ray(320.0F, 240.0F, 640, 480);
  ASSERT_TRUE(center.has_value());
  check_near(center->origin.x, 0.0F);
  check_near(center->origin.y, 0.0F);
  check_near(center->origin.z, 9.9F);
  check_vec_near(center->direction, glm::vec3(0.0F, 0.0F, -1.0F));
  check_near(glm::length(center->direction), 1.0F);

  const glm::mat4 inverse_view_proj = glm::inverse(view_proj);
  const glm::vec4 far_homogeneous = inverse_view_proj * glm::vec4(0.0F, 0.0F, 1.0F, 1.0F);
  const glm::vec3 far_world = glm::vec3(far_homogeneous) / far_homogeneous.w;
  check_vec_near(center->direction, glm::normalize(far_world - center->origin));
  const glm::vec4 projected_near = view_proj * glm::vec4(center->origin, 1.0F);
  const glm::vec4 projected_far = view_proj * glm::vec4(far_world, 1.0F);
  check_near(projected_near.z / projected_near.w, 0.0F);
  check_near(projected_far.z / projected_far.w, 1.0F);

  const std::optional<PickRay> top_left = camera.pick_ray(0.0F, 0.0F, 640, 480);
  const std::optional<PickRay> bottom_right = camera.pick_ray(640.0F, 480.0F, 640, 480);
  ASSERT_TRUE(top_left.has_value());
  ASSERT_TRUE(bottom_right.has_value());
  EXPECT_LT(top_left->direction.x, 0.0F);
  EXPECT_GT(top_left->direction.y, 0.0F);
  EXPECT_LT(top_left->direction.z, 0.0F);
  EXPECT_GT(bottom_right->direction.x, 0.0F);
  EXPECT_LT(bottom_right->direction.y, 0.0F);
  EXPECT_LT(bottom_right->direction.z, 0.0F);
  check_near(glm::length(top_left->direction), 1.0F);
  check_near(glm::length(bottom_right->direction), 1.0F);
}

TEST(camera_test, camera_orbit_and_zoom) {
  Camera camera;
  camera.target = glm::vec3(1.0F, 2.0F, 3.0F);
  camera.yaw = 0.2F;
  camera.pitch = 0.4F;
  camera.dist = 8.0F;
  const glm::mat4 before_orbit = camera.view_proj();
  camera.orbit(0.3F, -0.1F);
  check_near(camera.yaw, 0.5F);
  check_near(camera.pitch, 0.3F);
  check_vec_near(camera.target, glm::vec3(1.0F, 2.0F, 3.0F));
  EXPECT_GT(matrix_difference(before_orbit, camera.view_proj()), 1.0e-6F);
  camera.orbit(0.0F, 10.0F);
  check_near(camera.pitch, 10.3F);

  camera.dist = 1.0F;
  camera.zoom(0.0F);
  check_near(camera.dist, Camera::MIN_DIST);
  camera.dist = 30.0F;
  camera.zoom(0.0F);
  check_near(camera.dist, Camera::MAX_DIST);
  camera.zoom(-100.0F);
  check_near(camera.dist, Camera::MAX_DIST);
  camera.zoom(100.0F);
  check_near(camera.dist, Camera::MIN_DIST);

  Camera direct_low;
  direct_low.dist = 1.0F;
  const glm::mat4 low_view_proj = direct_low.view_proj();
  direct_low.dist = Camera::MIN_DIST;
  check_mat_near(low_view_proj, direct_low.view_proj());
  Camera direct_high;
  direct_high.dist = 30.0F;
  const glm::mat4 high_view_proj = direct_high.view_proj();
  direct_high.dist = Camera::MAX_DIST;
  check_mat_near(high_view_proj, direct_high.view_proj());
}

TEST(camera_test, camera_aspect_updates) {
  Camera camera;
  const glm::mat4 initial = camera.view_proj();
  const float wide_aspect = 16.0F / 9.0F;
  camera.set_aspect(wide_aspect);
  check_near(camera.aspect, wide_aspect);
  const glm::mat4 wide = camera.view_proj();
  EXPECT_GT(matrix_difference(initial, wide), 1.0e-6F);
  const float expected_scale = 1.0F / (std::tan(glm::radians(45.0F) * 0.5F) * wide_aspect);
  check_near(wide[0][0], expected_scale);

  camera.set_aspect(0.0F);
  camera.set_aspect(-1.0F);
  camera.set_aspect(std::numeric_limits<float>::quiet_NaN());
  camera.set_aspect(std::numeric_limits<float>::infinity());
  check_near(camera.aspect, wide_aspect);
  check_mat_near(wide, camera.view_proj());
}

TEST(camera_test, camera_invalid_rays) {
  Camera camera;
  EXPECT_FALSE(camera.pick_ray(10.0F, 10.0F, 0, 100).has_value());
  EXPECT_FALSE(camera.pick_ray(10.0F, 10.0F, 100, 0).has_value());
  EXPECT_FALSE(camera.pick_ray(10.0F, 10.0F, -1, 100).has_value());
  EXPECT_FALSE(camera.pick_ray(10.0F, 10.0F, 100, -1).has_value());
  EXPECT_FALSE(camera.pick_ray(std::numeric_limits<float>::quiet_NaN(), 10.0F, 100, 100).has_value());
  EXPECT_FALSE(camera.pick_ray(10.0F, std::numeric_limits<float>::infinity(), 100, 100).has_value());

  const glm::mat4 singular(0.0F);
  EXPECT_FALSE(Camera::screen_ray(50.0F, 50.0F, 100, 100, singular).has_value());
  glm::mat4 non_finite(1.0F);
  non_finite[0][0] = std::numeric_limits<float>::infinity();
  EXPECT_FALSE(Camera::screen_ray(50.0F, 50.0F, 100, 100, non_finite).has_value());
}
