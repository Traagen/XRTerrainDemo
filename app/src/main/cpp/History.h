#pragma once
#include "Terrain.h"
#include <vector>

// The terrains that the user had before, to go back to. Every version describes its terrain completely.
class History {
public:
    struct Version {
        GeneratorSettings settings;
        unsigned seed = 0;
        float width = 0, depth = 0;  // 0 where the user can't change them
        bool operator==(const Version&) const = default;
    };

    // Call this after everything that may have changed the terrain.
    void record(const Version& version) {
        if (!m_versions.empty()) {
            // The speed makes no other terrain, so it isn't worth going back for.
            m_versions.back().settings.speed = version.settings.speed;
            if (m_versions.back() == version) return;
            if (m_versions.size() == kMost) m_versions.erase(m_versions.begin());
        }
        m_versions.push_back(version);
    }
    bool canUndo() const { return m_versions.size() > 1; }
    // Forgets the newest version, and returns the one before it. Only if there is one.
    const Version& undo() {
        const float speed = m_versions.back().settings.speed;
        m_versions.pop_back();
        m_versions.back().settings.speed = speed;
        return m_versions.back();
    }

private:
    static constexpr size_t kMost = 100;
    std::vector<Version> m_versions;  // the newest is what the user sees
};
