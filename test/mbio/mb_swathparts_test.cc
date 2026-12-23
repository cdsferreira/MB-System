// See README file for copying and redistribution conditions.

// Tests of mb_swathparts(), mb_swathparts_direction(), mb_swathparts_pixels() and
// mb_swathparts_lonlat() of mb_check_info.c, which find the swaths of a ping that holds more
// than one.

#include <cmath>
#include <vector>

#include "mbio/mb_define.h"
#include "mbio/mb_status.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace {

using testing::ElementsAre;

// Appends the acrosstrack distances of a swath from the side of its first beam to the other side.
void AddSwath(std::vector<double> *distances, int nbeams, double first, double last) {
  for (int i = 0; i < nbeams; i++)
    distances->push_back(first + (last - first) * (i + 0.5) / nbeams);
}

int Direction(const std::vector<double> &distances) {
  int direction = 0;
  int error = MB_ERROR_NO_ERROR;
  EXPECT_EQ(MB_SUCCESS, mb_swathparts_direction(0, distances.size(), distances.data(), &direction, &error));
  EXPECT_EQ(MB_ERROR_NO_ERROR, error);
  return direction;
}

struct Parts {
  std::vector<int> first;
  std::vector<int> middle;
};

Parts Find(const std::vector<double> &distances) {
  int nswath = 0;
  int ifirst[MB_SWATHPARTS_MAX + 1];
  int imiddle[MB_SWATHPARTS_MAX];
  int error = MB_ERROR_NO_ERROR;
  EXPECT_EQ(MB_SUCCESS, mb_swathparts(0, distances.size(), distances.data(), MB_SWATHPARTS_MAX, &nswath, ifirst,
                                      imiddle, &error));
  EXPECT_EQ(MB_ERROR_NO_ERROR, error);
  Parts parts;
  parts.first.assign(ifirst, ifirst + nswath + 1);
  parts.middle.assign(imiddle, imiddle + nswath);
  return parts;
}

TEST(MbSwathparts, OneSwath) {
  std::vector<double> distances;
  AddSwath(&distances, 400, -3000.0, 2500.0);
  const Parts parts = Find(distances);
  EXPECT_THAT(parts.first, ElementsAre(0, 400));
  EXPECT_THAT(parts.middle, ElementsAre(218));
}

TEST(MbSwathparts, TwoSwaths) {
  std::vector<double> distances;
  AddSwath(&distances, 512, -3000.0, 3000.0);
  AddSwath(&distances, 500, -3100.0, 2900.0);
  const Parts parts = Find(distances);
  EXPECT_THAT(parts.first, ElementsAre(0, 512, 1012));
  EXPECT_THAT(parts.middle, ElementsAre(256, 770));
}

TEST(MbSwathparts, FourSwaths) {
  std::vector<double> distances;
  for (int i = 0; i < 4; i++)
    AddSwath(&distances, 200, -100.0, 100.0);
  EXPECT_THAT(Find(distances).first, ElementsAre(0, 200, 400, 600, 800));
}

// Wrong soundings on the other side of the sonar do not move the border.
TEST(MbSwathparts, WrongSoundings) {
  std::vector<double> distances;
  AddSwath(&distances, 400, -3000.0, 3000.0);
  AddSwath(&distances, 400, -3000.0, 3000.0);
  for (int i = 7; i < 800; i += 20)
    distances[i] = -distances[i];
  EXPECT_THAT(Find(distances).first, ElementsAre(0, 400, 800));
}

// Empty beams have the distance 0.0. Without beams around the border it lies in the middle of the ping.
TEST(MbSwathparts, EmptyBeams) {
  std::vector<double> distances;
  AddSwath(&distances, 400, -3000.0, 3000.0);
  AddSwath(&distances, 400, -3000.0, 3000.0);
  for (int i = 330; i < 440; i++)
    distances[i] = 0.0;
  EXPECT_THAT(Find(distances).first, ElementsAre(0, 400, 800));
}

// The beams of a sonar that is mounted the other way round run from starboard to port.
TEST(MbSwathparts, StarboardToPort) {
  std::vector<double> distances;
  AddSwath(&distances, 400, 2500.0, -3000.0);
  Parts parts = Find(distances);
  EXPECT_THAT(parts.first, ElementsAre(0, 400));
  EXPECT_THAT(parts.middle, ElementsAre(182));
  AddSwath(&distances, 300, 2500.0, -3000.0);
  parts = Find(distances);
  EXPECT_THAT(parts.first, ElementsAre(0, 400, 700));
  EXPECT_THAT(parts.middle, ElementsAre(182, 536));
}

// The noise of the distances is larger than the distance between the beams.
TEST(MbSwathparts, Direction) {
  std::vector<double> distances;
  AddSwath(&distances, 400, -100.0, 100.0);
  AddSwath(&distances, 400, -100.0, 100.0);
  for (int i = 0; i < 800; i += 2)
    distances[i] += 3.0;
  EXPECT_EQ(1, Direction(distances));
  for (double &distance : distances)
    distance = -distance;
  EXPECT_EQ(-1, Direction(distances));
  EXPECT_EQ(1, Direction({}));
  EXPECT_EQ(1, Direction(std::vector<double>(100, 0.0)));
}

