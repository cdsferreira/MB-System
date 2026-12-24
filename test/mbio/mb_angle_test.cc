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
// mb_beam_bistatic_offset(): seen from the places of the two arrays the moved sounding must have
// the same travel time and the same angles. mb_beam_shift(): the beam must end as far to starboard,
// forward and down as asked for.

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

double Length(mb_3D_vector v) {
  return sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

mb_3D_vector Between(mb_3D_vector from, mb_3D_vector to) {
  return {to.x - from.x, to.y - from.y, to.z - from.z};
}

mb_3D_vector Unit(mb_3D_vector v) {
  const double length = Length(v);
  return {v.x / length, v.y / length, v.z / length};
}

TEST(MbAngleTest, SoundingBetweenTwoArrays) {
  // the ship turned and moved 12 m while the sound was on its way, the arrays are 6 m apart
  const mb_3D_vector tx = {3.0, 0.5, 0.2};
  const mb_3D_vector rx = {9.0, -1.0, 0.1};
  const mb_3D_vector tx_axis = Axis({1.0, 0.0, 0.0}, {0.0, 0.3, 0.1}, {1.5, -0.8, 40.0});
  const mb_3D_vector rx_axis = Axis({0.0, 1.0, 0.0}, {0.2, 0.0, -0.1}, {-2.0, 1.2, 42.0});
  for (const double range : {100.0, 6000.0}) {
    for (const double across : {-70.0, -30.0, 0.0, 45.0}) {
      const mb_3D_vector beam =
          Unit({-sin(DTR * across) * sin(DTR * 40.0), sin(DTR * across) * cos(DTR * 40.0), cos(DTR * across)});
      mb_3D_vector offset = {99.0, 99.0, 99.0};
      int error = MB_ERROR_BAD_PARAMETER;
      ASSERT_EQ(MB_SUCCESS, mb_beam_bistatic_offset(0, tx, rx, tx_axis, rx_axis, beam, range, &offset, &error));
      EXPECT_EQ(MB_ERROR_NO_ERROR, error);
      const mb_3D_vector sounding = {range * beam.x + offset.x, range * beam.y + offset.y, range * beam.z + offset.z};
      const mb_3D_vector from_tx = Between(tx, sounding);
      const mb_3D_vector from_rx = Between(rx, sounding);
      EXPECT_NEAR(2.0 * range, Length(from_tx) + Length(from_rx), 1.0e-3) << "range " << range << " across " << across;
      EXPECT_NEAR(AngleFromPlane(beam, tx_axis), AngleFromPlane(Unit(from_tx), tx_axis), 1.0e-3)
          << "range " << range << " across " << across;
      EXPECT_NEAR(AngleFromPlane(beam, rx_axis), AngleFromPlane(Unit(from_rx), rx_axis), 1.0e-3)
          << "range " << range << " across " << across;
    }
  }
}

TEST(MbAngleTest, SoundingOfOneArray) {
  // both arrays at the one point, or both moved alike: no offset, or just the movement
  const mb_3D_vector tx_axis = {1.0, 0.0, 0.0};
  const mb_3D_vector rx_axis = {0.0, 1.0, 0.0};
  const mb_3D_vector beam = {0.1, 0.6, sqrt(1.0 - 0.37)};
  int error = MB_ERROR_NO_ERROR;
  for (const double moved : {0.0, 2.5}) {
    const mb_3D_vector place = {moved, -moved, 0.1 * moved};
    mb_3D_vector offset = {99.0, 99.0, 99.0};
    ASSERT_EQ(MB_SUCCESS, mb_beam_bistatic_offset(0, place, place, tx_axis, rx_axis, beam, 500.0, &offset, &error));
    EXPECT_NEAR(place.x, offset.x, 1.0e-4);
    EXPECT_NEAR(place.y, offset.y, 1.0e-4);
    EXPECT_NEAR(place.z, offset.z, 1.0e-4);
  }
  // a beam without travel time stays where it is
  mb_3D_vector offset = {99.0, 99.0, 99.0};
  ASSERT_EQ(MB_SUCCESS, mb_beam_bistatic_offset(0, {1.0, 2.0, 3.0}, {4.0, 5.0, 6.0}, tx_axis, rx_axis, beam, 0.0,
                                                &offset, &error));
  EXPECT_EQ(0.0, offset.x);
  EXPECT_EQ(0.0, offset.y);
  EXPECT_EQ(0.0, offset.z);
}

TEST(MbAngleTest, ShiftedBeam) {
  const double soundspeed = 1500.0;
  for (const double vertical : {0.0, 20.0, 65.0}) {
    for (const double azimuthal : {0.0, 91.0, 180.0, 275.0}) {
      double ttime = 0.2;
      double angle_vertical = vertical;
      double angle_azimuthal = azimuthal;
      int error = MB_ERROR_BAD_PARAMETER;
      ASSERT_EQ(MB_SUCCESS, mb_beam_shift(0, soundspeed, 1.5, -2.0, 0.7, &ttime, &angle_vertical, &angle_azimuthal,
                                          &error));
      EXPECT_EQ(MB_ERROR_NO_ERROR, error);
      const double range = 0.5 * soundspeed * ttime;
      EXPECT_NEAR(150.0 * sin(DTR * vertical) * cos(DTR * azimuthal) + 1.5,
                  range * sin(DTR * angle_vertical) * cos(DTR * angle_azimuthal), 1.0e-9);
      EXPECT_NEAR(150.0 * sin(DTR * vertical) * sin(DTR * azimuthal) - 2.0,
                  range * sin(DTR * angle_vertical) * sin(DTR * angle_azimuthal), 1.0e-9);
      EXPECT_NEAR(150.0 * cos(DTR * vertical) + 0.7, range * cos(DTR * angle_vertical), 1.0e-9);
      EXPECT_GE(angle_azimuthal, 0.0);
      EXPECT_LT(angle_azimuthal, 360.0);
    }
  }
  // a beam without travel time has no direction that could change
  double ttime = 0.0;
  double angle_vertical = 12.0;
  double angle_azimuthal = 34.0;
  int error = MB_ERROR_NO_ERROR;
  ASSERT_EQ(MB_SUCCESS, mb_beam_shift(0, soundspeed, 1.5, -2.0, 0.7, &ttime, &angle_vertical, &angle_azimuthal,
                                      &error));
  EXPECT_EQ(0.0, ttime);
  EXPECT_EQ(12.0, angle_vertical);
  EXPECT_EQ(34.0, angle_azimuthal);
}

}  // namespace
