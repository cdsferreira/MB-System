// See README file for copying and redistribution conditions.

// Tests of the GSAB fit and the beam pattern tables of mb_process.c
// (mb_pr_gsab, mb_pr_fit_gsab, mb_pr_bspattern_*) on synthetic data.

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "mbio/mb_define.h"
#include "mbio/mb_process.h"
#include "mbio/mb_status.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace {

TEST(MbProcessBsPatternTest, GsabValue) {
  // A only: the near-specular Gaussian at its centre and one width out
  const double gsab[MB_PR_GSAB_NPAR] = {0.01, 5.0, 0.0, 2.0, 0.0, 20.0};
  EXPECT_NEAR(-20.0, mb_pr_gsab(gsab, 0.0), 1e-9);
  EXPECT_NEAR(-20.0 + 10.0 * log10(exp(-0.5)), mb_pr_gsab(gsab, 5.0), 1e-9);
  // C cos^D only: Lambert's law
  const double lambert[MB_PR_GSAB_NPAR] = {0.0, 5.0, 0.001, 2.0, 0.0, 20.0};
  EXPECT_NEAR(-30.0 + 20.0 * log10(cos(M_PI / 3.0)), mb_pr_gsab(lambert, 60.0), 1e-9);
}

TEST(MbProcessBsPatternTest, FitRecoversCurve) {
  const double truth[MB_PR_GSAB_NPAR] = {0.02, 4.0, 0.0008, 2.5, 0.002, 18.0};
  std::vector<double> angle, level, weight;
  for (double theta = 0.25; theta < 70.0; theta += 0.5) {
    angle.push_back(theta);
    level.push_back(mb_pr_gsab(truth, theta));
    weight.push_back(100.0);
  }
  double gsab[MB_PR_GSAB_NPAR];
  double rms = -1.0;
  int error = MB_ERROR_NO_ERROR;
  ASSERT_EQ(MB_SUCCESS, mb_pr_fit_gsab(0, static_cast<int>(angle.size()), angle.data(), level.data(), weight.data(),
                                       gsab, &rms, &error));
  EXPECT_EQ(MB_ERROR_NO_ERROR, error);
  EXPECT_LT(rms, 0.05);
  for (size_t i = 0; i < angle.size(); i++)
    EXPECT_NEAR(level[i], mb_pr_gsab(gsab, angle[i]), 0.2) << "angle " << angle[i];
}

TEST(MbProcessBsPatternTest, FitNeedsData) {
  const double angle[3] = {1.0, 20.0, 40.0};
  const double level[3] = {-20.0, -25.0, -30.0};
  const double weight[3] = {1.0, 1.0, 1.0};
  double gsab[MB_PR_GSAB_NPAR];
  double rms;
  int error = MB_ERROR_NO_ERROR;
  EXPECT_EQ(MB_FAILURE, mb_pr_fit_gsab(0, 3, angle, level, weight, gsab, &rms, &error));
  EXPECT_EQ(MB_ERROR_NOT_ENOUGH_DATA, error);
}

// a table with two transmit sectors: sector 0 (port, beam angles -60..-1)
// with residual +1 dB, sector 1 (starboard, 0..60) with a ramp of 0.05 dB/degree
struct Pattern {
  mb_pr_bspattern_struct table;
  Pattern(int key_mode, double dangle, int min_count) {
    int error;
    mb_pr_bspattern_init(0, &table, key_mode, dangle, min_count, &error);
    for (int repeat = 0; repeat < 10; repeat++)
      for (int a = -60; a <= 60; a++) {
        const int sector = a < 0 ? 0 : 1;
        const double residual = sector == 0 ? 1.0 : 0.05 * a;
        mb_pr_bspattern_add(0, &table, sector, sector == 0 ? 12034.0 : 12960.0, 0.00251, a, residual, &error);
      }
    mb_pr_bspattern_finish(0, &table, &error);
  }
  ~Pattern() {
    int error;
    mb_pr_bspattern_free(0, &table, &error);
  }
};

