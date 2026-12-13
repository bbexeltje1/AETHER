#version 450

layout(location = 0) in vec3 local_position_m;
layout(location = 1) in vec3 local_normal;
layout(location = 2) in vec3 terrain_direction;
layout(location = 3) in float terrain_height_normalized;
layout(location = 4) in vec4 terrain_albedo;
layout(location = 5) in float terrain_roughness;
layout(location = 6) in float terrain_water;
layout(location = 7) in vec3 morph_offset_m;
// Surface normal at the parent LOD's coarser sampling scale, for shading blend.
layout(location = 8) in vec3 parent_normal;

layout(location = 0) out vec3 world_normal;
layout(location = 1) out vec3 direction;
layout(location = 2) out float normalized_height;
layout(location = 3) out vec3 relative_position;
layout(location = 4) out vec4 albedo;
layout(location = 5) out float roughness;
layout(location = 6) out float water;

layout(push_constant) uniform TerrainFrame {
    mat4 view_projection;
    vec4 patch_origin_relative_m;
    vec4 light_direction_and_height_scale;
    vec4 body_rotation_xyzw;
    // x = geomorph weight in [0, 1]; 1 is the parent LOD's coarse shape.
    vec4 morph; 
} frame;

// Rotate by a unit quaternion (x, y, z, w). Cheaper than uploading a matrix
// and keeps the push-constant block below Vulkan's 128-byte minimum.
vec3 rotate_by_quaternion(vec4 q, vec3 v) {
    return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

void main() {
    // Geomorphing: pull this patch's detail toward the parent's surface as the
    // weight rises. At weight 1 the geometry matches the coarser mesh exactly
    // (PlanetPatchBuilder computes the offsets by bilinear interpolation of the
    // parent lattice), which removes the LOD crack without a stitch pass.
    const float morph_weight = clamp(frame.morph.x, 0.0, 1.0);
    vec3 morphed_local = local_position_m + morph_offset_m * morph_weight;
    vec3 rotated_local = rotate_by_quaternion(frame.body_rotation_xyzw, morphed_local);
    relative_position = frame.patch_origin_relative_m.xyz + rotated_local;
    gl_Position = frame.view_projection * vec4(relative_position, 1.0);
    // Blend the shading normal the same way the geometry is blended. Positions alone
    // morph, so without this the lighting pops at an LOD transition: the shape slides
    // smoothly while the normals snap between two sampling scales.
    //
    // The two normals are both outward-facing, so they cannot cancel; normalising the
    // blend is therefore safe. A degenerate vertex would still produce NaN here and
    // render as a black or garbage pixel, so fall back to the detail normal whenever
    // the blend collapses. This guard has never been exercised on screen - there is no
    // Vulkan ICD in the verification environment - but it costs one dot product.
    const vec3 blended_normal = mix(local_normal, parent_normal, morph_weight);
    const float blended_length_squared = dot(blended_normal, blended_normal);
    const vec3 morphed_normal = blended_length_squared > 1.0e-12
        ? blended_normal * inversesqrt(blended_length_squared)
        : normalize(local_normal);
    world_normal = normalize(rotate_by_quaternion(frame.body_rotation_xyzw, morphed_normal));
    direction = normalize(rotate_by_quaternion(frame.body_rotation_xyzw, terrain_direction));
    normalized_height = terrain_height_normalized;
    albedo = terrain_albedo;
    roughness = clamp(terrain_roughness, 0.02, 1.0);
    water = clamp(terrain_water, 0.0, 1.0);
}
