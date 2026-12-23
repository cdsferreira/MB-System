/*--------------------------------------------------------------------
 *    The MB-system:  mb_angle_test.cc  12/23/2026
 *
 *    Copyright (c) 2026 by
 *    Christian dos Santos Ferreira
 *      MARUM
 *      University of Bremen
 *      Bremen Germany
 *    David W. Caress (caress@mbari.org)
 *      Monterey Bay Aquarium Research Institute
 *      Moss Landing, California, USA
 *    Dale N. Chayes
 *      Center for Coastal and Ocean Mapping
 *      University of New Hampshire
 *      Durham, New Hampshire, USA
 *
 *    See README.md file for copying and redistribution conditions.
 *--------------------------------------------------------------------*/

// mb_beaudoin(): the beam must have the angles to which both arrays were steered, also if the
// vessel turns between transmission and reception, so that the arrays are not at right angles.

#include <cmath>

#include "gtest/gtest.h"
#include "mbio/mb_define.h"
#include "mbio/mb_status.h"

namespace {

// long axis of an array, north, east and down
mb_3D_vector Axis(mb_3D_vector axis, mb_3D_orientation align, mb_3D_orientation orientation) {
  int error = MB_ERROR_NO_ERROR;
  mb_beaudoin_unrotate(0, axis, align, &axis, &error);
  mb_beaudoin_unrotate(0, axis, orientation, &axis, &error);
  return axis;
}

double AngleFromPlane(mb_3D_vector beam, mb_3D_vector axis) {
  return RTD * asin(beam.x * axis.x + beam.y * axis.y + beam.z * axis.z);
}

TEST(MbAngleTest, BeaudoinTurningVessel) {
  const mb_3D_orientation tx_align = {0.21, -0.01, -0.06};
  const mb_3D_orientation rx_align = {-0.13, 0.71, -0.04};
  for (const double heading : {10.0, 359.0}) {
    for (const double turn : {0.0, 1.0, -3.0, 6.0}) {
      for (const double tx_steer : {0.0, 5.0, -8.0}) {
        for (const double rx_steer : {0.0, 30.0, -60.0}) {
          const mb_3D_orientation tx_orientation = {1.5, -0.8, heading};
          const mb_3D_orientation rx_orientation = {-2.0, 1.2, heading + turn};
          double azimuth = 0.0;
          double depression = 0.0;
          int error = MB_ERROR_NO_ERROR;
          ASSERT_EQ(MB_SUCCESS, mb_beaudoin(0, tx_align, tx_orientation, tx_steer, rx_align, rx_orientation, rx_steer,
                                            heading, &azimuth, &depression, &error));
          const double horizontal = cos(DTR * depression);
          const mb_3D_vector beam = {horizontal * cos(DTR * (azimuth + heading)),
                                     horizontal * sin(DTR * (azimuth + heading)), sin(DTR * depression)};
          // the function counts the angle of the receive array to port
          EXPECT_NEAR(tx_steer, AngleFromPlane(beam, Axis({1.0, 0.0, 0.0}, tx_align, tx_orientation)), 1.0e-6)
              << "turn " << turn << " tx " << tx_steer << " rx " << rx_steer;
          EXPECT_NEAR(-rx_steer, AngleFromPlane(beam, Axis({0.0, 1.0, 0.0}, rx_align, rx_orientation)), 1.0e-6)
              << "turn " << turn << " tx " << tx_steer << " rx " << rx_steer;
        }
      }
    }
  }
}

}  // namespace
