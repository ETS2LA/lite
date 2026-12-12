#include "ACC/acceleration_planner.h"

#include <algorithm>
#include <cmath>

using namespace std;


namespace {

// road is free, maximum acceleration, tapered with (speed / set speed)^4
constexpr float free_maximum_acceleration = 1.5f;
constexpr float speed_exponent = 4.0f;
constexpr float free_comfortable_deceleration = 1.5f;

// following
constexpr float standstill_gap = 4.0f;
constexpr float stop_margin = 1.0f;
constexpr float time_gap = 1.5f;
constexpr float comfortable_deceleration = 1.5f;
// how much the constant acceleration heuristic is trusted
constexpr float coolness = 0.99f;
// how much stronger than the constant acceleration heuristic the blend may brake
constexpr float blend_scale = 0.1f;

// time the vehicle needs until a changed command shows in the acceleration
constexpr float reaction_seconds = 0.35f;

constexpr float strongest_deceleration = 8.0f;
constexpr float moderate_deceleration = 3.0f;

// jerk limits of the command
constexpr float jerk_braking_soft = 1.0f;
constexpr float jerk_braking_urgent = 6.0f;
constexpr float jerk_braking_emergency = 20.0f;
constexpr float emergency_deceleration = 5.0f;
// a predicted conflict counts after it was predicted this long and from this deceleration on
constexpr float conflict_presence_seconds = 0.0f;
constexpr float conflict_minimum_deceleration = 1.0f;
// below this speed the vehicle is released at once when the road is clear
constexpr float standstill_speed = 1.0f;
constexpr float jerk_release = 2.5f;
constexpr float jerk_accelerating = 1.5f;

// the stop distance used for the deceleration never gets smaller than this
constexpr float stop_minimum_distance = 0.5f;
// a vehicle that stands (or is slower than the stop speed) this close to the stop line does not accelerate again, it would overshoot the line
constexpr float stop_restart_distance = 3.0f;

// a lead that disappears from the detection is kept for this long
constexpr float lead_hold_seconds = 0.5f;
// a lead only counts after it has been detected without a gap for this long, so that single
// wrong detections cannot cause braking, and only a lead that was seen this long is held
constexpr float lead_presence_seconds = 0.0f;
constexpr float lead_hold_presence_seconds = 1.0f;
}


void AccelerationPlanner::reset() {
    command_ = 0.0f;
    has_held_lead_ = false;
    held_seconds_ = 0.0f;
    presence_seconds_ = 0.0f;
    conflict_seconds_ = 0.0f;
}


