// See README file for copying and redistribution conditions.

// Tests of the seafloor incidence angle and insonified area functions of
// mb_process.c on synthetic seafloor planes, against analytic values.

#include <cmath>
#include <vector>

#include "mbio/mb_define.h"
#include "mbio/mb_process.h"
#include "mbio/mb_status.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace {

constexpr double kDegToRad = M_PI / 180.0;
constexpr double kRadToDeg = 180.0 / M_PI;

// A topography grid (positive up) around longitude 0, latitude 0 holding the
// plane depth = depth0 + tan(slope_east) * east + tan(slope_north) * north.
struct PlaneGrid {
  int n_columns = 401;
  int n_rows = 401;
  double dx = 0.0001;  // degrees, about 11 m
  double dy = 0.0001;
  double xmin = -0.02;
  double ymin = -0.02;
  float nodatavalue = -1.0e10f;
  double mtodeglon = 0.0;
  double mtodeglat = 0.0;
  std::vector<float> data;

  PlaneGrid(double depth0, double slope_east_deg, double slope_north_deg) {
    mb_coor_scale(0, 0.0, &mtodeglon, &mtodeglat);
    data.resize(n_columns * n_rows);
    for (int i = 0; i < n_columns; i++) {
      for (int j = 0; j < n_rows; j++) {
        const double east = (xmin + i * dx) / mtodeglon;
        const double north = (ymin + j * dy) / mtodeglat;
        const double depth =
            depth0 + tan(slope_east_deg * kDegToRad) * east + tan(slope_north_deg * kDegToRad) * north;
        data[i * n_rows + j] = static_cast<float>(-depth);
      }
    }
  }

  int Incidence(double heading_deg, double acrosstrack, double alongtrack, bool use_slope, double *incidence,
                double *incidence_across, double *incidence_along, double *depth, bool *depth_found,
                double *slope_across, double *slope_along, double *range, int *error) const {
    return mb_pr_get_incidence_grid(0, acrosstrack, alongtrack, 0.0, 0.0, 0.0, mtodeglon, mtodeglat,
                                    sin(heading_deg * kDegToRad), cos(heading_deg * kDegToRad), n_columns, n_rows,
                                    xmin, ymin, dx, dy, nodatavalue, data.data(), use_slope, incidence,
                                    incidence_across, incidence_along, depth, depth_found, slope_across, slope_along,
                                    range, error);
  }
};

TEST(MbPrGetIncidenceProfile, FlatSeafloor) {
  double incidence, incidence_along, slope_across, range;
  int error = MB_ERROR_BAD_PARAMETER;
  EXPECT_EQ(MB_SUCCESS, mb_pr_get_incidence_profile(0, 100.0, 0.0, 100.0, 0.0, false, &incidence, &incidence_along,
                                                    &slope_across, &range, &error));
  EXPECT_EQ(MB_ERROR_NO_ERROR, error);
  EXPECT_NEAR(45.0, incidence, 1e-12);
  EXPECT_NEAR(0.0, incidence_along, 1e-12);
  EXPECT_NEAR(0.0, slope_across, 1e-12);
  EXPECT_NEAR(100.0 * sqrt(2.0), range, 1e-9);
}

TEST(MbPrGetIncidenceProfile, AcrossTrackSlope) {
  // seafloor deepening to starboard by 10 degrees: starboard beams meet it
  // 10 degrees more obliquely, port beams 10 degrees less
  const double slope = tan(10.0 * kDegToRad);
  double incidence, incidence_along, slope_across, range;
  int error;
  mb_pr_get_incidence_profile(0, 100.0, 0.0, 100.0, slope, true, &incidence, &incidence_along, &slope_across, &range,
                              &error);
  EXPECT_NEAR(55.0, incidence, 1e-9);
  EXPECT_NEAR(10.0, slope_across, 1e-9);
  mb_pr_get_incidence_profile(0, -100.0, 0.0, 100.0, slope, true, &incidence, &incidence_along, &slope_across,
                              &range, &error);
  EXPECT_NEAR(-35.0, incidence, 1e-9);
  // the slope is ignored unless asked for
  mb_pr_get_incidence_profile(0, 100.0, 0.0, 100.0, slope, false, &incidence, &incidence_along, &slope_across,
                              &range, &error);
  EXPECT_NEAR(45.0, incidence, 1e-12);
  EXPECT_NEAR(0.0, slope_across, 1e-12);
}

