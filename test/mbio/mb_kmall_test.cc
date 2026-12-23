// See README file for copying and redistribution conditions.

// Tests of MBIO functions with a ping of a Kongsberg KMALL (format 261) file:
// an EM304 with FM pulses (NOAA Ship Okeanos Explorer, survey EX2401).

#include <cstdio>
#include <string>
#include <vector>

#include "mbio/mb_define.h"
#include "mbio/mb_format.h"
#include "mbio/mb_status.h"
#include <gtest/gtest.h>

namespace {

class MbKmallTest : public testing::Test {
 protected:
  // Reads the file up to its survey ping.
  void SetUp() override {
    char file[MB_PATH_MAXLINE];
    snprintf(file, sizeof(file), "%s", MB_TESTDATA_DIR "/mb261/0367_20240503_073513_EX2401_MB.snipped.kmall");
    double bounds[4] = {-360.0, 360.0, -90.0, 90.0};
    int begin[7] = {1962, 2, 21, 10, 30, 0, 0};
    int end[7] = {2062, 2, 21, 10, 30, 0, 0};
    double begin_d, end_d;
    int beams_bath, beams_amp, pixels_ss;
    ASSERT_EQ(MB_SUCCESS, mb_read_init(0, file, MBF_KEMKMALL, 1, 0, bounds, begin, end, 0.0, 1.0e9, &mbio_, &begin_d,
                                       &end_d, &beams_bath, &beams_amp, &pixels_ss, &error_));
    char *flags = nullptr;
    double *values[7] = {};
    ASSERT_EQ(MB_SUCCESS, mb_register_array(0, mbio_, MB_MEM_TYPE_BATHYMETRY, sizeof(char), (void **)&flags, &error_));
    for (int i = 0; i < 7; i++) {
      const int type = i < 3 ? MB_MEM_TYPE_BATHYMETRY : i == 3 ? MB_MEM_TYPE_AMPLITUDE : MB_MEM_TYPE_SIDESCAN;
      ASSERT_EQ(MB_SUCCESS, mb_register_array(0, mbio_, type, sizeof(double), (void **)&values[i], &error_));
    }
    int kind = MB_DATA_NONE;
    while (error_ <= MB_ERROR_NO_ERROR && kind != MB_DATA_DATA) {
      int time[7];
      double time_d, lon, lat, speed, heading, distance, altitude, depth;
      char comment[MB_COMMENT_MAXLINE];
      mb_get_all(0, mbio_, &store_, &kind, time, &time_d, &lon, &lat, &speed, &heading, &distance, &altitude, &depth,
                 &beams_, &beams_amp, &pixels_ss, flags, values[0], values[3], values[1], values[2], values[4], values[5],
                 values[6], comment, &error_);
    }
    ASSERT_EQ(MB_DATA_DATA, kind);
    ASSERT_GE(beams_, 800);
    error_ = MB_ERROR_NO_ERROR;
  }

  void TearDown() override { mb_close(0, &mbio_, &error_); }

  void *mbio_ = nullptr;
  void *store_ = nullptr;
  int beams_ = 0;
  int error_ = MB_ERROR_NO_ERROR;
};

// All transmit sectors of the ping sent an FM pulse with rising frequency.
TEST_F(MbKmallTest, PulseTypes) {
  int kind = MB_DATA_NONE;
  int beams = 0;
  std::vector<int> pulses(beams_, -1);
  ASSERT_EQ(MB_SUCCESS, mb_pulses(0, mbio_, store_, &kind, &beams, pulses.data(), &error_));
  ASSERT_EQ(beams_, beams);
  EXPECT_EQ(std::vector<int>(beams_, MB_PULSE_UPCHIRP), pulses);
}

// The sidescan is in decibels.
TEST_F(MbKmallTest, SidescanType) {
  int type = -1;
  ASSERT_EQ(MB_SUCCESS, mb_sidescantype(0, mbio_, store_, &type, &error_));
  EXPECT_EQ(MB_SIDESCAN_LOGARITHMIC, type);
}

}  // namespace
