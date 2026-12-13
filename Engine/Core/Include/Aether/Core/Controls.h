#pragma once

#include <Aether/Core/Math.h>

namespace aether {

/// The player's look direction, as one value.
///
/// Yaw and pitch were previously loose floats, which let the sign convention of
/// the horizontal basis be decided independently in two places: the camera built
/// `forward` from them, and movement built `right` by hand. Those two disagreed,
/// so A and D were mirrored. Deriving everything from one place makes that class
/// of bug unrepresentable.
struct ViewAngles {
    f32 yaw = 0.0f;   ///< radians. Increasing yaw turns left (see below).
    f32 pitch = 0.0f; ///< radians. Positive looks up.

    /// Forward unit vector on the ground plane: (sin yaw, 0, cos yaw).
    Vec3 forward() const;

    /// Forward including pitch, for the camera.
    Vec3 look_direction() const;

    /// Right unit vector on the ground plane, `forward x up`.
    ///
    /// The world is right-handed and Y-up, so with `up = (0,1,0)`:
    ///     forward x up = (cos yaw, 0, -sin yaw)
    /// which is the opposite of what the game used to compute by hand. Pressing D
    /// therefore moved the player left.
    Vec3 right() const;

    /// Basis for planar movement: unit vectors, orthogonal, right-handed.
    struct Basis {
        Vec3 forward{0.0f, 0.0f, 1.0f};
        Vec3 right{-1.0f, 0.0f, 0.0f};
    };
    Basis planar_basis() const;

    /// Applies a look delta in radians. Pitch is clamped so the camera cannot flip
    /// over the pole.
    void look(f32 delta_yaw, f32 delta_pitch, f32 pitch_min = -1.15f, f32 pitch_max = 0.55f);

    /// Which way the view turned for a given yaw change: +1 left, -1 right.
    static constexpr f32 yaw_handedness() { return 1.0f; }
};

/// A planar movement request as axis pairs, exactly as the keys arrive.
///
/// `lateral` is +1 for the key the player considers "right" and `forward` is +1
/// for "forward". Turning this into a world vector is the only thing allowed to
/// decide the sign convention, and it does so through ViewAngles::right().
struct MoveInput {
    f32 lateral = 0.0f; ///< [-1,1], +1 = the right-hand key
    f32 forward = 0.0f; ///< [-1,1], +1 = the forward key

    /// World-space horizontal direction, normalised. Zero when there is no input,
    /// and never longer than 1 for diagonal input.
    Vec3 to_world(const ViewAngles& view) const;

    bool idle() const;
};

/// Steering, expressed the way a driver thinks about it rather than the way the
/// physics computes it.
///
/// Jolt's vehicle controller uses +1 for a right turn and expects a "throttle"
/// that is positive when driving forward, with its own internal notion of which
/// axis is which. Handing that a camera-space velocity vector is what produced
/// the old `throttle = -desired.z`, which only worked when the vehicle happened
/// to face world -Z.
struct SteeringHint {
    f32 throttle = 0.0f; ///< [-1,1], +1 drives forward
    /// [-1,1], +1 steers to the player's right.
    ///
    f32 steering = 0.0f;
    f32 brake = 0.0f;    ///< [0,1]

    /// True when no drive or steer is requested. The parking brake does not count:
    /// an idle vehicle is still braking, and callers branch on the drive request.
    bool idle() const;
};

/// Why a driver's "forward" is the camera's forward, not the vehicle's nose.
///
/// The two mappings look similar and behave completely differently, which is why
/// getting this wrong is a recurring bug:
///
///   * `steering_from_move`, below, is for a keyboard-only machine. A and D mean
///     "turn the vehicle", so the request is interpreted against the vehicle's
///     own heading and the vehicle follows its nose wherever it points.
///   * `drive_towards`, at the bottom, is for a mouse-look game. The player aims
///     the camera and presses W to go that way, so A and D mean "strafe in view
///     space" and the vehicle must turn towards the camera. Using the first for a
///     mouse-look game makes A and D appear to do nothing useful: pressing D
///     turns the machine right regardless of where the player is looking, so the
///     steering stops being a way to direct the vehicle and becomes a way to
///     re-aim it.
///
/// Converts a world-space movement request into steering for a vehicle whose
/// heading is `heading_forward` (a unit vector on the ground plane).
///
/// Throttle comes from how much of the request points along the vehicle's nose,
/// and steering from how much points across it. That is independent of the
/// vehicle's yaw in world space, which the old camera-space mapping was not.
///
/// The steer sign follows what the player would call left and right, taken from
/// `driver_right` -- the direction the player regards as "right" on screen, which
/// is the camera's right vector. Passing the vehicle's own right-hand side
/// inverts steering, because the vehicle faces the camera.
SteeringHint steering_from_move(const Vec3& desired_world_direction,
                                const Vec3& heading_forward,
                                const Vec3& driver_right,
                                f32 brake_deadzone = 0.01f);

/// Control for a mouse-look vehicle: turn towards the direction the player is
/// asking for, and drive forward at the same time.
///
/// `desired` is a camera-relative move request (see `MoveInput::to_world`), so W
/// means "away from the camera" and D means "towards the camera's right". The
/// result steers the machine towards that direction, scaled by how far it is off
/// the nose, which is how driving in a third-person game is expected to work:
/// point the camera where you want to go and hold W.
///
/// Two details are load-bearing:
///
///   * When there is no input, the throttle is zero and the brake is lightly
///     applied, so the machine stops instead of idling forward.
///   * Reverse is entered by asking for a direction more than 90 degrees behind
///     the nose. The steering is mirrored so that pulling the stick back and to
///     the right still swings the machine's tail the way the player expects.
SteeringHint drive_towards(const Vec3& desired_world_direction,
                           const Vec3& heading_forward,
                           const Vec3& driver_right,
                           f32 turn_gain = 1.6f,
                           f32 brake_deadzone = 0.01f);

/// Terrain pitch probe for a vehicle: the up-slope of the ground ahead, in
/// radians, positive when the nose points uphill.
///
/// Rollover is not solved by damping; it is solved by the driver being able to
/// feel the slope and by Jolt's own pitch/roll limit. This is the input part.
f32 slope_ahead(f32 centre_height, f32 ahead_height, f32 probe_distance_m);

} // namespace aether
