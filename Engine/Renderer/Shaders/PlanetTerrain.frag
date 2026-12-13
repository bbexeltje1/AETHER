#version 450

layout(location = 0) in vec3 world_normal;
layout(location = 1) in vec3 direction;
layout(location = 2) in float normalized_height;
layout(location = 3) in vec3 relative_position;
layout(location = 4) in vec4 albedo;
layout(location = 5) in float roughness;
layout(location = 6) in float water;
layout(location = 0) out vec4 out_color;

layout(push_constant) uniform TerrainFrame {
    mat4 view_projection;
    vec4 patch_origin_relative_m;
    vec4 light_direction_and_height_scale;
    vec4 body_rotation_xyzw;
} frame;

void main() {
    vec3 n = normalize(world_normal);
    vec3 sun = normalize(frame.light_direction_and_height_scale.xyz);
    const float sun_amount = max(dot(n, sun), 0.0);

    // Per-vertex biome tint already encodes water/ice/forest/rock variation.
    // Slope darkening is only a subtle multiplier; it must not erase the biome.
    float slope = 1.0 - max(dot(n, normalize(direction)), 0.0);
    vec3 surface = albedo.rgb * mix(1.0, 0.82, smoothstep(0.25, 0.75, slope));

    vec3 ambient = surface * 0.14;
    vec3 diffuse = surface * 0.86 * sun_amount;

    // A cheap Blinn-Phong lobe gives water and ice a readable highlight. Water
    // uses a stronger, tighter lobe; land stays mostly matte.
    vec3 view_dir = normalize(-relative_position);
    vec3 half_dir = normalize(sun + view_dir);
    float shininess = mix(24.0, 220.0, 1.0 - roughness);
    float specular = pow(max(dot(n, half_dir), 0.0), shininess);
    specular *= (1.0 - roughness) * mix(0.10, 0.85, water);

    out_color = vec4(ambient + diffuse + vec3(specular), 1.0);
}