PlannerOutput AccelerationPlanner::update(const PlannerInput& input) {
    PlannerOutput output;
    const float dt = clamp(input.dt, 0.001f, 0.2f);
    const float speed = max(input.ego_speed, 0.0f);
    const float set_speed = max(input.set_speed, 1.0f);

    bool has_lead = input.has_lead;
    float gap = input.gap;
    float lead_speed = max(input.lead_speed, 0.0f);
    float lead_acceleration = input.lead_acceleration;
    presence_seconds_ = input.has_lead ? presence_seconds_ + dt : 0.0f;
    if (has_lead && presence_seconds_ < lead_presence_seconds) {
        has_lead = false;
    }
    if (has_lead) {
        has_held_lead_ = presence_seconds_ >= lead_hold_presence_seconds;
        held_gap_ = gap;
        held_speed_ = lead_speed;
        held_acceleration_ = lead_acceleration;
        held_seconds_ = 0.0f;
    } else if (has_held_lead_) {
        held_seconds_ += dt;
        if (held_seconds_ > lead_hold_seconds) {
            has_held_lead_ = false;
        } else {
            // the lead keeps its speed, only the gap changes
            held_gap_ -= (speed - held_speed_) * dt;
            has_lead = true;
            gap = held_gap_;
            lead_speed = held_speed_;
            lead_acceleration = 0.0f;
        }
    }

    // above the set speed the vehicle slows down proportionally, limited to a comfortable value
    const float free_acceleration = speed > set_speed ?
        -min(free_comfortable_deceleration, 0.5f * (speed - set_speed)) :
        free_maximum_acceleration * (1.0f - pow(speed / set_speed, speed_exponent));

    float desired = free_acceleration;
    if (has_lead) {
        gap = max(gap, 0.1f);
        const float closing_speed = speed - lead_speed;

        const float desired_gap = standstill_gap + stop_margin + speed * time_gap +
            speed * closing_speed / (2.0f * sqrt(free_maximum_acceleration * comfortable_deceleration));
        const float free_term = pow(speed / set_speed, speed_exponent);
        const float gap_term = pow(max(desired_gap, 0.0f) / gap, 2.0f);
        // Only the larger of the two terms counts instead of their sum. With the
        // sum the gap term holds the vehicle below the set speed even when the lead
        // is far away, so a big gap is never closed (e.g. 3 km/h under the set speed at 80 m).
        const float idm = free_maximum_acceleration * (1.0f - max(free_term, gap_term));

        // constant acceleration heuristic, measured to the point standstill_gap + stop_margin in front of the lead
        // the gap that is used up before the braking takes effect is subtracted
        const float cah_gap = max(gap - standstill_gap - stop_margin - max(closing_speed, 0.0f) * reaction_seconds, 0.5f);
        const float lead_effective_acceleration = min(lead_acceleration, free_maximum_acceleration);
        const float denominator = lead_speed * lead_speed - 2.0f * cah_gap * lead_effective_acceleration;
        float cah;
        if (lead_speed * closing_speed <= -2.0f * cah_gap * lead_effective_acceleration && abs(denominator) > 1e-3f) {
            cah = speed * speed * lead_effective_acceleration / denominator;
        } else {
            cah = lead_effective_acceleration - (closing_speed > 0.0f ? closing_speed * closing_speed / (2.0f * cah_gap) : 0.0f);
        }

        float following;
        if (idm >= cah) {
            following = idm;
        } else {
            following = (1.0f - coolness) * idm +
                coolness * (cah + blend_scale * tanh((idm - cah) / blend_scale));
        }
        desired = min(desired, following);
    }

    // predicted conflicts with vehicles that are not the lead (crossing, oncoming)
    conflict_seconds_ = input.conflict_deceleration >= conflict_minimum_deceleration ? conflict_seconds_ + dt : 0.0f;
    if (input.conflict_deceleration >= conflict_minimum_deceleration && conflict_seconds_ >= conflict_presence_seconds) {
        desired = min(desired, -input.conflict_deceleration);
    }

    if (input.has_stop) {
        const float remaining_distance = max(input.stop_distance - speed * reaction_seconds, 0.0f);
        const float stop_speed = sqrt(2.0f * comfortable_deceleration * remaining_distance);

        float stop_acceleration;
        if (speed >= stop_speed || stop_speed < 1.0f || input.stop_distance <= stop_restart_distance) {
            const float braking_distance = max(remaining_distance, stop_minimum_distance);
            stop_acceleration = -speed * speed / (2.0f * braking_distance);
        } else {
            stop_acceleration = free_maximum_acceleration * (1.0f - pow(speed / stop_speed, speed_exponent));
        }
        desired = min(desired, stop_acceleration);
    }

    desired = clamp(desired, -strongest_deceleration, free_maximum_acceleration);
    if (!input.allow_hard && input.conflict_deceleration < conflict_minimum_deceleration) {
        desired = max(desired, -moderate_deceleration);
    }

    // jerk limit so the braking starts softly, the more urgent the faster
    const float urgency = clamp((-desired - 1.5f) / 2.0f, 0.0f, 1.0f);
    float jerk_down = jerk_braking_soft + urgency * (jerk_braking_urgent - jerk_braking_soft);
    if (-desired > emergency_deceleration) {
        jerk_down = jerk_braking_emergency;
    }
    if (speed < standstill_speed) {
        // a standing vehicle has no jerk so the command follows at once in both directions
        command_ = desired;
    } else if (desired < command_) {
        command_ = max(desired, command_ - jerk_down * dt);
    } else if (desired >= 0.0f && command_ < 0.0f && (!has_lead || speed < standstill_speed)) {
        // nothing is in the way any more (or the vehicle stands) so the braking ends at
        // once, and from standstill the wanted acceleration is available immediately
        command_ = speed < standstill_speed ? desired : 0.0f;
    } else {
        const float jerk_up = command_ < 0.0f ? jerk_release : jerk_accelerating;
        command_ = min(desired, command_ + jerk_up * dt);
    }

    output.target_acceleration = command_;
    output.mode = !has_lead && !input.has_stop ? PlanMode::Free : (desired < -3.0f ? PlanMode::Hard : desired < -1.5f ? PlanMode::Firm : PlanMode::Comfort);
    return output;
}