#pragma once

#include "tracker.h"
#include "utils.h"

#include <ets2la_depth/depth_reader.h>


/**
 * Position of tracked objects from the depth map of the game.
 * Because the bounding box contains background the mean or a single pixel could be wrong,
 * so it takes a small grid of samples and filters them to find the nearest point.
 */
class DepthDistance {
public:
    /**
     * Estimate the position of an object, accuracy is 1 if the depth was measured and 0 if not.
     * @param depth Depth frame that belongs to the camera frame, can be null.
     */
    utils::PositionEstimationCoordinates estimate(
        const ets2la_depth::DepthFrame* depth,
        const utils::CameraCoordinates& camera_coords,
        Tracker::Object& object,
        int frame_width,
        int frame_height
    ) const;

private:
    bool measure(
        const ets2la_depth::DepthFrame& depth,
        float center_x,
        float center_y,
        float width,
        float height,
        int frame_width,
        int frame_height,
        float& planar_depth
    ) const;
};