TEST(MbPrGetIncidenceGrid, FlatSeafloor) {
  const PlaneGrid grid(1000.0, 0.0, 0.0);
  double incidence, incidence_across, incidence_along, depth, slope_across, slope_along, range;
  bool depth_found = false;
  int error = MB_ERROR_BAD_PARAMETER;
  EXPECT_EQ(MB_SUCCESS, grid.Incidence(0.0, 1000.0, 0.0, true, &incidence, &incidence_across, &incidence_along, &depth,
                                       &depth_found, &slope_across, &slope_along, &range, &error));
  EXPECT_EQ(MB_ERROR_NO_ERROR, error);
  EXPECT_TRUE(depth_found);
  EXPECT_NEAR(1000.0, depth, 1e-3);
  EXPECT_NEAR(45.0, incidence, 1e-4);
  EXPECT_NEAR(45.0, incidence_across, 1e-4);
  EXPECT_NEAR(0.0, incidence_along, 1e-4);
  EXPECT_NEAR(0.0, slope_across, 1e-6);
  EXPECT_NEAR(0.0, slope_along, 1e-6);
  EXPECT_NEAR(1000.0 * sqrt(2.0), range, 1e-2);
  grid.Incidence(0.0, -1000.0, 0.0, true, &incidence, &incidence_across, &incidence_along, &depth, &depth_found,
                 &slope_across, &slope_along, &range, &error);
  EXPECT_NEAR(-45.0, incidence, 1e-4);
  EXPECT_NEAR(-45.0, incidence_across, 1e-4);
}

TEST(MbPrGetIncidenceGrid, AcrossTrackSlope) {
  // heading north: east is starboard; the seafloor deepens to starboard by 10 degrees
  const PlaneGrid grid(1000.0, 10.0, 0.0);
  double incidence, incidence_across, incidence_along, depth, slope_across, slope_along, range;
  bool depth_found;
  int error;
  EXPECT_EQ(MB_SUCCESS, grid.Incidence(0.0, 1000.0, 0.0, true, &incidence, &incidence_across, &incidence_along, &depth,
                                       &depth_found, &slope_across, &slope_along, &range, &error));
  // grid values are floats: about 0.1 mm at 1000 m, 1e-4 degrees over two cells
  EXPECT_NEAR(10.0, slope_across, 1e-3);
  EXPECT_NEAR(0.0, slope_along, 1e-3);
  // footprint depth from the grid cell the footprint falls in (cells are about 11 m)
  const double beam = atan(1000.0 / depth) * kRadToDeg;
  EXPECT_NEAR(beam + 10.0, incidence, 1e-3);
  EXPECT_NEAR(beam + 10.0, incidence_across, 1e-3);
  EXPECT_NEAR(1000.0 + tan(10.0 * kDegToRad) * 1000.0, depth, 2.5);
  // without the slope the normal is vertical
  grid.Incidence(0.0, 1000.0, 0.0, false, &incidence, &incidence_across, &incidence_along, &depth, &depth_found,
                 &slope_across, &slope_along, &range, &error);
  EXPECT_NEAR(beam, incidence, 1e-3);
  EXPECT_NEAR(0.0, slope_across, 1e-12);
}

