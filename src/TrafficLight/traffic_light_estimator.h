#pragma once

#include "WheelTrajectory/wheel_trajectory.h"
#include "TrafficLight/traffic_light_data.h"
#include "TrafficLight/center_path.h"
#include "shared_data.h"
#include "utils.h"

#include <opencv2/opencv.hpp>
#include <vector>


class TrafficLightEstimator {
public:
    /**
     * @param objects The objects of the position estimation (traffic lights need a valid position).
     * @param frame The BGR frame of the objects.
     * @param camera_coords The camera of the frame.
     * @return The traffic light of the truck, `valid` is false when there is none.
     */
    TrafficLightData update(
        const std::vector<PositionEstimationObject>& objects,
        const cv::Mat& frame,
        const utils::CameraCoordinates& camera_coords,
        bool standing
    );

    /**
     * Classifies the state of a traffic light from its bounding box in the frame.
     * @param frame The BGR frame of the objects.
     * @param box The bounding box of the traffic light in the frame.
     * @return The state of the traffic light.
     */
    static TrafficLightState classify(const cv::Mat& frame, const cv::Rect& box);

private:
    struct Candidate {
        int id = -1;
        utils::Coordinates position{0.0, 0.0, 0.0};
        TrafficLightState state = TrafficLightState::Unknown;
        double along = 0.0;
        double lateral = 0.0;
        double half_width = 0.0;
        double half_height = 0.0;
        bool clipped = false;
    };

    bool light_visible_when_stopped(
        const Candidate& light,
        const utils::CameraCoordinates& camera_coords,
        const CenterPath& path,
        double camera_along,
        double camera_lateral,
        double stop_along,
        int frame_width,
        int frame_height
    ) const;

    WheelTrajectory wheel_trajectory_{nullptr};

    bool has_held_ = false;
    Candidate held_;
    double held_last_readable_seconds_ = 0.0;
    TrafficLightData last_result_;
};