TEST(MbProcessBsPatternTest, TableKeysAndOffset) {
  Pattern p(MB_PR_BSPATTERN_KEY_SECTOR, 1.0, 5);
  ASSERT_EQ(2, p.table.nkeys);
  EXPECT_EQ(0, p.table.key[0].sector);
  EXPECT_DOUBLE_EQ(12000.0, p.table.key[0].frequency);  // rounded to 100 Hz
  EXPECT_NEAR(0.0025, p.table.key[0].pulse_length, 1e-12);  // rounded to 0.1 ms
  EXPECT_DOUBLE_EQ(13000.0, p.table.key[1].frequency);
  // the mean residual over all beams is removed
  const double mean = (60 * 1.0 + 0.05 * (60 * 61 / 2)) / 121.0;
  EXPECT_NEAR(mean, p.table.offset, 1e-9);
  double residual;
  int error;
  ASSERT_EQ(MB_SUCCESS, mb_pr_bspattern_get(0, &p.table, 0, 12010.0, 0.0025, -30.0, &residual, &error));
  EXPECT_NEAR(1.0 - mean, residual, 1e-9);
  ASSERT_EQ(MB_SUCCESS, mb_pr_bspattern_get(0, &p.table, 1, 12990.0, 0.0025, 20.5, &residual, &error));
  EXPECT_NEAR(0.05 * 20.5 - mean, residual, 1e-9);  // interpolated between bins
  // unknown key, angle outside the table
  EXPECT_EQ(MB_FAILURE, mb_pr_bspattern_get(0, &p.table, 2, 12000.0, 0.0025, 10.0, &residual, &error));
  EXPECT_EQ(MB_FAILURE, mb_pr_bspattern_get(0, &p.table, 1, 13000.0, 0.0025, 75.0, &residual, &error));
  // too few beams per bin: nothing usable
  Pattern sparse(MB_PR_BSPATTERN_KEY_SECTOR, 1.0, 11);
  EXPECT_EQ(MB_FAILURE, mb_pr_bspattern_get(0, &sparse.table, 1, 13000.0, 0.0025, 10.0, &residual, &error));
}

TEST(MbProcessBsPatternTest, AngleKeyAndRoundTrip) {
  Pattern p(MB_PR_BSPATTERN_KEY_ANGLE, 2.0, 5);
  ASSERT_EQ(1, p.table.nkeys);
  EXPECT_EQ(-1, p.table.key[0].sector);
  const std::string file = testing::TempDir() + "mb_process_bs_pattern_test.bsp";
  int error;
  ASSERT_EQ(MB_SUCCESS, mb_pr_bspattern_write(0, file.c_str(), "test", &p.table, &error));
  mb_pr_bspattern_struct read;
  ASSERT_EQ(MB_SUCCESS, mb_pr_bspattern_read(0, file.c_str(), &read, &error));
  remove(file.c_str());
  EXPECT_EQ(MB_PR_BSPATTERN_KEY_ANGLE, read.key_mode);
  EXPECT_DOUBLE_EQ(2.0, read.dangle);
  ASSERT_EQ(1, read.nkeys);
  for (double a = -59.0; a <= 59.0; a += 0.7) {
    double expected, got;
    ASSERT_EQ(MB_SUCCESS, mb_pr_bspattern_get(0, &p.table, 5, 1.0, 1.0, a, &expected, &error));
    ASSERT_EQ(MB_SUCCESS, mb_pr_bspattern_get(0, &read, 0, 2.0, 2.0, a, &got, &error));
    EXPECT_NEAR(expected, got, 1e-3) << "angle " << a;
  }
  mb_pr_bspattern_free(0, &read, &error);
  EXPECT_EQ(MB_FAILURE, mb_pr_bspattern_read(0, file.c_str(), &read, &error));
  EXPECT_EQ(MB_ERROR_OPEN_FAIL, error);
}

TEST(MbProcessBsPatternTest, ApplyBeamsAndPixels) {
  Pattern p(MB_PR_BSPATTERN_KEY_SECTOR, 1.0, 5);
  const int nbeams = 3;
  const char beamflag[nbeams] = {MB_FLAG_NONE, MB_FLAG_NULL, MB_FLAG_NONE};
  const double acrosstrack[nbeams] = {-100.0, 0.0, 100.0};
  double amp[nbeams] = {-30.0, -30.0, -30.0};
  const int sector[nbeams] = {0, 1, 1};
  const double frequency[nbeams] = {12000.0, 13000.0, 13000.0};
  const double pulse[nbeams] = {0.0025, 0.0025, 0.0025};
  const double rx_angle[nbeams] = {-40.0, 0.0, 40.0};
  const int npixels = 3;
  double ss[npixels] = {-25.0, MB_SIDESCAN_NULL, -25.0};
  const double ssacrosstrack[npixels] = {-90.0, 0.0, 95.0};
  int namp, nss, error;
  ASSERT_EQ(MB_SUCCESS, mb_pr_bspattern_apply(0, &p.table, nbeams, beamflag, acrosstrack, amp, sector, frequency, pulse,
                                              rx_angle, npixels, ss, ssacrosstrack, &namp, &nss, &error));
  const double mean = p.table.offset;
  EXPECT_EQ(2, namp);
  EXPECT_EQ(2, nss);
  EXPECT_NEAR(-30.0 - (1.0 - mean), amp[0], 1e-9);
  EXPECT_DOUBLE_EQ(-30.0, amp[1]);  // null beam unchanged
  EXPECT_NEAR(-30.0 - (2.0 - mean), amp[2], 1e-9);
  EXPECT_NEAR(-25.0 - (1.0 - mean), ss[0], 1e-9);
  EXPECT_DOUBLE_EQ(MB_SIDESCAN_NULL, ss[1]);
  EXPECT_NEAR(-25.0 - (2.0 - mean), ss[2], 1e-9);
}

}  // namespace