// The two heads of an EM 3002 overlap in the middle: together they are one swath, and the second side begins with the
// second head.
TEST(MbSwathparts, TwoHeads) {
  std::vector<double> distances;
  AddSwath(&distances, 254, -150.0, 10.5);
  AddSwath(&distances, 254, -10.0, 150.0);
  const Parts parts = Find(distances);
  EXPECT_THAT(parts.first, ElementsAre(0, 508));
  EXPECT_THAT(parts.middle, ElementsAre(254));
}

// The same with two transmit sectors in each of the two swaths of a ping.
TEST(MbSwathparts, OverlappingSectors) {
  std::vector<double> distances;
  for (int i = 0; i < 2; i++) {
    AddSwath(&distances, 244, -150.0, 9.2);
    AddSwath(&distances, 268, -8.8, 150.0);
  }
  const Parts parts = Find(distances);
  EXPECT_THAT(parts.first, ElementsAre(0, 512, 1024));
  EXPECT_THAT(parts.middle, ElementsAre(244, 756));
}

TEST(MbSwathparts, NothingToFind) {
  EXPECT_THAT(Find({}).first, ElementsAre(0, 0));
  const Parts parts = Find(std::vector<double>(100, 0.0));
  EXPECT_THAT(parts.first, ElementsAre(0, 100));
  EXPECT_THAT(parts.middle, ElementsAre(50));
}

TEST(MbSwathpartsPixels, SameSwathsAsBeams) {
  std::vector<double> pixels;
  AddSwath(&pixels, 1024, -3000.0, 3000.0);
  AddSwath(&pixels, 1024, -3000.0, 3000.0);
  int nswath = 2;
  int ifirst[MB_SWATHPARTS_MAX + 1] = {0, 512, 1012};
  int ipixel[MB_SWATHPARTS_MAX + 1];
  int error = MB_ERROR_NO_ERROR;
  EXPECT_EQ(MB_SUCCESS, mb_swathparts_pixels(0, pixels.size(), pixels.data(), &nswath, ifirst, ipixel, &error));
  EXPECT_EQ(2, nswath);
  EXPECT_THAT(std::vector<int>(ipixel, ipixel + 3), ElementsAre(0, 1024, 2048));
}

// Sidescan with one swath only: beams and pixels are taken as one swath.
TEST(MbSwathpartsPixels, OtherSwathsThanBeams) {
  std::vector<double> pixels;
  AddSwath(&pixels, 1024, -3000.0, 3000.0);
  int nswath = 2;
  int ifirst[MB_SWATHPARTS_MAX + 1] = {0, 512, 1012};
  int ipixel[MB_SWATHPARTS_MAX + 1];
  int error = MB_ERROR_NO_ERROR;
  EXPECT_EQ(MB_SUCCESS, mb_swathparts_pixels(0, pixels.size(), pixels.data(), &nswath, ifirst, ipixel, &error));
  EXPECT_EQ(1, nswath);
  EXPECT_THAT(std::vector<int>(ifirst, ifirst + 2), ElementsAre(0, 1012));
  EXPECT_THAT(std::vector<int>(ipixel, ipixel + 2), ElementsAre(0, 1024));
}

// The same ping from positions, for a ship that heads southwest across the longitude of 180 degrees.
TEST(MbSwathpartsLonlat, AcrossDateLine) {
  std::vector<double> distances;
  AddSwath(&distances, 400, -3000.0, 3000.0);
  AddSwath(&distances, 400, -3100.0, 2900.0);
  const double navlon = 179.999;
  const double navlat = -52.0;
  const double heading = 230.0;
  double mtodeglon, mtodeglat;
  mb_coor_scale(0, navlat, &mtodeglon, &mtodeglat);
  std::vector<double> lon, lat;
  for (const double distance : distances) {
    double x = navlon + cos(DTR * heading) * distance * mtodeglon;
    if (x > 180.0)
      x -= 360.0;
    lon.push_back(x);
    lat.push_back(navlat - sin(DTR * heading) * distance * mtodeglat);
  }
  int nswath = 0;
  int ifirst[MB_SWATHPARTS_MAX + 1];
  int imiddle[MB_SWATHPARTS_MAX];
  int error = MB_ERROR_NO_ERROR;
  EXPECT_EQ(MB_SUCCESS, mb_swathparts_lonlat(0, distances.size(), navlon, navlat, heading, lon.data(), lat.data(),
                                             MB_SWATHPARTS_MAX, &nswath, ifirst, imiddle, &error));
  ASSERT_EQ(2, nswath);
  EXPECT_THAT(std::vector<int>(ifirst, ifirst + 3), ElementsAre(0, 400, 800));
  EXPECT_THAT(std::vector<int>(imiddle, imiddle + 2), ElementsAre(200, 607));
}

}  // namespace
