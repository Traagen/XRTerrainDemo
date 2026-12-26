#pragma once
#include <random>
#include <vector>

// Adds random bumps to a grid, up to the strength either way. They are about as large as a cell, in samples.
void addBumps(std::vector<float>& grid, unsigned columns, unsigned rows, float cell, float strength, std::mt19937& random);