TEST(MbPrGetIncidenceGrid, AlongTrackSlope) {
  // heading north, the seafloor deepens ahead by 10 degrees: a beam straight
  // down meets it at 10 degrees in the along track plane
  const PlaneGrid grid(1000.0, 0.0, 10.0);
  double incidence, incidence_across, incidence_along, depth, slope_across, slope_along, range;
  bool depth_found;
  int error;
  EXPECT_EQ(MB_SUCCESS, grid.Incidence(0.0, 0.0, 0.0, true, &incidence, &incidence_across, &incidence_along, &depth,
                                       &depth_found, &slope_across, &slope_along, &range, &error));
  EXPECT_NEAR(10.0, slope_along, 1e-3);
  EXPECT_NEAR(0.0, slope_across, 1e-3);
  EXPECT_NEAR(10.0, incidence, 1e-3);
  EXPECT_NEAR(10.0, incidence_along, 1e-3);
  EXPECT_NEAR(0.0, incidence_across, 1e-3);
}

TEST(MbPrGetIncidenceGrid, HeadingEast) {
  // heading east: south is starboard; a seafloor deepening to the south deepens to starboard
  const PlaneGrid grid(1000.0, 0.0, -10.0);
  double incidence, incidence_across, incidence_along, depth, slope_across, slope_along, range;
  bool depth_found;
  int error;
  EXPECT_EQ(MB_SUCCESS, grid.Incidence(90.0, 500.0, 0.0, true, &incidence, &incidence_across, &incidence_along, &depth,
                                       &depth_found, &slope_across, &slope_along, &range, &error));
  EXPECT_NEAR(10.0, slope_across, 1e-3);
  EXPECT_NEAR(0.0, slope_along, 1e-3);
  const double beam = atan(500.0 / depth) * kRadToDeg;
  EXPECT_NEAR(beam + 10.0, incidence, 1e-3);
}

TEST(MbPrGetIncidenceGrid, Gaps) {
  PlaneGrid grid(1000.0, 0.0, 0.0);
  double incidence, incidence_across, incidence_along, depth, slope_across, slope_along, range;
  bool depth_found = true;
  int error = MB_ERROR_NO_ERROR;
  // outside the grid
  EXPECT_EQ(MB_FAILURE, grid.Incidence(0.0, 5000.0, 0.0, true, &incidence, &incidence_across, &incidence_along, &depth,
                                       &depth_found, &slope_across, &slope_along, &range, &error));
  EXPECT_EQ(MB_ERROR_NOT_ENOUGH_DATA, error);
  EXPECT_FALSE(depth_found);
  // a neighbour without data: the nearest cell's depth is still returned
  const int ix = static_cast<int>((1000.0 * grid.mtodeglon - grid.xmin + 0.5 * grid.dx) / grid.dx);
  const int jy = static_cast<int>((0.0 - grid.ymin + 0.5 * grid.dy) / grid.dy);
  grid.data[(ix + 1) * grid.n_rows + jy + 1] = grid.nodatavalue;
  EXPECT_EQ(MB_FAILURE, grid.Incidence(0.0, 1000.0, 0.0, true, &incidence, &incidence_across, &incidence_along, &depth,
                                       &depth_found, &slope_across, &slope_along, &range, &error));
  EXPECT_TRUE(depth_found);
  EXPECT_NEAR(1000.0, depth, 1e-3);
}

// Soundings of a ping heading east on the seafloor of a plane grid that deepens to the east by 10 degrees:
// they lie 500 m ahead of the sonar, from port to starboard, and are shallower than the grid by a given height.
struct Ping {
  static constexpr int kBeams = 41;
  bool known = false;
  std::vector<char> beamflag;
  std::vector<double> bath, acrosstrack, alongtrack, work;

  explicit Ping(double height) : beamflag(kBeams, MB_FLAG_NONE), work(kBeams) {
    for (int i = 0; i < kBeams; i++) {
      acrosstrack.push_back(50.0 * (i - kBeams / 2));
      alongtrack.push_back(500.0);
      bath.push_back(1000.0 + 500.0 * tan(10.0 * kDegToRad) - height);
    }
  }

