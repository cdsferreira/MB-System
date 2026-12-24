// See README file for copying and redistribution conditions.

// Tests of MBIO functions with a ping of a Kongsberg KMALL (format 261) file:
// an EM304 with FM pulses (NOAA Ship Okeanos Explorer, survey EX2401).

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "mbio/mb_define.h"
#include "mbio/mb_format.h"
#include "mbio/mb_status.h"
#include "mbio/mbsys_kmbes.h"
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

// A copy of a record gives the same navigation, attitude, travel times and angles.
TEST_F(MbKmallTest, CopyRecord) {
  void *copy = nullptr;
  ASSERT_EQ(MB_SUCCESS, mb_alloc(0, mbio_, &copy, &error_));
  ASSERT_EQ(MB_SUCCESS, mb_copyrecord(0, mbio_, store_, copy, &error_));
  std::vector<double> values[2];
  for (int i = 0; i < 2; i++) {
    void *store = i == 0 ? store_ : copy;
    int kind = MB_DATA_NONE;
    int time[7];
    double nav[10];
    ASSERT_EQ(MB_SUCCESS, mb_extract_nav(0, mbio_, store, &kind, time, &nav[0], &nav[1], &nav[2], &nav[3], &nav[4],
                                         &nav[5], &nav[6], &nav[7], &nav[8], &error_));
    ASSERT_EQ(MB_DATA_DATA, kind);
    values[i].assign(nav, nav + 9);
    int beams = 0;
    std::vector<double> times(beams_), angles(beams_), forward(beams_), null(beams_), heave(beams_), along(beams_);
    double draft, soundspeed;
    ASSERT_EQ(MB_SUCCESS, mb_ttimes(0, mbio_, store, &kind, &beams, times.data(), angles.data(), forward.data(),
                                    null.data(), heave.data(), along.data(), &draft, &soundspeed, &error_));
    ASSERT_EQ(beams_, beams);
    for (const std::vector<double> &beam_values : {times, angles, forward, null, heave, along})
      values[i].insert(values[i].end(), beam_values.begin(), beam_values.end());
    values[i].insert(values[i].end(), {draft, soundspeed});
  }
  EXPECT_NE(0.0, values[0][1]);  // longitude
  EXPECT_NE(0.0, values[0][2]);  // latitude
  EXPECT_EQ(values[0], values[1]);
  EXPECT_EQ(MB_SUCCESS, mb_deall(0, mbio_, &copy, &error_));
}

// The bytes of an #MSC datagram that belongs to a ping have their own memory in each copy, of more or fewer bytes.
TEST_F(MbKmallTest, CopyBytesOfDatagram) {
  void *copy_ptr = nullptr;
  ASSERT_EQ(MB_SUCCESS, mb_alloc(0, mbio_, &copy_ptr, &error_));
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_;
  const struct mbsys_kmbes_struct *copy = (struct mbsys_kmbes_struct *)copy_ptr;
  for (const std::string &bytes : {std::string("first datagram"), std::string("another, longer datagram"),
                                   std::string("short")}) {
    ASSERT_EQ(MB_SUCCESS, mb_reallocd(0, __FILE__, __LINE__, bytes.size(), (void **)&store->msc.rawbytes, &error_));
    memcpy(store->msc.rawbytes, bytes.data(), bytes.size());
    store->msc.num_rawbytes_alloc = store->msc.num_rawbytes = bytes.size();
    store->msc.header.numBytesDgm = MBSYS_KMBES_HEADER_SIZE + bytes.size() + 4;
    store->msc_read = true;
    ASSERT_EQ(MB_SUCCESS, mb_copyrecord(0, mbio_, store_, copy_ptr, &error_));
    EXPECT_TRUE(copy->msc_read);
    EXPECT_EQ(store->msc.header.numBytesDgm, copy->msc.header.numBytesDgm);
    EXPECT_NE(store->msc.rawbytes, copy->msc.rawbytes);
    EXPECT_EQ(bytes, std::string((const char *)copy->msc.rawbytes, copy->msc.num_rawbytes));
  }
  EXPECT_EQ(MB_SUCCESS, mb_deall(0, mbio_, &copy_ptr, &error_));
}

}  // namespace
