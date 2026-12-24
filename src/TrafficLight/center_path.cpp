#include "TrafficLight/center_path.h"

#include <algorithm>
#include <cmath>
#include <limits>

using namespace std;


CenterPath::CenterPath(const Trajectories& trajectories) {
    const size_t sample_count = min(trajectories.left_trajectory.size(), trajectories.right_trajectory.size());
    for (size_t index = 0; index < sample_count; ++index) {
        const auto& left_point = trajectories.left_trajectory[index];
        const auto& right_point = trajectories.right_trajectory[index];
        const utils::Coordinates center_point{
            0.5 * (left_point.x + right_point.x),
            0.5 * (left_point.y + right_point.y),
            0.5 * (left_point.z + right_point.z)
        };
        if (!center_.empty()) {
            const double step = hypot(center_point.x - center_.back().x, center_point.z - center_.back().z);
            if (step < 1e-6) {
                continue;
            }
            distance_.push_back(distance_.back() + step);
        } else {
            distance_.push_back(0.0);
        }
        center_.push_back(center_point);
        left_.push_back(left_point);
        right_.push_back(right_point);
    }
}


bool CenterPath::project(const utils::Coordinates& point, double& along, double& lateral) const {
    if (!valid()) {
        return false;
    }
    double best_squared_distance = numeric_limits<double>::max();
    for (size_t index = 0; index + 1 < center_.size(); ++index) {
        const double segment_x = center_[index + 1].x - center_[index].x;
        const double segment_z = center_[index + 1].z - center_[index].z;
        const double segment_length = distance_[index + 1] - distance_[index];
        const double point_x = point.x - center_[index].x;
        const double point_z = point.z - center_[index].z;
        double fraction = (point_x * segment_x + point_z * segment_z) / (segment_length * segment_length);
        if (index > 0) {
            fraction = max(fraction, 0.0);
        }
        if (index + 2 < center_.size()) {
            fraction = min(fraction, 1.0);
        }
        const double closest_x = segment_x * fraction;
        const double closest_z = segment_z * fraction;
        const double squared_distance = (point_x - closest_x) * (point_x - closest_x) + (point_z - closest_z) * (point_z - closest_z);
        if (squared_distance < best_squared_distance) {
            best_squared_distance = squared_distance;
            along = distance_[index] + fraction * segment_length;
            const double direction_x = segment_x / segment_length;
            const double direction_z = segment_z / segment_length;
            lateral = (point_x - closest_x) * (-direction_z) + (point_z - closest_z) * direction_x;
        }
    }
    double start_x = 0.0;
    double start_z = 0.0;
    direction_at(0.0, start_x, start_z);
    const double behind_along = (point.x - center_[0].x) * start_x + (point.z - center_[0].z) * start_z;
    const double behind_lateral = (point.z - center_[0].z) * start_x - (point.x - center_[0].x) * start_z;
    if (behind_along < 0.0 && behind_along > -30.0 && std::abs(behind_lateral) <= 5.0) {
        along = behind_along;
        lateral = behind_lateral;
    }
    return true;
}


utils::Coordinates CenterPath::interpolate(const vector<utils::Coordinates>& line, double along) const {
    size_t index = 0;
    while (index + 2 < distance_.size() && distance_[index + 1] < along) {
        ++index;
    }
    const double segment_length = distance_[index + 1] - distance_[index];
    const double fraction = (along - distance_[index]) / segment_length;
    return {
        line[index].x + (line[index + 1].x - line[index].x) * fraction,
        line[index].y + (line[index + 1].y - line[index].y) * fraction,
        line[index].z + (line[index + 1].z - line[index].z) * fraction
    };
}


utils::Coordinates CenterPath::center_at(double along) const {
    return interpolate(center_, along);
}

utils::Coordinates CenterPath::left_at(double along) const {
    return interpolate(left_, along);
}

utils::Coordinates CenterPath::right_at(double along) const {
    return interpolate(right_, along);
}


void CenterPath::direction_at(double along, double& direction_x, double& direction_z) const {
    size_t index = 0;
    while (index + 2 < distance_.size() && distance_[index + 1] < along) {
        ++index;
    }
    const double segment_x = center_[index + 1].x - center_[index].x;
    const double segment_z = center_[index + 1].z - center_[index].z;
    const double length = max(hypot(segment_x, segment_z), 1e-9);
    direction_x = segment_x / length;
    direction_z = segment_z / length;
}