  int Offset(const PlaneGrid &grid, double *offset, int *error) {
    return mb_pr_get_grid_offset(0, kBeams, beamflag.data(), bath.data(), acrosstrack.data(), alongtrack.data(), 0.0, 0.0,
                                 grid.mtodeglon, grid.mtodeglat, 1.0, 0.0, grid.n_columns, grid.n_rows, grid.xmin,
                                 grid.ymin, grid.dx, grid.dy, grid.nodatavalue, grid.data.data(), work.data(), &known,
                                 offset, error);
  }
};

TEST(MbPrGetGridOffset, TideInTheSoundings) {
  // the nearest cells lie at most half a cell (6 m) before or behind the soundings: 1 m in depth
  const PlaneGrid grid(1000.0, 10.0, 0.0);
  double level = -999.0;
  int error = MB_ERROR_BAD_PARAMETER;
  EXPECT_EQ(MB_SUCCESS, Ping(0.0).Offset(grid, &level, &error));
  EXPECT_EQ(MB_ERROR_NO_ERROR, error);
  EXPECT_NEAR(0.0, level, 1.0);
  for (const double height : {3.0, -3.0, 50.0}) {
    double offset = -999.0;
    EXPECT_EQ(MB_SUCCESS, Ping(height).Offset(grid, &offset, &error));
    EXPECT_NEAR(height, offset - level, 1e-6);
  }
}

TEST(MbPrGetGridOffset, OutliersAndFlaggedSoundings) {
  const PlaneGrid grid(1000.0, 10.0, 0.0);
  double level, offset;
  int error;
  Ping(3.0).Offset(grid, &level, &error);
  // a third of the soundings is flagged, a few others are far off
  Ping ping(3.0);
  for (int i = 0; i < Ping::kBeams; i += 3) {
    ping.bath[i] = 100.0;
    ping.beamflag[i] = MB_FLAG_FLAG + MB_FLAG_MANUAL;
  }
  ping.bath[10] = 200.0;
  ping.bath[11] = 300.0;
  EXPECT_EQ(MB_SUCCESS, ping.Offset(grid, &offset, &error));
  EXPECT_NEAR(level, offset, 1e-6);
  EXPECT_TRUE(ping.known);
}

TEST(MbPrGetGridOffset, FlaggedPings) {
  const PlaneGrid grid(1000.0, 10.0, 0.0);
  Ping ping(3.0);
  double level;
  int error;
  ping.Offset(grid, &level, &error);
  for (char &flag : ping.beamflag)
    flag = MB_FLAG_FLAG + MB_FLAG_MANUAL;
  // a ping after usable ones keeps their offset, the first pings of a file take that of their flagged soundings
  double offset = 1.5;
  EXPECT_EQ(MB_FAILURE, ping.Offset(grid, &offset, &error));
  EXPECT_EQ(1.5, offset);
  ping.known = false;
  EXPECT_EQ(MB_SUCCESS, ping.Offset(grid, &offset, &error));
  EXPECT_NEAR(level, offset, 1e-6);
  EXPECT_FALSE(ping.known);
}

TEST(MbPrGetGridOffset, FewSoundingsOnTheGrid) {
  PlaneGrid grid(1000.0, 10.0, 0.0);
  Ping ping(3.0);
  double level;
  int error;
  EXPECT_EQ(MB_SUCCESS, ping.Offset(grid, &level, &error));
  // cells without data and flagged soundings are left out: the offset of the ping before is kept if too few remain
  for (int i = 0; i < grid.n_columns; i++)
    for (int j = grid.n_rows / 2; j < grid.n_rows; j++)
      grid.data[i * grid.n_rows + j] = grid.nodatavalue;
  double offset = -999.0;
  EXPECT_EQ(MB_SUCCESS, ping.Offset(grid, &offset, &error));
  EXPECT_NEAR(level, offset, 1e-6);
  int nleft = 0;
  for (int i = Ping::kBeams - 1; i >= 0; i--)
    if (nleft++ >= MB_PR_GRID_OFFSET_NMIN - 1)
      ping.beamflag[i] = MB_FLAG_NULL;
  offset = 1.5;
  EXPECT_EQ(MB_FAILURE, ping.Offset(grid, &offset, &error));
  EXPECT_EQ(MB_ERROR_NOT_ENOUGH_DATA, error);
  EXPECT_EQ(1.5, offset);
  ping.beamflag[Ping::kBeams - MB_PR_GRID_OFFSET_NMIN] = MB_FLAG_NONE;
  EXPECT_EQ(MB_SUCCESS, ping.Offset(grid, &offset, &error));
  EXPECT_NEAR(level, offset, 1e-6);
  // soundings beside the grid
  for (double &distance : ping.alongtrack)
    distance = 5000.0;
  offset = 1.5;
  EXPECT_EQ(MB_FAILURE, ping.Offset(grid, &offset, &error));
  EXPECT_EQ(1.5, offset);
}

