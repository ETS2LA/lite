#include "PositionEstimation/triangulation.h"

#include <algorithm>
#include <cmath>

using namespace std;


namespace {

// number of rays kept per object
constexpr size_t maximum_ray_count = 50;
// a new ray is only added after the camera moved this far, standing still adds no information
constexpr double minimum_ray_spacing_meters = 0.5;
// a box this close to the frame border is probably cut off, so its center is wrong
constexpr float frame_border_pixels = 2.0f;
// rays which miss the position by more than this angle (in pixels) are down-weighted
constexpr double outlier_threshold_pixels = 0.5;
// number of iterations of the robust least squares solver
constexpr int solver_iterations = 5;

utils::Coordinates subtract(const utils::Coordinates& first, const utils::Coordinates& second) {
    return {first.x - second.x, first.y - second.y, first.z - second.z};
}

double length_of(const utils::Coordinates& vector) {
    return sqrt(utils::dot_product(vector, vector));
}

// angle as sine between a ray and the line from its origin to the position
double miss_angle(const ObservationRay& ray, const utils::Coordinates& position) {
    const utils::Coordinates to_position = subtract(position, ray.origin);
    const double along = utils::dot_product(to_position, ray.direction);
    const utils::Coordinates offset{
        to_position.x - ray.direction.x * along,
        to_position.y - ray.direction.y * along,
        to_position.z - ray.direction.z * along
    };
    return length_of(offset) / max(length_of(to_position), 1.0);
}

// point with the smallest weighted squared distance to all rays
bool closest_point(
    const vector<ObservationRay>& rays,
    const vector<double>& weights,
    utils::Coordinates& position
) {
    const utils::Coordinates reference = rays.back().origin;
    cv::Matx33d matrix = cv::Matx33d::zeros();
    cv::Vec3d vector_sum(0.0, 0.0, 0.0);
    for (size_t index = 0; index < rays.size(); ++index) {
        const cv::Vec3d direction(rays[index].direction.x, rays[index].direction.y, rays[index].direction.z);
        const utils::Coordinates relative = subtract(rays[index].origin, reference);
        const cv::Matx33d projection = (cv::Matx33d::eye() - direction * direction.t()) * weights[index];
        matrix += projection;
        vector_sum += projection * cv::Vec3d(relative.x, relative.y, relative.z);
    }

    cv::Vec3d solution;
    if (!cv::solve(matrix, vector_sum, solution, cv::DECOMP_CHOLESKY)) {
        return false;
    }
    position = {reference.x + solution[0], reference.y + solution[1], reference.z + solution[2]};
    return true;
}

// solve the position of all rays of the object
void solve_position(TriangulationState& state, const double focal_length_pixels) {
    const vector<ObservationRay>& rays = state.rays;
    if (rays.size() < 2) {
        return;
    }

    const double outlier_angle = outlier_threshold_pixels / focal_length_pixels;
    vector<double> weights(rays.size(), 1.0);
    utils::Coordinates position{0.0, 0.0, 0.0};
    if (!closest_point(rays, weights, position)) {
        return;
    }
    for (int iteration = 0; iteration < solver_iterations; ++iteration) {
        for (size_t index = 0; index < rays.size(); ++index) {
            const double distance = max(length_of(subtract(position, rays[index].origin)), 1.0);
            const double robust_weight = min(1.0, outlier_angle / max(miss_angle(rays[index], position), 1e-9));
            weights[index] = robust_weight / (distance * distance);
        }
        if (!closest_point(rays, weights, position)) {
            return;
        }
    }

    // the position must be in front of the newest camera
    const ObservationRay& newest = rays.back();
    if (utils::dot_product(newest.direction, subtract(position, newest.origin)) <= 0.0) {
        return;
    }

    double accuracy = 0.0;
    for (const auto& ray : rays) {
        if (miss_angle(ray, position) > 2.0 * outlier_angle) {
            continue;
        }
        const double cosine = utils::dot_product(ray.direction, newest.direction);
        const double sine = sqrt(max(0.0, 1.0 - cosine * cosine));
        accuracy = max(accuracy, length_of(subtract(newest.origin, ray.origin)) * sine);
    }

    state.position = position;
    state.accuracy = static_cast<float>(accuracy);
}

}


utils::PositionEstimationCoordinates triangulate_position(
    const utils::CameraCoordinates& camera_coords,
    Tracker::Object& object,
    const int window_width,
    const int window_height
) {
    TriangulationState& state = object.triangulation;
    const utils::Coordinates origin{camera_coords.x, camera_coords.y, camera_coords.z};

    // coasting boxes are only predictions, cut off boxes have a wrong center
    const bool usable_box = !object.is_coasting &&
        object.left_x() > frame_border_pixels &&
        object.right_x() < window_width - frame_border_pixels &&
        object.y - object.height * 0.5f > frame_border_pixels &&
        object.bottom_y() < window_height - frame_border_pixels;
    const bool camera_moved = state.rays.empty() ||
        length_of(subtract(origin, state.rays.back().origin)) >= minimum_ray_spacing_meters;

    if (usable_box && camera_moved) {
        const utils::Angles angles = utils::convert_to_angles(
            {object.center_x(), object.y},
            window_width,
            window_height
        );
        if (state.rays.size() >= maximum_ray_count) {
            state.rays.erase(state.rays.begin());
        }
        state.rays.push_back({origin, utils::camera_ray_direction(angles, camera_coords)});

        // FOV for 6th cam is always 65 degrees
        const double focal_length = utils::calculate_focal_length(65.0, window_height);

        solve_position(state, focal_length);
    }

    object.accuracy = state.accuracy;
    return utils::PositionEstimationCoordinates{
        {0.0, 0.0, 0.0},
        {0.0, 0.0, 0.0},
        state.position
    };
}