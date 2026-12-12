#pragma once

#include "WheelTrajectory/wheel_trajectory.h"
#include "utils.h"

#include <vector>


class CenterPath {
public:
    explicit CenterPath(const Trajectories& trajectories);

    bool valid() const {
        return center_.size() >= 2;
    }

    double length() const {
        return valid() ? distance_.back() : 0.0;
    }

    /**
     * Projects a point onto the path.
     * @param point World point.
     * @param along Distance along the path of the closest path point.
     * @param lateral Distance from the path, positive is right of the driving direction.
     */
    bool project(const utils::Coordinates& point, double& along, double& lateral) const;

    /**
     * Returns the world coordinates of a point along the center of the path.
     * @param along Distance along the path.
     * @return World coordinates of the point along the center of the path.
     */
    utils::Coordinates center_at(double along) const;

    /**
     * Returns the world coordinates of a point along the left edge of the path.
     * @param along Distance along the path.
     * @return World coordinates of the point along the left edge of the path.
     */
    utils::Coordinates left_at(double along) const;

    /**
     * Returns the world coordinates of a point along the right edge of the path.
     * @param along Distance along the path.
     * @return World coordinates of the point along the right edge of the path.
     */
    utils::Coordinates right_at(double along) const;

    /**
     * Returns the normalized horizontal direction of the path at a distance along it.
     * @param along Distance along the path.
     * @param direction_x X component of the direction vector.
     * @param direction_z Z component of the direction vector.
     */
    void direction_at(double along, double& direction_x, double& direction_z) const;

private:
    utils::Coordinates interpolate(const std::vector<utils::Coordinates>& line, double along) const;

    std::vector<utils::Coordinates> center_;
    std::vector<utils::Coordinates> left_;
    std::vector<utils::Coordinates> right_;
    std::vector<double> distance_;
};