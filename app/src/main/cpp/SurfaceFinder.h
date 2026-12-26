#pragma once
#include "SceneMesh.h"
#include "Surface.h"

// Finds level, upward-facing areas in the room mesh, largest first. This is the counterpart of the
// original's PlaneFinding code. The mesh must be in a space with +y up.
std::vector<Surface> findSurfaces(const std::vector<SceneMesh::Submesh>& mesh);

// Replaces new surfaces with their old versions where little has changed, so that outlines
// don't shift each time the headset refines its mesh.
void keepUnchanged(std::vector<Surface>& surfaces, const std::vector<Surface>& old);
