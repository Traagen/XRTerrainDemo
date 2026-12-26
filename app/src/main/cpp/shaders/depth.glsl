// The last few live depth images, compared with the room mesh. Set DEPTH_SET before including this.
// Matches Header in LiveDepth.cpp.
const int kImages = 6;
struct DepthView {
    mat4 toCamera, fromCamera;  // between terrain space and the depth camera's
    vec4 tangents;              // of its field of view: left, right, up, down
};
layout(std430, set = DEPTH_SET, binding = 0) readonly buffer DepthHeader {
    DepthView views[2 * kImages];  // left then right for each image
    mat4 worldToTerrain;
    float weights[kImages];        // 0 for images that aren't there
    int slots[kImages];            // where each image is in the buffer below
    vec2 terrainSize;
    int resolution;
} header;
// For each slot, two maps with a left and a right view. 0 means unknown.
layout(std430, set = DEPTH_SET, binding = 1) readonly buffer Depths { float depths[]; };
const int kNew = 0;      // the distance to real things that the mesh doesn't have, or infinity
const int kNearest = 1;  // the distance to the nearest real thing around each pixel

float depthAt(int image, int map, ivec2 pixel) {
    int layer = 4 * header.slots[image] + 2 * map + gl_ViewIndex;
    return depths[(layer * header.resolution + pixel.y) * header.resolution + pixel.x];
}

// The tangents of the top left corner of a view, and from there to the bottom right.
vec4 frame(DepthView view) { return vec4(view.tangents.xz, view.tangents.yw - view.tangents.xz); }

// Where a point in the depth camera's space is in the image, with pixel centres at whole numbers.
// False if it is outside.
bool toPixel(DepthView view, vec3 p, out vec2 pixel) {
    if (p.z > -0.05) return false;
    vec4 f = frame(view);
    pixel = (p.xy / -p.z - f.xy) / f.zw * header.resolution - 0.5;
    return all(greaterThan(pixel, vec2(-0.5))) && all(lessThan(pixel, vec2(header.resolution - 0.5)));
}
