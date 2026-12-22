#pragma once

// Paints snow on the Haven's buildings, roads, rocks and plants: takes the game's own textures from the asset bundles
// it has downloaded, and covers what faces up. The result holds the game's artwork, so it stays in memory.

#include "haven/theme_file.h"

#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

// The folders at or directly inside `folder` that hold the Haven's asset bundles, last changed first.
std::vector<std::filesystem::path> FindHavenCaches(const std::filesystem::path& folder);

// Several threads may use one at once.
class HavenSnowPainter
{
public:
  // Looks through the game's asset cache: the folder that holds prefab_planetary_1300107_textures. Reads about 150 MB.
  explicit HavenSnowPainter(const std::filesystem::path& cache);

  // The names of the textures that can be painted, in lower case.
  std::vector<std::string> Names() const;
  // The textures that Paint paints along with this one, itself included.
  std::vector<std::string> Together(const std::string& name) const;
  // Paints a texture, and those that belong with it. Throws std::runtime_error when the game's files cannot be used.
  std::vector<std::pair<std::string, HavenThemeImage>> Paint(const std::string& name) const;

  // Prepares what every painting needs, which takes a moment, ahead of the first one.
  static void Warm();

private:
  struct Job {
    std::vector<std::filesystem::path> bundles;
    // One building, rather than the ground and what lies on it.
    bool building = false;
  };
  void AddJob(Job job);

  std::vector<Job>              jobs_;
  std::map<std::string, size_t> job_of_;
};
