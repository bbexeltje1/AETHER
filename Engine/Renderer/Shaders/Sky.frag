#version 450

layout(location = 0) in vec2 v_ndc;
layout(location = 0) out vec4 out_color;

layout(push_constant) uniform SkyFrame {
    mat4 inverse_view_projection;
    // xyz = unit direction toward the star, w = angular radius in radians.
    vec4 sun_direction_angular_radius;
    // rgb = star colour, a = intensity.
    vec4 sun_color_intensity;
} sky;

float hash13(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

void main() {
    // Reconstruct the world-space view ray. The renderer builds a rotation-only
    // view, so the near point is effectively the eye at the origin.
    vec4 near_point = sky.inverse_view_projection * vec4(v_ndc, 0.0, 1.0);
    vec4 far_point = sky.inverse_view_projection * vec4(v_ndc, 1.0, 1.0);
    vec3 direction = normalize(far_point.xyz / far_point.w -
                               near_point.xyz / near_point.w);

    // Deep space background. Slightly blue so the planet's night side reads as
    // a silhouette rather than a hole.
    vec3 color = vec3(0.004, 0.006, 0.014);

    // Deterministic star field: one candidate per quantized direction cell.
    // Because it is a function of direction, stars stay fixed to the sky as the
    // camera moves instead of sliding across the screen.
    vec3 cell = floor(direction * 900.0);
    float star = hash13(cell);
    float star_brightness = smoothstep(0.9974, 1.0, star);
    color += vec3(star_brightness) * 1.6;

    // Sun disk plus a small bloom. The angular radius is authored per system,
    // so a distant star can be a point and a close one can fill the sky.
    vec3 sun = normalize(sky.sun_direction_angular_radius.xyz);
    float cos_angle = dot(direction, sun);
    float cos_radius = cos(sky.sun_direction_angular_radius.w);
    float disk = smoothstep(cos_radius, cos_radius + 0.000015, cos_angle);
    float glow = pow(max(cos_angle, 0.0), 768.0) * 0.25;
    color += sky.sun_color_intensity.rgb * sky.sun_color_intensity.a * (disk + glow);

    out_color = vec4(color, 1.0);
}