TEST(MbPrGetInsonifiedArea, BeamLimited) {
  double area = 0.0;
  int regime = -1;
  int error = MB_ERROR_BAD_PARAMETER;
  // normal incidence: the beam footprint psi_along psi_across R^2
  EXPECT_EQ(MB_SUCCESS, mb_pr_get_insonified_area(0, 1000.0, 0.0, 0.0, 1.0, 1.0, 0.001, 1500.0, &area, &regime, &error));
  EXPECT_EQ(MB_ERROR_NO_ERROR, error);
  EXPECT_EQ(0, regime);
  EXPECT_NEAR(kDegToRad * kDegToRad * 1.0e6, area, 1e-9);
  // a seafloor tilted along track enlarges it by 1 / cos
  mb_pr_get_insonified_area(0, 1000.0, 0.0, 20.0, 1.0, 1.0, 0.001, 1500.0, &area, &regime, &error);
  EXPECT_NEAR(kDegToRad * kDegToRad * 1.0e6 / cos(20.0 * kDegToRad), area, 1e-9);
}

TEST(MbPrGetInsonifiedArea, PulseLimited) {
  double area = 0.0;
  int regime = -1;
  int error;
  // 45 degrees, 1 ms pulse: c tau psi_along R / (2 sin(45))
  EXPECT_EQ(MB_SUCCESS, mb_pr_get_insonified_area(0, 1000.0, 45.0, 0.0, 1.0, 1.0, 0.001, 1500.0, &area, &regime, &error));
  EXPECT_EQ(1, regime);
  EXPECT_NEAR(1500.0 * 0.001 * kDegToRad * 1000.0 / (2.0 * sin(45.0 * kDegToRad)), area, 1e-9);
  // the sign of the across track angle (port or starboard) does not matter
  double area_port;
  mb_pr_get_insonified_area(0, 1000.0, -45.0, 0.0, 1.0, 1.0, 0.001, 1500.0, &area_port, &regime, &error);
  EXPECT_NEAR(area, area_port, 1e-9);
  // without a pulse length only the beam footprint is known
  mb_pr_get_insonified_area(0, 1000.0, 45.0, 0.0, 1.0, 1.0, 0.0, 1500.0, &area, &regime, &error);
  EXPECT_EQ(0, regime);
  EXPECT_NEAR(kDegToRad * kDegToRad * 1.0e6 / cos(45.0 * kDegToRad), area, 1e-9);
}

TEST(MbPrGetInsonifiedArea, BadParameters) {
  double area = 1.0;
  int regime = -1;
  int error = MB_ERROR_NO_ERROR;
  EXPECT_EQ(MB_FAILURE, mb_pr_get_insonified_area(0, 0.0, 10.0, 0.0, 1.0, 1.0, 0.001, 1500.0, &area, &regime, &error));
  EXPECT_EQ(MB_ERROR_BAD_PARAMETER, error);
  EXPECT_EQ(MB_FAILURE, mb_pr_get_insonified_area(0, 100.0, 90.0, 0.0, 1.0, 1.0, 0.001, 1500.0, &area, &regime, &error));
}

}  // namespace
