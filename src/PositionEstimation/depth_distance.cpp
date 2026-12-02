#include "PositionEstimation/depth_distance.h"

#include <algorithm>
#include <array>
#include <cmath>

using namespace std;


namespace {

constexpr int max_columns = 9;
constexpr int max_rows = 7;
constexpr float support_fraction = 0.25f;
constexpr float cluster_relative_width = 0.03f;
constexpr float cluster_absolute_width = 0.3f;

utils::Coordinates point_at_depth(
    const utils::CameraCoordinates& camera_coords,
    const double pixel_x,
    const double pixel_y,
    const int frame_width,
    const int frame_height,
    const float planar_depth
) {
    const utils::Angles angles = utils::convert_to_angles({pixel_x, pixel_y}, frame_width, frame_height);
    const utils::Coordinates direction = utils::camera_ray_direction(angles, camera_coords);
    const utils::Coordinates axis = utils::camera_ray_direction({0.0f, 0.0f}, camera_coords);
    const double cosine = max(utils::dot_product(direction, axis), 1e-3);
    const double length = planar_depth / cosine;
    return utils::Coordinates{
        camera_coords.x + direction.x * length,
        camera_coords.y + direction.y * length,
        camera_coords.z + direction.z * length
    };
}

}


bool DepthDistance::measure(
    const ets2la_depth::DepthFrame& depth,
    const float center_x,
    const float center_y,
    const float width,
    const float height,
    const int frame_width,
    const int frame_height,
    float& planar_depth
) const {
    if (depth.width == 0 || depth.height == 0 || frame_width <= 0 || frame_height <= 0) {
        return false;
    }

    const float scale_x = static_cast<float>(depth.width) / frame_width;
    const float scale_y = static_cast<float>(depth.height) / frame_height;
    const int columns = clamp(static_cast<int>(width * scale_x * 0.5f), 1, max_columns);
    const int rows = clamp(static_cast<int>(height * scale_y * 0.5f), 1, max_rows);

    array<float, max_columns * max_rows> samples;
    int total = 0;
    int valid = 0;
    for (int row = 0; row < rows; ++row) {
        const float y = center_y - height * 0.5f + height * (row + 0.5f) / rows;
        for (int column = 0; column < columns; ++column) {
            const float x = center_x - width * 0.5f + width * (column + 0.5f) / columns;
            ++total;
            if (x < 0 || y < 0 || x >= frame_width || y >= frame_height) {
                continue;
            }
            uint32_t depth_x = 0;
            uint32_t depth_y = 0;
            depth.map_from_frame_pixel(frame_width, frame_height, static_cast<uint32_t>(x), static_cast<uint32_t>(y), depth_x, depth_y);
            const float meters = depth.meters_at(depth_x, depth_y);
            if (isfinite(meters) && meters > 0.0f) {
                samples[valid++] = meters;
            }
        }
    }
    if (valid == 0) {
        return false;
    }

    sort(samples.begin(), samples.begin() + valid);
    const int needed = min(valid, max(2, static_cast<int>(ceil(support_fraction * total))));
    for (int first = 0; first + needed <= valid; ++first) {
        const float limit = samples[first] * (1.0f + cluster_relative_width) + cluster_absolute_width;
        int count = 0;
        while (first + count < valid && samples[first + count] <= limit) {
            ++count;
        }
        if (count >= needed) {
            planar_depth = samples[first + count / 2];
            return true;
        }
    }
    return false;
}


utils::PositionEstimationCoordinates DepthDistance::estimate(
    const ets2la_depth::DepthFrame* depth,
    const utils::CameraCoordinates& camera_coords,
    Tracker::Object& object,
    const int frame_width,
    const int frame_height
) const {
    const utils::Coordinates none{0.0, 0.0, 0.0};
    object.accuracy = 0.0f;
    if (depth == nullptr) {
        return {none, none, none};
    }

    const bool vehicle = object_classes::is_vehicle(object.class_id);
    float planar_depth = 0.0f;
    bool measured = false;
    if (vehicle) {
        measured = measure(
            *depth,
            object.center_x(),
            object.y + object.height * 0.15f,
            object.width * 0.6f,
            object.height * 0.4f,
            frame_width,
            frame_height,
            planar_depth
        );
    } else {
        measured = measure(
            *depth,
            object.center_x(),
            object.y,
            object.width * 0.4f,
            object.height * 0.6f,
            frame_width,
            frame_height,
            planar_depth
        );
    }
    if (!measured) {
        return {none, none, none};
    }
    object.accuracy = 1.0f;

    if (vehicle) {
        return {
            point_at_depth(camera_coords, object.half_left_x(), object.bottom_y(), frame_width, frame_height, planar_depth),
            point_at_depth(camera_coords, object.half_right_x(), object.bottom_y(), frame_width, frame_height, planar_depth),
            point_at_depth(camera_coords, object.center_x(), object.bottom_y(), frame_width, frame_height, planar_depth)
        };
    }
    const utils::Coordinates center = point_at_depth(
        camera_coords, object.center_x(), object.y, frame_width, frame_height, planar_depth
    );
    return {none, none, center};
}