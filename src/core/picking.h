#pragma once
#include <glm/glm.hpp>

struct Board;

struct PickRay {
  glm::vec3 origin;
  glm::vec3 direction; // non-zero; need not be normalized
};

struct PickHit {
  int peg = -1;
  float t = -1.0f; // hit position = ray.origin + t * ray.direction
};

// Return the nearest non-negative t, t=0 for initial overlap, and the lowest
// peg index on equal-t ties. Queries do not mutate Board or advance a simulation.
class PegPicker {
public:
  virtual ~PegPicker() = default;
  virtual PickHit pick_peg(const PickRay& ray) = 0;
};

// Default backend: static sphere colliders and analytic ray/sphere queries.
// The Board must outlive the picker; recreate the picker for a different Board.
class AnalyticPegPicker final : public PegPicker {
public:
  explicit AnalyticPegPicker(const Board& board, float peg_radius, float radius_scale = 2.5f);
  PickHit pick_peg(const PickRay& ray) override;

private:
  const Board* board;
  float peg_radius;
  float radius_scale;
};
