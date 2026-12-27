/*--------------------------------------------------------------------
 *    The MB-system:  mbpreprocess.c  1/8/2014
 *
 *    Copyright (c) 2014-2025 by
 *    David W. Caress (caress@mbari.org)
 *      Monterey Bay Aquarium Research Institute
 *      Moss Landing, California, USA
 *    Dale N. Chayes 
 *      Center for Coastal and Ocean Mapping
 *      University of New Hampshire
 *      Durham, New Hampshire, USA
 *    Christian dos Santos Ferreira
 *      MARUM
 *      University of Bremen
 *      Bremen Germany
 *     
 *    MB-System was created by Caress and Chayes in 1992 at the
 *      Lamont-Doherty Earth Observatory
 *      Columbia University
 *      Palisades, NY 10964
 *
 *    See README.md file for copying and redistribution conditions.
 *--------------------------------------------------------------------*/
/*
 * MBpreprocess handles preprocessing of swath sonar data as part of setting
 * up an MB-System processing structure for a dataset.
 *
 * This program replaces the several format-specific preprocessing programs
 * found in MB-System version 5 releases with a single program for version 6.
 *
 * Author:  D. W. Caress
 * Date:  January 8, 2014
 */

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <getopt.h>
#include <map>
#include <set>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "mb_aux.h"
#include "mb_define.h"
#include "mb_format.h"
#include "mb_io.h"
#include "mb_process.h"
#include "mb_status.h"

/* One shell word for system() or popen(): the text quoted, or the text itself
   if it cannot be quoted (as before quoting was added) */
static const char *shell_word(const char *text, char *out, size_t size) {
  return mb_shell_quote(text, out, size) != nullptr ? out : text;
}
#include "mbsys_kmbes.h"
#include "mbsys_ldeoih.h"
#include "mbsys_simrad.h"
#include "mbsys_simrad2.h"
#include "mbsys_simrad3.h"

constexpr int MBPREPROCESS_ALLOC_CHUNK = 1000;

/* Longest time overlap of the ancillary data of two files (s) that is taken for
   normal: some systems repeat the last seconds of a file (up to 22 s seen in
   Reson 7k files) at the start of the next one. */
constexpr double MBPREPROCESS_OVERLAP_MAX = 60.0;

/* Longest time between two navigation, heading or depth samples logged in the swath
   files (s) over which the values are interpolated for kmall pings. Pings in longer
   gaps, or before the first or after the last sample, keep the position, heading and
   depth logged in them (see nav_gap_max in mb_process.h). */
constexpr double MBPREPROCESS_GAP_MAX = 2.0;

/* The same for roll and pitch, which change faster. Kmall pings do not have them, but the sonar used
   them for the soundings stored in the pings, from which they are calculated in longer gaps (see
   attitude_gap_max in mb_process.h): in tests with real data this was better than to interpolate
   from about 0.5 s on, with EM 2040 from about 1 s on. */
constexpr double MBPREPROCESS_ATTITUDE_GAP_MAX = 0.5;

/* Longest time between two attitude samples (s) from which the depth of the sonar gets a new
   heave, which changes faster (see heave_gap_max in mb_process.h) */
constexpr double MBPREPROCESS_HEAVE_GAP_MAX = 0.25;

typedef enum {
    MBPREPROCESS_MERGE_OFF = 0,
    MBPREPROCESS_MERGE_FILE = 1,
    MBPREPROCESS_MERGE_ASYNC = 2,
} merge_t;

constexpr mb_u_char MBPREPROCESS_TIME_LATENCY_APPLY_NONE = 0x00;
constexpr mb_u_char MBPREPROCESS_TIME_LATENCY_APPLY_NAV = 0x01;
constexpr mb_u_char MBPREPROCESS_TIME_LATENCY_APPLY_SENSORDEPTH = 0x02;
constexpr mb_u_char MBPREPROCESS_TIME_LATENCY_APPLY_ALTITUDE = 0x04;
constexpr mb_u_char MBPREPROCESS_TIME_LATENCY_APPLY_HEADING = 0x08;
constexpr mb_u_char MBPREPROCESS_TIME_LATENCY_APPLY_ATTITUDE = 0x10;
constexpr mb_u_char MBPREPROCESS_TIME_LATENCY_APPLY_SOUNDSPEED = 0x20;
constexpr mb_u_char MBPREPROCESS_TIME_LATENCY_APPLY_UNUSED = 0x40;
constexpr mb_u_char MBPREPROCESS_TIME_LATENCY_APPLY_ALL_ANCILLIARY = 0x7F;
constexpr mb_u_char MBPREPROCESS_TIME_LATENCY_APPLY_SURVEY = 0x80;
constexpr mb_u_char MBPREPROCESS_TIME_LATENCY_APPLY_ALL = 0xFF;

/* Reson 7k (format 89) asynchronous data sources, highest priority first,
   following the order the format 89 reader uses itself (mbr_reson7k3.c):
   position 1015 Navigation, 1003 Position; sensor depth 1015 Navigation
   (the earlier default of this program), 1008 Depth; heading 1015
   Navigation, 1016 Attitude, 1013 Heading, 1004 Custom Attitude; roll,
   pitch and heave 1016 Attitude, 1012 Roll Pitch Heave, 1004 Custom Attitude. */
constexpr int MBPREPROCESS_RESON7K3_NAV_SOURCES[] = {MB_DATA_NAV, MB_DATA_NAV1};
constexpr int MBPREPROCESS_RESON7K3_SENSORDEPTH_SOURCES[] = {MB_DATA_NAV, MB_DATA_SENSORDEPTH};
constexpr int MBPREPROCESS_RESON7K3_HEADING_SOURCES[] = {MB_DATA_NAV, MB_DATA_ATTITUDE, MB_DATA_HEADING,
                                                         MB_DATA_ATTITUDE2};
constexpr int MBPREPROCESS_RESON7K3_ATTITUDE_SOURCES[] = {MB_DATA_ATTITUDE, MB_DATA_ATTITUDE1, MB_DATA_ATTITUDE2};

/* Survey records that a file merged with them does not cover: those before its first or after its last
   value, which get that value, and those in a gap of the file, which get values interpolated between
   the two values around it. A gap is longer than MBPREPROCESS_GAP_MAX and more than three times as
   long as the usual (median) time between two values of the file. */
struct outside_records {
  int num = 0;
  double time_max = 0.0;
  int num_gap = 0;
  double gap_max = 0.0;
  /* the times in text files are rounded */
  static constexpr double time_tolerance = 0.01;
  static double gap_limit(const double *values_time_d, int num_values) {
    if (num_values < 2)
      return MBPREPROCESS_GAP_MAX;
    std::vector<double> steps(num_values - 1);
    for (int i = 0; i < num_values - 1; i++)
      steps[i] = values_time_d[i + 1] - values_time_d[i];
    std::nth_element(steps.begin(), steps.begin() + steps.size() / 2, steps.end());
    return std::max(MBPREPROCESS_GAP_MAX, 3.0 * steps[steps.size() / 2]);
  }
  /* Time to the nearest value if time_d is before the first or after the last value or in a gap, else 0 */
  static double not_covered(const double *values_time_d, int num_values, double limit, double time_d) {
    if (num_values < 1)
      return 0.0;
    const double *next = std::upper_bound(values_time_d, values_time_d + num_values, time_d);
    if (next == values_time_d)
      return next[0] - time_d;
    if (next == values_time_d + num_values)
      return time_d - next[-1];
    return next[0] - next[-1] > limit ? std::min(next[0] - time_d, time_d - next[-1]) : 0.0;
  }
  /* Return true if time_d is a time of the values or between two of them that are not farther apart than limit */
  static bool covered(const double *values_time_d, int num_values, double limit, double time_d) {
    const double *next = std::lower_bound(values_time_d, values_time_d + num_values, time_d);
    return next < values_time_d + num_values
           && (next[0] == time_d || (next > values_time_d && next[0] - next[-1] <= limit));
  }
  void add(const double *values_time_d, int num_values, double limit, double time_d) {
    const double outside = std::max(values_time_d[0] - time_d, time_d - values_time_d[num_values - 1]);
    if (outside > time_tolerance) {
      num++;
      time_max = std::max(time_max, outside);
    }
    const double *next = std::upper_bound(values_time_d, values_time_d + num_values, time_d);
    if (next > values_time_d && next < values_time_d + num_values && next[0] - next[-1] > limit) {
      num_gap++;
      gap_max = std::max(gap_max, next[0] - next[-1]);
    }
  }
  void warn(const char *values, int num_records, const char *file) const {
    if (num > 0)
      fprintf(stderr, "\nWarning: %d of %d survey records of %s are before the first or after the last\n"
              "value of the %s file (up to %.2f s) and have that value\n", num, num_records, file, values, time_max);
    if (num_gap > 0)
      fprintf(stderr, "\nWarning: %d of %d survey records of %s are in a gap of the %s file (up to\n"
              "%.2f s long) and have values interpolated between the two around it\n", num_gap, num_records, file, values,
              gap_max);
  }
};

/* Choose the asynchronous source automatically from the record kinds found in
   a file: switch *async to kind if kind is one of the sources and either no
   data have been taken from the current source yet or kind has a higher
   priority. Data already taken from a lower priority source are discarded
   (*n = n_start, the number of data taken from the files before), so the
   values of a file are never a mixture of two sources. */
template <size_t N>
static void mbpreprocess_auto_source(int kind, const int (&sources)[N], int *async, int n_start, int *n) {
  if (kind == *async)
    return;
  size_t rank_kind = N;
  size_t rank_async = N;
  for (size_t i = 0; i < N; i++) {
    if (sources[i] == kind)
      rank_kind = i;
    if (sources[i] == *async)
      rank_async = i;
  }
  if (rank_kind < N && (*n == n_start || rank_kind < rank_async)) {
    *async = kind;
    *n = n_start;
  }
}

/* Put a table of ancillary data into time order, as the interpolation needs
   increasing times. The first pass appends the samples of the input files to
   the table in the order of the datalist: starts[i] is the index of the first
   sample of file i, n the number of samples and columns[0] the times. Only
   whole files are moved: the samples of one file stay together and in the order
   read. The files are ordered by the times of their middle samples, as a single
   wrong time at the start of a file must not move all its data. Pairs of files
   whose samples overlap by more than MBPREPROCESS_OVERLAP_MAX are added to
   overlaps; for the same reason this is judged without the first and the last
   sample of each file. */
static void mbpreprocess_sort_table(const std::vector<int> &starts, int n, const std::vector<double *> &columns,
                                    std::set<std::pair<int, int>> *overlaps) {
  struct part {
    int file;
    int start;
    int end;
  };
  std::vector<part> parts;
  for (int i = 0; i < static_cast<int>(starts.size()); i++) {
    const int end = i + 1 < static_cast<int>(starts.size()) ? starts[i + 1] : n;
    if (end > starts[i])
      parts.push_back({i, starts[i], end});
  }

  const double *time_d = columns[0];
  auto earlier = [time_d](const part &a, const part &b) {
    return time_d[a.start + (a.end - a.start) / 2] < time_d[b.start + (b.end - b.start) / 2];
  };
  const bool in_order = std::is_sorted(parts.begin(), parts.end(), earlier);
  if (!in_order)
    std::stable_sort(parts.begin(), parts.end(), earlier);

  auto first = [time_d](const part &p) { return time_d[std::min(p.start + 1, p.end - 1)]; };
  auto last = [time_d](const part &p) { return time_d[std::max(p.end - 2, p.start)]; };
  size_t latest = 0;
  for (size_t i = 1; i < parts.size(); i++) {
    if (first(parts[i]) < last(parts[latest]) - MBPREPROCESS_OVERLAP_MAX)
      overlaps->insert({std::min(parts[i].file, parts[latest].file), std::max(parts[i].file, parts[latest].file)});
    if (last(parts[i]) > last(parts[latest]))
      latest = i;
  }

  if (!in_order) {
    std::vector<double> sorted;
    sorted.reserve(n);
    for (double *column : columns) {
      sorted.clear();
      for (const part &p : parts)
        sorted.insert(sorted.end(), column + p.start, column + p.end);
      std::copy(sorted.begin(), sorted.end(), column);
    }
  }
}

/* The sources and the sensor offsets of a platform model, to tell whether the
   models of two files are the same */
static std::vector<double> mbpreprocess_platform_values(const struct mb_platform_struct *platform) {
  std::vector<double> values = {static_cast<double>(platform->source_bathymetry),
                                static_cast<double>(platform->source_position),
                                static_cast<double>(platform->source_depth),
                                static_cast<double>(platform->source_heading),
                                static_cast<double>(platform->source_rollpitch),
                                static_cast<double>(platform->source_heave)};
  for (int i = 0; i < platform->num_sensors; i++) {
    for (int j = 0; j < platform->sensors[i].num_offsets; j++) {
      const struct mb_sensor_offset_struct &offset = platform->sensors[i].offsets[j];
      values.insert(values.end(), {offset.position_offset_x, offset.position_offset_y, offset.position_offset_z,
                                   offset.attitude_offset_heading, offset.attitude_offset_roll,
                                   offset.attitude_offset_pitch});
    }
  }
  return values;
}
/*--------------------------------------------------------------------*/
/* Get the position, depth and attitude of a sensor of the platform at a KMALL ping. The preprocessed
    ping has the position of the vessel reference point, the depth of the transmit array of the sonar
    and the attitude of the vessel. */
static int mbpreprocess_kmall_sensor_nav(int verbose, const struct mbsys_kmbes_struct *store,
                                         struct mb_platform_struct *platform, int target_sensor, int isensor, int ioffset,
                                         double *navlon, double *navlat, double *sensordepth, double *heading, double *roll,
                                         double *pitch, int *error) {
  const auto &mrz = store->mrz[0].pingInfo;
  const auto &xmt = store->xmt[0].xmtPingInfo;
  double sonar_x, sonar_y, sonar_z;
  double lever_x, lever_y, lever_z;
  int status = mb_platform_lever_origin(verbose, (void *)platform, target_sensor, 0, xmt.heading, xmt.roll, xmt.pitch,
                                        &sonar_x, &sonar_y, &sonar_z, error);
  if (status == MB_SUCCESS)
    status = mb_platform_lever_origin(verbose, (void *)platform, isensor, ioffset, xmt.heading, xmt.roll, xmt.pitch,
                                      &lever_x, &lever_y, &lever_z, error);
  if (status == MB_SUCCESS) {
    double mtodeglon, mtodeglat;
    mb_coor_scale(verbose, mrz.latitude_deg, &mtodeglon, &mtodeglat);
    *navlon = mrz.longitude_deg + lever_x * mtodeglon;
    *navlat = mrz.latitude_deg + lever_y * mtodeglat;
    *sensordepth = xmt.sensordepth - (lever_z - sonar_z);
    const struct mb_sensor_offset_struct &offset = platform->sensors[isensor].offsets[ioffset];
    status = mb_platform_math_attitude_target(verbose, xmt.roll, xmt.pitch, xmt.heading, offset.attitude_offset_roll,
                                              offset.attitude_offset_pitch, offset.attitude_offset_heading, roll, pitch,
                                              heading, error);
  }
  return status;
}

// #define DEBUG_MBPREPROCESS 1

constexpr char program_name[] = "mbpreprocess";
constexpr char help_message[] =
    "mbpreprocess handles preprocessing of swath sonar data as part of setting up an MB-System processing "
    "structure for a dataset.\n";
constexpr char usage_message[] =
    "mbpreprocess\n"
    "\t--verbose\n"
    "\t--help\n\n"
    "\t--input=datalist\n"
    "\t--format=format_id\n"
    "\t--output-directory=directory\n\n"
    "\t--platform-file=platform_file\n"
    "\t--platform-target-sensor=sensor_id\n\n"
    "\t--output-sensor-fnv\n"
    "\t--skip-existing\n\n"
    "\t--nav-file=file\n"
    "\t--nav-file-format=format_id\n"
    "\t--nav-async=record_kind\n"
    "\t--nav-sensor=sensor_id\n\n"
    "\t--sensordepth-file=file\n"
    "\t--sensordepth-file-format=format_id\n"
    "\t--sensordepth-async=record_kind\n"
    "\t--sensordepth-sensor=sensor_id\n\n"
    "\t--heading-file=file\n"
    "\t--heading-file-format=format_id\n"
    "\t--heading-async=record_kind\n"
    "\t--heading-sensor=sensor_id\n\n"
    "\t--altitude-file=file\n"
    "\t--altitude-file-format=format_id\n"
    "\t--altitude-async=record_kind\n"
    "\t--altitude-sensor=sensor_id\n"
    "\t--attitude-file=file\n"
    "\t--attitude-file-format=format_id\n"
    "\t--attitude-async=record_kind\n"
    "\t--attitude-sensor=sensor_id\n\n"
    "\t--attitude-zero-heave\n"
    "\t--attitude-delayed-heave\n\n"
    "\t--soundspeed-file=file\n"
    "\t--soundspeed-file-format=format_id\n"
    "\t--soundspeed-async=record_kind\n"
    "\t--soundspeed-sensor=sensor_id\n\n"
    "\t--time-latency-file=file\n"
    "\t--time-latency-file-format=format_id\n"
    "\t--time-latency-constant=value\n"
    "\t--time-latency-apply-nav\n"
    "\t--time-latency-apply-sensordepth\n"
    "\t--time-latency-apply-heading\n"
    "\t--time-latency-apply-attitude\n"
    "\t--time-latency-apply-altitude\n"
    "\t--time-latency-apply-all-ancilliary\n"
    "\t--time-latency-apply-survey\n"
    "\t--time-latency-apply-all\n\n"
    "\t--filter=value\n"
    "\t--filter-apply-nav\n"
    "\t--filter-apply-sensordepth\n"
    "\t--filter-apply-heading\n"
    "\t--filter-apply-attitude\n"
    "\t--filter-apply-altitude\n"
    "\t--filter-apply-all-ancilliary\n\n"
    "\t--recalculate-bathymetry\n"
    "\t--no-change-survey\n"
    "\t--multibeam-sidescan-source=recordid\n"
    "\t--sounding-amplitude-filter=value\n"
    "\t--sounding-altitude-filter=value\n"
    "\t--ignore-water-column\n"
    "\t--head1-offsets=x/y/z/heading/roll/pitch\n"
    "\t--head2-offsets=x/y/z/heading/roll/pitch\n"
    "\t--kluge-time-jumps=threshold\n"
    "\t--kluge-fix-7k-timestamps=targetoffset\n"
    "\t--kluge-ancilliary-time-jumps=threshold\n"
    "\t--kluge-mbaripressure-time-jumps=threshold\n"
    "\t--kluge-beam-tweak=factor\n"
    "\t--kluge-soundspeed-tweak=factor\n"
    "\t--kluge-zero-attitude-correction\n"
    "\t--kluge-zero-alongtrack-angles\n"
    "\t--kluge-fix-wissl-timestamps\n"
    "\t--kluge-auv-sentry-sensordepth\n"
    "\t--kluge-ignore-snippets\n"
    "\t--kluge-sensordepth-from-heave\n"
    "\t--kluge-early-MBARI-Mapping-AUV\n"
    "\t--kluge-flipsign-roll\n"
    "\t--kluge-flipsign-pitch\n"
    "\t--kluge-set-beamwidths=beamwidth-acrosstrack/beamwidth-alongtrack\n"
    "\t--kluge-set-beamwidth-acrosstrack=beamwidth-acrosstrack\n"
    "\t--kluge-set-beamwidth-alongtrack=beamwidth-alongtrack\n"
    "\t--kluge-ignore-duplicate-pings\n"
    "\t--kluge-xducer-depth-from-heave\n"
    "\t--kluge-xducer-depth-from-sensordepth\n"
    "\t--kluge-xducer-depth-from-heave-and-sensordepth\n"
    "\t--kluge-rangescale=factor\n"
    "\t--kluge-fix-wissl2-ranges\n";
/*--------------------------------------------------------------------*/

int main(int argc, char **argv) {
  int verbose = 0;
  int format = 0;
  int pings;
  int lonflip;
  double bounds[4];
  int btime_i[7];
  int etime_i[7];
  double speedmin;
  double timegap;
  int status = mb_defaults(verbose, &format, &pings, &lonflip, bounds, btime_i, etime_i, &speedmin, &timegap);

  int error = MB_ERROR_NO_ERROR;
  bool use_platform_file = false;
  int target_sensor = -1;
  mb_path nav_file = "";

  /* output fnv files for each sensor */
  bool output_sensor_fnv = false;
  bool skip_existing = false;  // output files
  
  double kluge_timejumps_threshold = 0.0;
  bool kluge_timejumps = false;
  bool kluge_fix7ktimestamps = true;
  double kluge_fix7ktimestamps_targetoffset = 0.0;
  double kluge_timejumps_anc_threshold = 0.0;
  bool kluge_timejumps_ancilliary = false;
  double kluge_timejumps_mba_threshold = 0.0;
  bool kluge_timejumps_mbaripressure = false;

  double kluge_beamtweak_factor = 1.0;
  bool kluge_beamtweak = false;
  double kluge_soundspeedtweak_factor = 1.0;
  bool kluge_soundspeedtweak = false;
  bool kluge_fix_wissl_timestamps = false;
  bool kluge_auv_sentry_sensordepth = false;
  bool kluge_ignore_snippets = false;
  bool kluge_sensordepth_from_heave = false;
  bool kluge_early_mbari_mapping_auv = false;
  bool kluge_flipsign_roll = false;
  bool kluge_flipsign_pitch = false;
  bool kluge_setbeamwidthacrosstrack = false;
  bool kluge_setbeamwidthalongtrack = false;
  bool kluge_ignore_duplicate_pings = false;
  bool kluge_xducer_depth_from_heave = false;
  bool kluge_xducer_depth_from_sensordepth = false;
  bool kluge_xducer_depth_from_heaveandsensordepth = false;
  bool kluge_rangescale = false;
  double kluge_rangescale_factor = 1.0;
  bool kluge_fix_wissl2_ranges = false;

  mb_path sensordepth_file;
  memset(sensordepth_file, 0, sizeof(mb_path));
  mb_path heading_file = "";
  memset(heading_file, 0, sizeof(mb_path));
  mb_path altitude_file = "";
  memset(altitude_file, 0, sizeof(mb_path));
  mb_path attitude_file = "";
  memset(attitude_file, 0, sizeof(mb_path));
  mb_path soundspeed_file = "";
  memset(soundspeed_file, 0, sizeof(mb_path));
  mb_path time_latency_file = "";
  memset(time_latency_file, 0, sizeof(mb_path));
  mb_path platform_file = "";
  memset(platform_file, 0, sizeof(mb_path));
  mb_path read_file = "datalist.mb-1";
  memset(read_file, 0, sizeof(mb_path));
  bool output_directory_set = false;
  mb_path output_directory = "";
  memset(output_directory, 0, sizeof(mb_path));
  bool output_datalist_set = false;
  char output_datalist[MB_PATH_MAXLINE+100] = "datalist.mb-1";
  struct mb_preprocess_struct preprocess_pars;
  memset(&preprocess_pars, 0, sizeof(struct mb_preprocess_struct));

  merge_t nav_mode = MBPREPROCESS_MERGE_OFF;
  int nav_file_format = 0;
  int nav_async = MB_DATA_DATA;
  int nav_sensor = -1;
  merge_t sensordepth_mode = MBPREPROCESS_MERGE_OFF;
  int sensordepth_file_format = 0;
  int sensordepth_async = MB_DATA_DATA;
  int sensordepth_sensor = -1;
  merge_t heading_mode = MBPREPROCESS_MERGE_OFF;
  int heading_file_format = 0;
  int heading_async = MB_DATA_DATA;
  int heading_sensor = -1;
  merge_t altitude_mode = MBPREPROCESS_MERGE_OFF;
  int altitude_file_format = 0;
  int altitude_async = MB_DATA_DATA;
  int altitude_sensor = -1;
  merge_t attitude_mode = MBPREPROCESS_MERGE_OFF;
  int attitude_file_format = 0;
  int attitude_async = MB_DATA_DATA;
  int attitude_sensor = -1;
  /* Kongsberg kmall (format 261) data can carry #SKM attitude/heading/navigation
      samples from two sensor systems (kinds MB_DATA_NAV1 and MB_DATA_NAV2), only
      one of which the sonar's own real-time processing actually uses - see
      mbsys_kmbes_active_attitude_system() (and, for the navigation,
      mbsys_kmbes_active_navigation_system()). When the user has not explicitly
      chosen a kind via --nav-async/--heading-async/--attitude-async (or a
      --nav-file/--heading-file/--attitude-file), these flags mark that
      nav_async/heading_async/attitude_async should each be resolved dynamically,
      once the file's own #IIP installation record has been read, to whichever
      of MB_DATA_NAV1/MB_DATA_NAV2 it marks active - falling back to
      MB_DATA_NAV1 if that is never determined. */
  bool nav_async_kmall_auto = false;
  bool heading_async_kmall_auto = false;
  bool attitude_async_kmall_auto = false;
  /* Reson 7k (format 89) data carry position, heading and attitude in different
      records depending on the installation (e.g. 1015/1016, or 1003, 1012 and
      1013 for a T50 without a navigation system feeding the sonar). When the user
      has not chosen a source, these flags mark that each is chosen from the
      records found, by the priorities in MBPREPROCESS_RESON7K3_*_SOURCES. */
  bool nav_async_reson7k3_auto = false;
  bool sensordepth_async_reson7k3_auto = false;
  bool heading_async_reson7k3_auto = false;
  bool attitude_async_reson7k3_auto = false;
  /* Kongsberg .all data (formats 56 to 59) can have the records of up to three motion sensors, in which the
      sonar notes if it used them - see mbsys_simrad2_active_attitude_system() and
      mbsys_simrad3_active_attitude_system(). When the user has not chosen a source, this flag marks that
      those of the sensor in use are taken. */
  bool attitude_async_simrad_auto = false;
  bool zero_heave = false;
  bool delayed_heave = false;
  merge_t soundspeed_mode = MBPREPROCESS_MERGE_OFF;
  int soundspeed_file_format = 0;
  int soundspeed_async = MB_DATA_DATA;
  int soundspeed_sensor = -1;
  int time_latency_mode = MB_SENSOR_TIME_LATENCY_NONE;
  int time_latency_format = 1;
  double time_latency_constant = 0.0;
  mb_u_char time_latency_apply = MBPREPROCESS_TIME_LATENCY_APPLY_NONE;
  double filter_length = 0.0;
  mb_u_char filter_apply = MBPREPROCESS_TIME_LATENCY_APPLY_NONE;

  {
    static struct option options[] = {{"verbose", no_argument, nullptr, 0},
                                      {"help", no_argument, nullptr, 0},
                                      {"input", required_argument, nullptr, 0},
                                      {"format", required_argument, nullptr, 0},
                                      {"output-directory", required_argument, nullptr, 0},
                                      {"platform-file", required_argument, nullptr, 0},
                                      {"platform-target-sensor", required_argument, nullptr, 0},
                                      {"output-sensor-fnv", no_argument, nullptr, 0},
                                      {"skip-existing", no_argument, nullptr, 0},
                                      {"nav-file", required_argument, nullptr, 0},
                                      {"nav-file-format", required_argument, nullptr, 0},
                                      {"nav-async", required_argument, nullptr, 0},
                                      {"nav-sensor", required_argument, nullptr, 0},
                                      {"sensordepth-file", required_argument, nullptr, 0},
                                      {"sensordepth-file-format", required_argument, nullptr, 0},
                                      {"sensordepth-async", required_argument, nullptr, 0},
                                      {"sensordepth-sensor", required_argument, nullptr, 0},
                                      {"heading-file", required_argument, nullptr, 0},
                                      {"heading-file-format", required_argument, nullptr, 0},
                                      {"heading-async", required_argument, nullptr, 0},
                                      {"heading-sensor", required_argument, nullptr, 0},
                                      {"altitude-file", required_argument, nullptr, 0},
                                      {"altitude-file-format", required_argument, nullptr, 0},
                                      {"altitude-async", required_argument, nullptr, 0},
                                      {"altitude-sensor", required_argument, nullptr, 0},
                                      {"attitude-file", required_argument, nullptr, 0},
                                      {"attitude-file-format", required_argument, nullptr, 0},
                                      {"attitude-async", required_argument, nullptr, 0},
                                      {"attitude-sensor", required_argument, nullptr, 0},
                                      {"attitude-zero-heave", no_argument, nullptr, 0},
                                      {"attitude-delayed-heave", no_argument, nullptr, 0},
                                      {"soundspeed-file", required_argument, nullptr, 0},
                                      {"soundspeed-file-format", required_argument, nullptr, 0},
                                      {"soundspeed-async", required_argument, nullptr, 0},
                                      {"soundspeed-sensor", required_argument, nullptr, 0},
                                      {"time-latency-file", required_argument, nullptr, 0},
                                      {"time-latency-file-format", required_argument, nullptr, 0},
                                      {"time-latency-constant", required_argument, nullptr, 0},
                                      {"time-latency-apply-nav", no_argument, nullptr, 0},
                                      {"time-latency-apply-sensordepth", no_argument, nullptr, 0},
                                      {"time-latency-apply-heading", no_argument, nullptr, 0},
                                      {"time-latency-apply-attitude", no_argument, nullptr, 0},
                                      {"time-latency-apply-all-ancilliary", no_argument, nullptr, 0},
                                      {"time-latency-apply-survey", no_argument, nullptr, 0},
                                      {"time-latency-apply-all", no_argument, nullptr, 0},
                                      {"time-latency-apply-altitude", no_argument, nullptr, 0},
                                      {"filter", required_argument, nullptr, 0},
                                      {"filter-apply-nav", no_argument, nullptr, 0},
                                      {"filter-apply-sensordepth", no_argument, nullptr, 0},
                                      {"filter-apply-heading", no_argument, nullptr, 0},
                                      {"filter-apply-attitude", no_argument, nullptr, 0},
                                      {"filter-apply-altitude", no_argument, nullptr, 0},
                                      {"filter-apply-all-ancilliary", no_argument, nullptr, 0},
                                      {"recalculate-bathymetry", no_argument, nullptr, 0},
                                      {"no-change-survey", no_argument, nullptr, 0},
                                      {"multibeam-sidescan-source", required_argument, nullptr, 0},
                                      {"sounding-amplitude-filter", required_argument, nullptr, 0},
                                      {"sounding-altitude-filter", required_argument, nullptr, 0},
                                      {"ignore-water-column", no_argument, nullptr, 0},
                                      {"head1-offsets", required_argument, nullptr, 0},
                                      {"head2-offsets", required_argument, nullptr, 0},
                                      {"kluge-time-jumps", required_argument, nullptr, 0},
                                      {"kluge-fix-7k-timestamps", required_argument, nullptr, 0},
                                      {"kluge-ancilliary-time-jumps", required_argument, nullptr, 0},
                                      {"kluge-mbaripressure-time-jumps", required_argument, nullptr, 0},
                                      {"kluge-beam-tweak", required_argument, nullptr, 0},
                                      {"kluge-soundspeed-tweak", required_argument, nullptr, 0},
                                      {"kluge-zero-attitude-correction", no_argument, nullptr, 0},
                                      {"kluge-zero-alongtrack-angles", no_argument, nullptr, 0},
                                      {"kluge-fix-wissl-timestamps", no_argument, nullptr, 0},
                                      {"kluge-auv-sentry-sensordepth", no_argument, nullptr, 0},
                                      {"kluge-ignore-snippets", no_argument, nullptr, 0},
                                      {"kluge-sensordepth-from-heave", no_argument, nullptr, 0},
                                      {"kluge-early-MBARI-Mapping-AUV", no_argument, nullptr, 0},
                                      {"kluge-flipsign-roll", no_argument, nullptr, 0},
                                      {"kluge-flipsign-pitch", no_argument, nullptr, 0},
                                      {"kluge-set-beamwidths", required_argument, nullptr, 0},
                                      {"kluge-set-beamwidth-acrosstrack", required_argument, nullptr, 0},
                                      {"kluge-set-beamwidth-alongtrack", required_argument, nullptr, 0},
                                      {"kluge-ignore-duplicate-pings", no_argument, nullptr, 0},
                                      {"kluge-xducer-depth-from-heave", no_argument, nullptr, 0},
                                      {"kluge-xducer-depth-from-sensordepth", no_argument, nullptr, 0},
                                      {"kluge-xducer-depth-from-heave-and-sensordepth", no_argument, nullptr, 0},
                                      {"kluge-rangescale", required_argument, nullptr, 0},
                                      {"kluge-fix-wissl2-ranges", no_argument, nullptr, 0},
                                      {nullptr, 0, nullptr, 0}};

    int option_index;
    bool errflg = false;
    int c;
    bool help = false;
    while ((c = getopt_long(argc, argv, "", options, &option_index)) != -1)
      switch (c) {
      /* long options all return c=0 */
      case 0:
        if (strcmp("verbose", options[option_index].name) == 0) {
          verbose++;
        }
        else if (strcmp("help", options[option_index].name) == 0) {
          help = true;
        }
        /*-------------------------------------------------------
         * Define input file and format (usually a datalist) */
        else if (strcmp("input", options[option_index].name) == 0) {
          snprintf(read_file, sizeof(read_file), "%s", optarg);
        }
        else if (strcmp("format", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &format);
        }
        else if (strcmp("output-directory", options[option_index].name) == 0) {
          snprintf(output_directory, sizeof(output_directory), "%s", optarg);
          if (strlen(output_directory) > 0)
            output_directory_set = true;
        }
        else if (strcmp("output-datalist", options[option_index].name) == 0) {
          snprintf(output_datalist, sizeof(output_datalist), "%s", optarg);
          if (strlen(output_datalist) > 0)
            output_datalist_set = true;
        }
        else if (strcmp("platform-file", options[option_index].name) == 0) {
          snprintf(platform_file, sizeof(platform_file), "%s", optarg);
          if (strlen(platform_file) > 0)
            use_platform_file = true;
        }
        else if (strcmp("platform-target-sensor", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &target_sensor);
        }
        else if (strcmp("output-sensor-fnv", options[option_index].name) == 0) {
          output_sensor_fnv = true;
        }
        else if (strcmp("skip-existing", options[option_index].name) == 0) {
          skip_existing = true;
        }
        /*-------------------------------------------------------
         * Define source of navigation - could be an external file
         * or an internal asynchronous record */
        else if (strcmp("nav-file", options[option_index].name) == 0) {
          snprintf(nav_file, sizeof(nav_file), "%s", optarg);
          nav_mode = MBPREPROCESS_MERGE_FILE;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("nav-file-format", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &nav_file_format);
        }
        else if (strcmp("nav-async", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%d", &nav_async);
          if (n == 1)
            nav_mode = MBPREPROCESS_MERGE_ASYNC;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("nav-sensor", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &nav_sensor);
          preprocess_pars.recalculate_bathymetry = true;
        }
        /*-------------------------------------------------------
         * Define source of sensordepth - could be an external file
         * or an internal asynchronous record */
        else if (strcmp("sensordepth-file", options[option_index].name) == 0) {
          snprintf(sensordepth_file, sizeof(sensordepth_file), "%s", optarg);
          sensordepth_mode = MBPREPROCESS_MERGE_FILE;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("sensordepth-file-format", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &sensordepth_file_format);
        }
        else if (strcmp("sensordepth-async", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%d", &sensordepth_async);
          if (n == 1)
            sensordepth_mode = MBPREPROCESS_MERGE_ASYNC;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("sensordepth-sensor", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &sensordepth_sensor);
          preprocess_pars.recalculate_bathymetry = true;
        }
        /*-------------------------------------------------------
         * Define source of heading - could be an external file
         * or an internal asynchronous record */
        else if (strcmp("heading-file", options[option_index].name) == 0) {
          snprintf(heading_file, sizeof(heading_file), "%s", optarg);
          heading_mode = MBPREPROCESS_MERGE_FILE;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("heading-file-format", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &heading_file_format);
        }
        else if (strcmp("heading-async", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%d", &heading_async);
          if (n == 1)
            heading_mode = MBPREPROCESS_MERGE_ASYNC;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("heading-sensor", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &heading_sensor);
          preprocess_pars.recalculate_bathymetry = true;
        }
        /*-------------------------------------------------------
         * Define source of altitude - could be an external file
         * or an internal asynchronous record */
        else if (strcmp("altitude-file", options[option_index].name) == 0) {
          snprintf(altitude_file, sizeof(altitude_file), "%s", optarg);
          altitude_mode = MBPREPROCESS_MERGE_FILE;
        }
        else if (strcmp("altitude-file-format", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &altitude_file_format);
        }
        else if (strcmp("altitude-async", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%d", &altitude_async);
          if (n == 1)
            altitude_mode = MBPREPROCESS_MERGE_ASYNC;
        }
        else if (strcmp("altitude-sensor", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &altitude_sensor);
        }
        /*-------------------------------------------------------
         * Define source of attitude - could be an external file
         * or an internal asynchronous record */
        else if (strcmp("attitude-file", options[option_index].name) == 0) {
          snprintf(attitude_file, sizeof(attitude_file), "%s", optarg);
          attitude_mode = MBPREPROCESS_MERGE_FILE;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("attitude-file-format", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &attitude_file_format);
        }
        else if (strcmp("attitude-async", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%d", &attitude_async);
          if (n == 1)
            attitude_mode = MBPREPROCESS_MERGE_ASYNC;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("attitude-sensor", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &attitude_sensor);
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("attitude-zero-heave", options[option_index].name) == 0) {
          zero_heave = true;
        }
        else if (strcmp("attitude-delayed-heave", options[option_index].name) == 0) {
          delayed_heave = true;
        }
        /*-------------------------------------------------------
         * Define source of soundspeed - could be an external file
         * or an internal asynchronous record */
        else if (strcmp("soundspeed-file", options[option_index].name) == 0) {
          snprintf(soundspeed_file, sizeof(soundspeed_file), "%s", optarg);
          soundspeed_mode = MBPREPROCESS_MERGE_FILE;
          preprocess_pars.modify_soundspeed = true;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("soundspeed-file-format", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &soundspeed_file_format);
        }
        else if (strcmp("soundspeed-async", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%d", &soundspeed_async);
          if (n == 1)
            soundspeed_mode = MBPREPROCESS_MERGE_ASYNC;
          preprocess_pars.modify_soundspeed = true;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("soundspeed-sensor", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &soundspeed_sensor);
          preprocess_pars.modify_soundspeed = true;
          preprocess_pars.recalculate_bathymetry = true;
        }
        /*-------------------------------------------------------
         * Define source of time_latency - could be an external file
         * or single value. Also define which data the time_latency model
         * will be applied to - nav, sensordepth, heading, attitude,
         * or all. */
        else if (strcmp("time-latency-file", options[option_index].name) == 0) {
          snprintf(time_latency_file, sizeof(time_latency_file), "%s", optarg);
          time_latency_mode = MB_SENSOR_TIME_LATENCY_MODEL;
        }
        else if (strcmp("time-latency-file-format", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%d", &time_latency_format);
        }
        else if (strcmp("time-latency-constant", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%lf", &time_latency_constant);
          if (n == 1)
            time_latency_mode = MB_SENSOR_TIME_LATENCY_STATIC;
        }
        else if (strcmp("time-latency-apply-nav", options[option_index].name) == 0) {
          time_latency_apply = time_latency_apply | MBPREPROCESS_TIME_LATENCY_APPLY_NAV;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("time-latency-apply-sensordepth", options[option_index].name) == 0) {
          time_latency_apply = time_latency_apply | MBPREPROCESS_TIME_LATENCY_APPLY_SENSORDEPTH;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("time-latency-apply-heading", options[option_index].name) == 0) {
          time_latency_apply = time_latency_apply | MBPREPROCESS_TIME_LATENCY_APPLY_HEADING;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("time-latency-apply-attitude", options[option_index].name) == 0) {
          time_latency_apply = time_latency_apply | MBPREPROCESS_TIME_LATENCY_APPLY_ATTITUDE;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("time-latency-apply-altitude", options[option_index].name) == 0) {
          time_latency_apply = time_latency_apply | MBPREPROCESS_TIME_LATENCY_APPLY_ALTITUDE;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("time-latency-apply-all-ancilliary", options[option_index].name) == 0) {
          time_latency_apply = time_latency_apply | MBPREPROCESS_TIME_LATENCY_APPLY_ALL_ANCILLIARY;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("time-latency-apply-survey", options[option_index].name) == 0) {
          time_latency_apply = time_latency_apply | MBPREPROCESS_TIME_LATENCY_APPLY_SURVEY;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("time-latency-apply-all", options[option_index].name) == 0) {
          time_latency_apply = MBPREPROCESS_TIME_LATENCY_APPLY_ALL;
          preprocess_pars.recalculate_bathymetry = true;
        }
        /*-------------------------------------------------------
         * Define time domain filtering of ancillary data such as
         * nav, sensordepth, heading, attitude, and altitude */
        else if (strcmp("filter", options[option_index].name) == 0) {
          /* n = */ sscanf(optarg, "%lf", &filter_length);
        }
        else if (strcmp("filter-apply-nav", options[option_index].name) == 0) {
          filter_apply = filter_apply | MBPREPROCESS_TIME_LATENCY_APPLY_NAV;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("filter-apply-sensordepth", options[option_index].name) == 0) {
          filter_apply = filter_apply | MBPREPROCESS_TIME_LATENCY_APPLY_SENSORDEPTH;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("filter-apply-heading", options[option_index].name) == 0) {
          filter_apply = filter_apply | MBPREPROCESS_TIME_LATENCY_APPLY_HEADING;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("filter-apply-attitude", options[option_index].name) == 0) {
          filter_apply = filter_apply | MBPREPROCESS_TIME_LATENCY_APPLY_ATTITUDE;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("filter-apply-altitude", options[option_index].name) == 0) {
          filter_apply = filter_apply | MBPREPROCESS_TIME_LATENCY_APPLY_ALTITUDE;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("filter-apply-all-ancilliary", options[option_index].name) == 0) {
          filter_apply = MBPREPROCESS_TIME_LATENCY_APPLY_ALL_ANCILLIARY;
          preprocess_pars.recalculate_bathymetry = true;
        }
        /*-------------------------------------------------------
         * Miscellaneous commands */
        else if (strcmp("recalculate-bathymetry", options[option_index].name) == 0) {
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("no-change-survey", options[option_index].name) == 0) {
          preprocess_pars.no_change_survey = true;
        }
        else if (strcmp("multibeam-sidescan-source", options[option_index].name) == 0) {
          if (optarg[0] == 'S' || optarg[0] == 's')
            preprocess_pars.multibeam_sidescan_source = MB_PR_SSSOURCE_SNIPPET;
          else if (optarg[0] == 'C' || optarg[0] == 'c')
            preprocess_pars.multibeam_sidescan_source = MB_PR_SSSOURCE_CALIBRATEDSNIPPET;
          else if (optarg[0] == 'B' || optarg[0] == 'b')
            preprocess_pars.multibeam_sidescan_source = MB_PR_SSSOURCE_WIDEBEAMBACKSCATTER;
          else if (optarg[0] == 'W' || optarg[0] == 'w')
            preprocess_pars.multibeam_sidescan_source = MB_PR_SSSOURCE_CALIBRATEDWIDEBEAMBACKSCATTER;
        }
        else if (strcmp("sounding-amplitude-filter", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%lf", &preprocess_pars.sounding_amplitude_threshold);
          if (n == 1)
            preprocess_pars.sounding_amplitude_filter = true;
        }
        else if (strcmp("sounding-altitude-filter", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%lf", &preprocess_pars.sounding_target_altitude);
          if (n == 1)
            preprocess_pars.sounding_altitude_filter = true;
        }
        else if (strcmp("ignore-water-column", options[option_index].name) == 0) {
          preprocess_pars.ignore_water_column = true;
        }
        else if (strcmp("head1-offsets", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%lf/%lf/%lf/%lf/%lf/%lf",
                      &preprocess_pars.head1_offsets_x,
                      &preprocess_pars.head1_offsets_y,
                      &preprocess_pars.head1_offsets_z,
                      &preprocess_pars.head1_offsets_heading,
                      &preprocess_pars.head1_offsets_roll,
                      &preprocess_pars.head1_offsets_pitch);
          if (n == 6) {
            preprocess_pars.head1_offsets = true;
          }
        }
        else if (strcmp("head2-offsets", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%lf/%lf/%lf/%lf/%lf/%lf",
                      &preprocess_pars.head2_offsets_x,
                      &preprocess_pars.head2_offsets_y,
                      &preprocess_pars.head2_offsets_z,
                      &preprocess_pars.head2_offsets_heading,
                      &preprocess_pars.head2_offsets_roll,
                      &preprocess_pars.head2_offsets_pitch);
          if (n == 6) {
            preprocess_pars.head2_offsets = true;
          }
        }
        /*-------------------------------------------------------
         * Various fixes for specific data problems */
        else if (strcmp("kluge-time-jumps", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%lf", &kluge_timejumps_threshold);
          if (n == 1)
            kluge_timejumps = true;
        }
        else if (strcmp("kluge-fix-7k-timestamps", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%lf", &kluge_fix7ktimestamps_targetoffset);
          if (n == 1)
            kluge_fix7ktimestamps = true;
            preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_FIX7KTIMESTAMPS;
            double *dptr = (double *)&preprocess_pars.kluge_pars[preprocess_pars.n_kluge * MB_PR_KLUGE_PAR_SIZE];
            *dptr = kluge_fix7ktimestamps_targetoffset;
            preprocess_pars.n_kluge++;
        }
        else if (strcmp("kluge-ancilliary-time-jumps", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%lf", &kluge_timejumps_anc_threshold);
          if (n == 1)
            kluge_timejumps_ancilliary = true;
        }
        else if (strcmp("kluge-mbaripressure-time-jumps", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%lf", &kluge_timejumps_mba_threshold);
          if (n == 1)
            kluge_timejumps_mbaripressure = true;
        }
        else if (strcmp("kluge-beam-tweak", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%lf", &kluge_beamtweak_factor);
          if (n == 1) {
            kluge_beamtweak = true;
            preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_BEAMTWEAK;
            double *dptr = (double *)&preprocess_pars.kluge_pars[preprocess_pars.n_kluge * MB_PR_KLUGE_PAR_SIZE];
            *dptr = kluge_beamtweak_factor;
            preprocess_pars.n_kluge++;
            preprocess_pars.recalculate_bathymetry = true;
          }
        }
        else if (strcmp("kluge-soundspeed-tweak", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%lf", &kluge_soundspeedtweak_factor);
          if (n == 1) {
            kluge_soundspeedtweak = true;
            preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_SOUNDSPEEDTWEAK;
            double *dptr = (double *)&preprocess_pars.kluge_pars[preprocess_pars.n_kluge * MB_PR_KLUGE_PAR_SIZE];
            *dptr = kluge_soundspeedtweak_factor;
            preprocess_pars.n_kluge++;
            preprocess_pars.recalculate_bathymetry = true;
          }
        }
        else if (strcmp("kluge-zero-attitude-correction", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_ZEROATTITUDECORRECTION;
          preprocess_pars.n_kluge++;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("kluge-zero-alongtrack-angles", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_ZEROALONGTRACKANGLES;
          preprocess_pars.n_kluge++;
          preprocess_pars.recalculate_bathymetry = true;
        }
        else if (strcmp("kluge-fix-wissl-timestamps", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_FIXWISSLTIMESTAMPS;
          preprocess_pars.n_kluge++;
          preprocess_pars.recalculate_bathymetry = true;
          kluge_fix_wissl_timestamps = true;
        }
        else if (strcmp("kluge-auv-sentry-sensordepth", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_AUVSENTRYSENSORDEPTH;
          preprocess_pars.n_kluge++;
          kluge_auv_sentry_sensordepth = true;
        }
        else if (strcmp("kluge-ignore-snippets", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_IGNORESNIPPETS;
          preprocess_pars.n_kluge++;
          kluge_ignore_snippets = true;
        }
        else if (strcmp("kluge-sensordepth-from-heave", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_SENSORDEPTHFROMHEAVE;
          preprocess_pars.n_kluge++;
          kluge_sensordepth_from_heave = true;
        }
        else if (strcmp("kluge-early-MBARI-Mapping-AUV", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_EARLYMBARIMAPPINGAUV;
          preprocess_pars.n_kluge++;
          kluge_early_mbari_mapping_auv = true;
        }
        else if (strcmp("kluge-flipsign-roll", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_FLIPSIGNROLL;
          preprocess_pars.n_kluge++;
          kluge_flipsign_roll = true;
        }
        else if (strcmp("kluge-flipsign-pitch", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_FLIPSIGNPITCH;
          preprocess_pars.n_kluge++;
          kluge_flipsign_pitch = true;
        }
        else if (strcmp("kluge-set-beamwidths", options[option_index].name) == 0) {
        	double kluge_beamwidth_acrosstrack, kluge_beamwidth_alongtrack;
          const int n = sscanf(optarg, "%lf/%lf", &kluge_beamwidth_acrosstrack, &kluge_beamwidth_alongtrack);
          if (n == 2) {
            preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_SETBEAMWIDTHACROSSTRACK;
            double *dptr = (double *)&preprocess_pars.kluge_pars[preprocess_pars.n_kluge * MB_PR_KLUGE_PAR_SIZE];
            *dptr = kluge_beamwidth_acrosstrack;
            preprocess_pars.n_kluge++;
            kluge_setbeamwidthacrosstrack = true;
            preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_SETBEAMWIDTHALONGTRACK;
            dptr = (double *)&preprocess_pars.kluge_pars[preprocess_pars.n_kluge * MB_PR_KLUGE_PAR_SIZE];
            *dptr = kluge_beamwidth_alongtrack;
            preprocess_pars.n_kluge++;
            kluge_setbeamwidthalongtrack = true;
          }
        }
        else if (strcmp("kluge-set-beamwidth-acrosstrack", options[option_index].name) == 0) {
        	double kluge_beamwidth_acrosstrack;
          const int n = sscanf(optarg, "%lf", &kluge_beamwidth_acrosstrack);
          if (n == 1) {
            preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_SETBEAMWIDTHACROSSTRACK;
            double *dptr = (double *)&preprocess_pars.kluge_pars[preprocess_pars.n_kluge * MB_PR_KLUGE_PAR_SIZE];
            *dptr = kluge_beamwidth_acrosstrack;
            preprocess_pars.n_kluge++;
            kluge_setbeamwidthacrosstrack = true;
          }
        }
        else if (strcmp("kluge-set-beamwidth-alongtrack", options[option_index].name) == 0) {
        	double kluge_beamwidth_alongtrack;
          const int n = sscanf(optarg, "%lf", &kluge_beamwidth_alongtrack);
          if (n == 1) {
            preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_SETBEAMWIDTHALONGTRACK;
            double *dptr = (double *)&preprocess_pars.kluge_pars[preprocess_pars.n_kluge * MB_PR_KLUGE_PAR_SIZE];
            *dptr = kluge_beamwidth_alongtrack;
            preprocess_pars.n_kluge++;
            kluge_setbeamwidthalongtrack = true;
          }
        }
        else if (strcmp("kluge-ignore-duplicate-pings", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_IGNOREDUPLICATEPINGS;
          preprocess_pars.n_kluge++;
        	kluge_ignore_duplicate_pings = true;
        }
        else if (strcmp("kluge-xducer-depth-from-heave", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_XDUCER_DEPTH_FROM_HEAVE;
          preprocess_pars.n_kluge++;
        	kluge_xducer_depth_from_heave = true;
        }
        else if (strcmp("kluge-xducer-depth-from-sensordepth", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_XDUCER_DEPTH_FROM_SENSORDEPTH;
          preprocess_pars.n_kluge++;
        	kluge_xducer_depth_from_sensordepth = true;
        }
        else if (strcmp("kluge-xducer-depth-from-heave-and-sensordepth", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_XDUCER_DEPTH_FROM_HEAVEANDSENSORDEPTH;
          preprocess_pars.n_kluge++;
        	kluge_xducer_depth_from_heaveandsensordepth = true;
        }
        else if (strcmp("kluge-rangescale", options[option_index].name) == 0) {
          const int n = sscanf(optarg, "%lf", &	kluge_rangescale_factor);
          if (n == 1) {
            preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_RANGESCALE;
            double *dptr = (double *)&preprocess_pars.kluge_pars[preprocess_pars.n_kluge * MB_PR_KLUGE_PAR_SIZE];
            *dptr = kluge_rangescale_factor;
            preprocess_pars.n_kluge++;
            kluge_rangescale = true;
          }
        }
        else if (strcmp("kluge-fix-wissl2-ranges", options[option_index].name) == 0) {
          preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_FIXWISSL2RANGES;
          preprocess_pars.n_kluge++;
          kluge_fix_wissl2_ranges = true;
        }

        break;
      case '?':
        errflg = true;
      }

    if (errflg) {
      fprintf(stderr, "usage: %s\n", usage_message);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_BAD_USAGE);
    }

    if (verbose == 1 || help) {
      fprintf(stderr, "\nProgram %s\n", program_name);
      fprintf(stderr, "MB-system Version %s\n", MB_VERSION);
    }

    if (help) {
      fprintf(stderr, "\n%s\n", help_message);
      fprintf(stderr, "\nusage: %s\n", usage_message);
      exit(error);
    }
  }

  /* a sensor depth file gives the transducer depth of Kongsberg .all data (formats 56 to 59), unless
      an option gives another source */
  if (sensordepth_mode == MBPREPROCESS_MERGE_FILE && !kluge_sensordepth_from_heave && !kluge_xducer_depth_from_heave
      && !kluge_xducer_depth_from_sensordepth && !kluge_xducer_depth_from_heaveandsensordepth
      && preprocess_pars.n_kluge < MB_PR_KLUGE_NUM_MAX) {
    preprocess_pars.kluge_id[preprocess_pars.n_kluge] = MB_PR_KLUGE_XDUCER_DEPTH_FROM_SENSORDEPTH;
    preprocess_pars.n_kluge++;
  }

  /* if no affected data have been specified apply time_latency to all */
  if (time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE && time_latency_apply == MBPREPROCESS_TIME_LATENCY_APPLY_NONE)
    time_latency_apply = MBPREPROCESS_TIME_LATENCY_APPLY_ALL_ANCILLIARY;

  /* if no affected data have been specified apply filtering to all ancillary data */
  if (filter_length > 0.0 && filter_apply == MBPREPROCESS_TIME_LATENCY_APPLY_NONE)
    filter_apply = MBPREPROCESS_TIME_LATENCY_APPLY_ALL_ANCILLIARY;

  /* without a length a filter would only give values that are not numbers */
  if (!(filter_length > 0.0) && filter_apply != MBPREPROCESS_TIME_LATENCY_APPLY_NONE) {
    fprintf(stderr, "\nWarning: no data are filtered: --filter does not give the length of the filter in seconds\n");
    filter_apply = MBPREPROCESS_TIME_LATENCY_APPLY_NONE;
  }

  /* get read format if required */
  {
    mb_path fileroot;
    int testformat = 0;
    int formaterror = MB_ERROR_NO_ERROR;
    mb_get_format(verbose, read_file, fileroot, &testformat, &formaterror);
    if (format == 0)
      format = testformat;

    /* be sure that output datalist name does not conflict with input datalist name */
    if (format < 0 && strcmp(read_file, output_datalist) == 0) {
      snprintf(output_datalist, sizeof(output_datalist), "%sr.mb-1", fileroot);
    }
  }

  /* determine whether to read one file or a list of files */
  const bool read_datalist = format < 0;

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  Program <%s>\n", program_name);
    fprintf(stderr, "dbg2  MB-system Version %s\n", MB_VERSION);
    fprintf(stderr, "dbg2  Default MB-System Parameters:\n");
    fprintf(stderr, "dbg2       verbose:                      %d\n", verbose);
    fprintf(stderr, "dbg2       format:                       %d\n", format);
    fprintf(stderr, "dbg2       pings:                        %d\n", pings);
    fprintf(stderr, "dbg2       lonflip:                      %d\n", lonflip);
    fprintf(stderr, "dbg2       bounds[0]:                    %f\n", bounds[0]);
    fprintf(stderr, "dbg2       bounds[1]:                    %f\n", bounds[1]);
    fprintf(stderr, "dbg2       bounds[2]:                    %f\n", bounds[2]);
    fprintf(stderr, "dbg2       bounds[3]:                    %f\n", bounds[3]);
    fprintf(stderr, "dbg2       btime_i[0]:                   %d\n", btime_i[0]);
    fprintf(stderr, "dbg2       btime_i[1]:                   %d\n", btime_i[1]);
    fprintf(stderr, "dbg2       btime_i[2]:                   %d\n", btime_i[2]);
    fprintf(stderr, "dbg2       btime_i[3]:                   %d\n", btime_i[3]);
    fprintf(stderr, "dbg2       btime_i[4]:                   %d\n", btime_i[4]);
    fprintf(stderr, "dbg2       btime_i[5]:                   %d\n", btime_i[5]);
    fprintf(stderr, "dbg2       btime_i[6]:                   %d\n", btime_i[6]);
    fprintf(stderr, "dbg2       etime_i[0]:                   %d\n", etime_i[0]);
    fprintf(stderr, "dbg2       etime_i[1]:                   %d\n", etime_i[1]);
    fprintf(stderr, "dbg2       etime_i[2]:                   %d\n", etime_i[2]);
    fprintf(stderr, "dbg2       etime_i[3]:                   %d\n", etime_i[3]);
    fprintf(stderr, "dbg2       etime_i[4]:                   %d\n", etime_i[4]);
    fprintf(stderr, "dbg2       etime_i[5]:                   %d\n", etime_i[5]);
    fprintf(stderr, "dbg2       etime_i[6]:                   %d\n", etime_i[6]);
    fprintf(stderr, "dbg2       speedmin:                     %f\n", speedmin);
    fprintf(stderr, "dbg2       timegap:                      %f\n", timegap);
    fprintf(stderr, "dbg2  Input survey data to be preprocessed:\n");
    fprintf(stderr, "dbg2       read_file:                    %s\n", read_file);
    fprintf(stderr, "dbg2       format:                       %d\n", format);
    fprintf(stderr, "dbg2  Output directory:\n");
    if (output_directory_set)
      fprintf(stderr, "dbg2       output_directory:             %s\n", output_directory);
    else
      fprintf(stderr, "dbg2       output_directory:             not specified, use working directory\n");
    if (output_datalist_set)
      fprintf(stderr, "dbg2       output_datalist:             %s\n", output_datalist);
    else
      fprintf(stderr, "dbg2       output_datalist:             not specified, use default: %s\n", output_datalist);
    fprintf(stderr, "dbg2  Source of platform model:\n");
    if (use_platform_file)
      fprintf(stderr, "dbg2       platform_file:                %s\n", platform_file);
    else
      fprintf(stderr, "dbg2       platform_file:              not specified\n");
    fprintf(stderr, "dbg2       target_sensor:                %d\n", target_sensor);
    fprintf(stderr, "dbg2  Source of navigation data:\n");
    fprintf(stderr, "dbg2       nav_mode:                     %d\n", nav_mode);
    fprintf(stderr, "dbg2       nav_file:                     %s\n", nav_file);
    fprintf(stderr, "dbg2       nav_file_format:              %d\n", nav_file_format);
    fprintf(stderr, "dbg2       nav_async:                    %d\n", nav_async);
    fprintf(stderr, "dbg2       nav_sensor:                   %d\n", nav_sensor);
    fprintf(stderr, "dbg2  Source of sensor depth data:\n");
    fprintf(stderr, "dbg2       sensordepth_mode:             %d\n", sensordepth_mode);
    fprintf(stderr, "dbg2       sensordepth_file:             %s\n", sensordepth_file);
    fprintf(stderr, "dbg2       sensordepth_file_format:      %d\n", sensordepth_file_format);
    fprintf(stderr, "dbg2       sensordepth_async:            %d\n", sensordepth_async);
    fprintf(stderr, "dbg2       sensordepth_sensor:           %d\n", sensordepth_sensor);
    fprintf(stderr, "dbg2  Source of heading data:\n");
    fprintf(stderr, "dbg2       heading_mode:                 %d\n", heading_mode);
    fprintf(stderr, "dbg2       heading_file:                 %s\n", heading_file);
    fprintf(stderr, "dbg2       heading_file_format:          %d\n", heading_file_format);
    fprintf(stderr, "dbg2       heading_async:                %d\n", heading_async);
    fprintf(stderr, "dbg2       heading_sensor:               %d\n", heading_sensor);
    fprintf(stderr, "dbg2  Source of altitude data:\n");
    fprintf(stderr, "dbg2       altitude_mode:                %d\n", altitude_mode);
    fprintf(stderr, "dbg2       altitude_file:                %s\n", altitude_file);
    fprintf(stderr, "dbg2       altitude_file_format:         %d\n", altitude_file_format);
    fprintf(stderr, "dbg2       altitude_async:               %d\n", altitude_async);
    fprintf(stderr, "dbg2       altitude_sensor:              %d\n", altitude_sensor);
    fprintf(stderr, "dbg2  Source of attitude data:\n");
    fprintf(stderr, "dbg2       attitude_mode:                %d\n", attitude_mode);
    fprintf(stderr, "dbg2       attitude_file:                %s\n", attitude_file);
    fprintf(stderr, "dbg2       attitude_file_format:         %d\n", attitude_file_format);
    fprintf(stderr, "dbg2       attitude_async:               %d\n", attitude_async);
    fprintf(stderr, "dbg2       attitude_sensor:              %d\n", attitude_sensor);
    fprintf(stderr, "dbg2       attitude_zero_heave:          %d\n", zero_heave);
    fprintf(stderr, "dbg2       attitude_delayed_heave:       %d\n", delayed_heave);
    fprintf(stderr, "dbg2  Source of soundspeed data:\n");
    fprintf(stderr, "dbg2       soundspeed_mode:              %d\n", soundspeed_mode);
    fprintf(stderr, "dbg2       soundspeed_file:              %s\n", soundspeed_file);
    fprintf(stderr, "dbg2       soundspeed_file_format:       %d\n", soundspeed_file_format);
    fprintf(stderr, "dbg2       soundspeed_async:             %d\n", soundspeed_async);
    fprintf(stderr, "dbg2       soundspeed_sensor:            %d\n", soundspeed_sensor);
    fprintf(stderr, "dbg2  Time latency correction:\n");
    fprintf(stderr, "dbg2       time_latency_mode:            %d\n", time_latency_mode);
    fprintf(stderr, "dbg2       time_latency_constant:        %f\n", time_latency_constant);
    fprintf(stderr, "dbg2       time_latency_file:            %s\n", time_latency_file);
    fprintf(stderr, "dbg2       time_latency_format:          %d\n", time_latency_format);
    fprintf(stderr, "dbg2       time_latency_apply:           %x\n", time_latency_apply);
    fprintf(stderr, "dbg2  Time domain filtering:\n");
    fprintf(stderr, "dbg2       filter_length:                %f\n", filter_length);
    fprintf(stderr, "dbg2       filter_apply:                 %x\n", filter_apply);
    fprintf(stderr, "dbg2  Miscellaneous controls:\n");
    fprintf(stderr, "dbg2       no_change_survey:             %d\n", preprocess_pars.no_change_survey);
    fprintf(stderr, "dbg2       multibeam_sidescan_source:    %d\n", preprocess_pars.multibeam_sidescan_source);
    fprintf(stderr, "dbg2       recalculate_bathymetry:       %d\n", preprocess_pars.recalculate_bathymetry);
    fprintf(stderr, "dbg2       sounding_amplitude_filter:    %d\n", preprocess_pars.sounding_amplitude_filter);
    fprintf(stderr, "dbg2       sounding_amplitude_threshold: %f\n", preprocess_pars.sounding_amplitude_threshold);
    fprintf(stderr, "dbg2       sounding_altitude_filter:     %d\n", preprocess_pars.sounding_altitude_filter);
    fprintf(stderr, "dbg2       sounding_target_altitude:     %f\n", preprocess_pars.sounding_target_altitude);
    fprintf(stderr, "dbg2       ignore_water_column:          %d\n", preprocess_pars.ignore_water_column);
    fprintf(stderr, "dbg2       head1_offsets:                %d\n", preprocess_pars.head1_offsets);
    fprintf(stderr, "dbg2       head1_offsets_x:              %f\n", preprocess_pars.head1_offsets_x);
    fprintf(stderr, "dbg2       head1_offsets_y:              %f\n", preprocess_pars.head1_offsets_y);
    fprintf(stderr, "dbg2       head1_offsets_z:              %f\n", preprocess_pars.head1_offsets_z);
    fprintf(stderr, "dbg2       head1_offsets_heading:        %f\n", preprocess_pars.head1_offsets_heading);
    fprintf(stderr, "dbg2       head1_offsets_roll:           %f\n", preprocess_pars.head1_offsets_roll);
    fprintf(stderr, "dbg2       head1_offsets_pitch:          %f\n", preprocess_pars.head1_offsets_pitch);
    fprintf(stderr, "dbg2       head2_offsets:                %d\n", preprocess_pars.head2_offsets);
    fprintf(stderr, "dbg2       head2_offsets_x:              %f\n", preprocess_pars.head2_offsets_x);
    fprintf(stderr, "dbg2       head2_offsets_y:              %f\n", preprocess_pars.head2_offsets_y);
    fprintf(stderr, "dbg2       head2_offsets_z:              %f\n", preprocess_pars.head2_offsets_z);
    fprintf(stderr, "dbg2       head2_offsets_heading:        %f\n", preprocess_pars.head2_offsets_heading);
    fprintf(stderr, "dbg2       head2_offsets_roll:           %f\n", preprocess_pars.head2_offsets_roll);
    fprintf(stderr, "dbg2       head2_offsets_pitch:          %f\n", preprocess_pars.head2_offsets_pitch);
    fprintf(stderr, "dbg2  Various data fixes (kluges):\n");
    fprintf(stderr, "dbg2       kluge_timejumps:                     %d\n", kluge_timejumps);
    fprintf(stderr, "dbg2       kluge_timejumps_threshold:           %f\n", kluge_timejumps_threshold);
    fprintf(stderr, "dbg2       kluge_timejumps_ancilliary:          %d\n", kluge_timejumps_ancilliary);
    fprintf(stderr, "dbg2       kluge_fix7ktimestamps:               %d\n", kluge_fix7ktimestamps);
    fprintf(stderr, "dbg2       kluge_fix7ktimestamps_targetoffset:  %f\n", kluge_fix7ktimestamps_targetoffset);
    fprintf(stderr, "dbg2       kluge_timejumps_anc_threshold:       %f\n", kluge_timejumps_anc_threshold);
    fprintf(stderr, "dbg2       kluge_timejumps_mbaripressure:       %d\n", kluge_timejumps_mbaripressure);
    fprintf(stderr, "dbg2       kluge_timejumps_mba_threshold:       %f\n", kluge_timejumps_mba_threshold);
    fprintf(stderr, "dbg2       kluge_beamtweak:                     %d\n", kluge_beamtweak);
    fprintf(stderr, "dbg2       kluge_beamtweak_factor:              %f\n", kluge_beamtweak_factor);
    fprintf(stderr, "dbg2       kluge_soundspeedtweak:               %d\n", kluge_soundspeedtweak);
    fprintf(stderr, "dbg2       kluge_soundspeedtweak_factor:        %f\n", kluge_soundspeedtweak_factor);
    fprintf(stderr, "dbg2       kluge_fix_wissl_timestamps:          %d\n", kluge_fix_wissl_timestamps);
    fprintf(stderr, "dbg2       kluge_auv_sentry_sensordepth:        %d\n", kluge_auv_sentry_sensordepth);
    fprintf(stderr, "dbg2       kluge_ignore_snippets:               %d\n", kluge_ignore_snippets);
    fprintf(stderr, "dbg2       kluge_sensordepth_from_heave         %d\n", kluge_sensordepth_from_heave);
    fprintf(stderr, "dbg2       kluge_early_mbari_mapping_auv        %d\n", kluge_early_mbari_mapping_auv);
    fprintf(stderr, "dbg2       kluge_flipsign_roll                  %d\n", kluge_flipsign_roll);
    fprintf(stderr, "dbg2       kluge_flipsign_pitch                 %d\n", kluge_flipsign_pitch);
    fprintf(stderr, "dbg2       kluge_setbeamwidthacrosstrack        %d\n", kluge_setbeamwidthacrosstrack);
    fprintf(stderr, "dbg2       kluge_setbeamwidthalongtrack         %d\n", kluge_setbeamwidthalongtrack);
    fprintf(stderr, "dbg2       kluge_ignore_duplicate_pings         %d\n", kluge_ignore_duplicate_pings);
    fprintf(stderr, "dbg2       kluge_xducer_depth_from_heave        %d\n", kluge_xducer_depth_from_heave);
    fprintf(stderr, "dbg2       kluge_xducer_depth_from_sensordepth  %d\n", kluge_xducer_depth_from_sensordepth);
    fprintf(stderr, "dbg2       kluge_xducer_depth_from_heaveandsensordepth  %d\n", kluge_xducer_depth_from_heaveandsensordepth);
    fprintf(stderr, "dbg2       kluge_rangescale                     %d\n", kluge_rangescale);
    fprintf(stderr, "dbg2       kluge_rangescale_factor              %f\n", kluge_rangescale_factor);
    fprintf(stderr, "dbg2       kluge_fix_wissl2_ranges              %d\n", kluge_fix_wissl2_ranges);
    fprintf(stderr, "dbg2  Additional output:\n");
    fprintf(stderr, "dbg2       output_sensor_fnv:            %d\n", output_sensor_fnv);
    fprintf(stderr, "dbg2  Skip existing output files:\n");
    fprintf(stderr, "dbg2       skip_existing:                %d\n", skip_existing);
  }

  else if (verbose > 0) {
    fprintf(stderr, "\nProgram <  %s>\n", program_name);
    fprintf(stderr, "MB-system Version   %s\n", MB_VERSION);
    fprintf(stderr, "Input survey data to be preprocessed:\n");
    fprintf(stderr, "     read_file:                    %s\n", read_file);
    fprintf(stderr, "     format:                       %d\n", format);
    fprintf(stderr, "Output directory:\n");
    if (output_directory_set)
      fprintf(stderr, "     output_directory:             %s\n", output_directory);
    else
      fprintf(stderr, "     output_directory:             not specified, use working directory\n");
    if (output_datalist_set)
      fprintf(stderr, "     output_datalist:             %s\n", output_datalist);
    else
      fprintf(stderr, "     output_datalist:             not specified, use default: %s\n", output_datalist);
    fprintf(stderr, "Source of platform model:\n");
    if (use_platform_file)
      fprintf(stderr, "     platform_file:                %s\n", platform_file);
    else
      fprintf(stderr, "     platform_file:              not specified\n");
    fprintf(stderr, "     target_sensor:                %d\n", target_sensor);
    fprintf(stderr, "Source of navigation data:\n");
    fprintf(stderr, "     nav_mode:                     %d\n", nav_mode);
    fprintf(stderr, "     nav_file:                     %s\n", nav_file);
    fprintf(stderr, "     nav_file_format:              %d\n", nav_file_format);
    fprintf(stderr, "     nav_async:                    %d\n", nav_async);
    fprintf(stderr, "     nav_sensor:                   %d\n", nav_sensor);
    fprintf(stderr, "Source of sensor depth data:\n");
    fprintf(stderr, "     sensordepth_mode:             %d\n", sensordepth_mode);
    fprintf(stderr, "     sensordepth_file:             %s\n", sensordepth_file);
    fprintf(stderr, "     sensordepth_file_format:      %d\n", sensordepth_file_format);
    fprintf(stderr, "     sensordepth_async:            %d\n", sensordepth_async);
    fprintf(stderr, "     sensordepth_sensor:           %d\n", sensordepth_sensor);
    fprintf(stderr, "Source of heading data:\n");
    fprintf(stderr, "     heading_mode:                 %d\n", heading_mode);
    fprintf(stderr, "     heading_file:                 %s\n", heading_file);
    fprintf(stderr, "     heading_file_format:          %d\n", heading_file_format);
    fprintf(stderr, "     heading_async:                %d\n", heading_async);
    fprintf(stderr, "     heading_sensor:               %d\n", heading_sensor);
    fprintf(stderr, "Source of altitude data:\n");
    fprintf(stderr, "     altitude_mode:                %d\n", altitude_mode);
    fprintf(stderr, "     altitude_file:                %s\n", altitude_file);
    fprintf(stderr, "     altitude_file_format:         %d\n", altitude_file_format);
    fprintf(stderr, "     altitude_async:               %d\n", altitude_async);
    fprintf(stderr, "     altitude_sensor:              %d\n", altitude_sensor);
    fprintf(stderr, "Source of attitude data:\n");
    fprintf(stderr, "     attitude_mode:                %d\n", attitude_mode);
    fprintf(stderr, "     attitude_file:                %s\n", attitude_file);
    fprintf(stderr, "     attitude_file_format:         %d\n", attitude_file_format);
    fprintf(stderr, "     attitude_async:               %d\n", attitude_async);
    fprintf(stderr, "     attitude_sensor:              %d\n", attitude_sensor);
    fprintf(stderr, "     attitude_zero_heave:          %d\n", zero_heave);
    fprintf(stderr, "     attitude_delayed_heave:       %d\n", delayed_heave);
    fprintf(stderr, "Source of soundspeed data:\n");
    fprintf(stderr, "     soundspeed_mode:              %d\n", soundspeed_mode);
    fprintf(stderr, "     soundspeed_file:              %s\n", soundspeed_file);
    fprintf(stderr, "     soundspeed_file_format:       %d\n", soundspeed_file_format);
    fprintf(stderr, "     soundspeed_async:             %d\n", soundspeed_async);
    fprintf(stderr, "     soundspeed_sensor:            %d\n", soundspeed_sensor);
    fprintf(stderr, "Time latency correction:\n");
    fprintf(stderr, "     time_latency_mode:            %d\n", time_latency_mode);
    fprintf(stderr, "     time_latency_constant:        %f\n", time_latency_constant);
    fprintf(stderr, "     time_latency_file:            %s\n", time_latency_file);
    fprintf(stderr, "     time_latency_format:          %d\n", time_latency_format);
    fprintf(stderr, "     time_latency_apply:           %x\n", time_latency_apply);
    fprintf(stderr, "Time domain filtering:\n");
    fprintf(stderr, "     filter_length:                %f\n", filter_length);
    fprintf(stderr, "     filter_apply:                 %x\n", filter_apply);
    fprintf(stderr, "Miscellaneous controls:\n");
    fprintf(stderr, "     no_change_survey:             %d\n", preprocess_pars.no_change_survey);
    fprintf(stderr, "     multibeam_sidescan_source:    %d\n", preprocess_pars.multibeam_sidescan_source);
    fprintf(stderr, "     recalculate_bathymetry:       %d\n", preprocess_pars.recalculate_bathymetry);
    fprintf(stderr, "     sounding_amplitude_filter:    %d\n", preprocess_pars.sounding_amplitude_filter);
    fprintf(stderr, "     sounding_amplitude_threshold: %f\n", preprocess_pars.sounding_amplitude_threshold);
    fprintf(stderr, "     sounding_altitude_filter:     %d\n", preprocess_pars.sounding_altitude_filter);
    fprintf(stderr, "     sounding_target_altitude:     %f\n", preprocess_pars.sounding_target_altitude);
    fprintf(stderr, "     ignore_water_column:          %d\n", preprocess_pars.ignore_water_column);
    fprintf(stderr, "     head1_offsets:                %d\n", preprocess_pars.head1_offsets);
    fprintf(stderr, "     head1_offsets_x:              %f\n", preprocess_pars.head1_offsets_x);
    fprintf(stderr, "     head1_offsets_y:              %f\n", preprocess_pars.head1_offsets_y);
    fprintf(stderr, "     head1_offsets_z:              %f\n", preprocess_pars.head1_offsets_z);
    fprintf(stderr, "     head1_offsets_heading:        %f\n", preprocess_pars.head1_offsets_heading);
    fprintf(stderr, "     head1_offsets_roll:           %f\n", preprocess_pars.head1_offsets_roll);
    fprintf(stderr, "     head1_offsets_pitch:          %f\n", preprocess_pars.head1_offsets_pitch);
    fprintf(stderr, "     head2_offsets:                %d\n", preprocess_pars.head2_offsets);
    fprintf(stderr, "     head2_offsets_x:              %f\n", preprocess_pars.head2_offsets_x);
    fprintf(stderr, "     head2_offsets_y:              %f\n", preprocess_pars.head2_offsets_y);
    fprintf(stderr, "     head2_offsets_z:              %f\n", preprocess_pars.head2_offsets_z);
    fprintf(stderr, "     head2_offsets_heading:        %f\n", preprocess_pars.head2_offsets_heading);
    fprintf(stderr, "     head2_offsets_roll:           %f\n", preprocess_pars.head2_offsets_roll);
    fprintf(stderr, "     head2_offsets_pitch:          %f\n", preprocess_pars.head2_offsets_pitch);
    fprintf(stderr, "Various data fixes (kluges):\n");
    fprintf(stderr, "     kluge_timejumps:                     %d\n", kluge_timejumps);
    fprintf(stderr, "     kluge_timejumps_threshold:           %f\n", kluge_timejumps_threshold);
    fprintf(stderr, "     kluge_timejumps_ancilliary:          %d\n", kluge_timejumps_ancilliary);
    fprintf(stderr, "     kluge_fix7ktimestamps:               %d\n", kluge_fix7ktimestamps);
    fprintf(stderr, "     kluge_fix7ktimestamps_targetoffset:  %f\n", kluge_fix7ktimestamps_targetoffset);
    fprintf(stderr, "     kluge_timejumps_anc_threshold:       %f\n", kluge_timejumps_anc_threshold);
    fprintf(stderr, "     kluge_timejumps_mbaripressure:       %d\n", kluge_timejumps_mbaripressure);
    fprintf(stderr, "     kluge_timejumps_mba_threshold:       %f\n", kluge_timejumps_mba_threshold);
    fprintf(stderr, "     kluge_beamtweak:                     %d\n", kluge_beamtweak);
    fprintf(stderr, "     kluge_beamtweak_factor:              %f\n", kluge_beamtweak_factor);
    fprintf(stderr, "     kluge_soundspeedtweak:               %d\n", kluge_soundspeedtweak);
    fprintf(stderr, "     kluge_soundspeedtweak_factor:        %f\n", kluge_soundspeedtweak_factor);
    fprintf(stderr, "     kluge_fix_wissl_timestamps:          %d\n", kluge_fix_wissl_timestamps);
    fprintf(stderr, "     kluge_auv_sentry_sensordepth:        %d\n", kluge_auv_sentry_sensordepth);
    fprintf(stderr, "     kluge_ignore_snippets:               %d\n", kluge_ignore_snippets);
    fprintf(stderr, "     kluge_sensordepth_from_heave         %d\n", kluge_sensordepth_from_heave);
    fprintf(stderr, "     kluge_early_mbari_mapping_auv        %d\n", kluge_early_mbari_mapping_auv);
    fprintf(stderr, "     kluge_flipsign_roll                  %d\n", kluge_flipsign_roll);
    fprintf(stderr, "     kluge_flipsign_pitch                 %d\n", kluge_flipsign_pitch);
    fprintf(stderr, "     kluge_setbeamwidthacrosstrack        %d\n", kluge_setbeamwidthacrosstrack);
    fprintf(stderr, "     kluge_setbeamwidthalongtrack         %d\n", kluge_setbeamwidthalongtrack);
    fprintf(stderr, "     kluge_ignore_duplicate_pings         %d\n", kluge_ignore_duplicate_pings);
    fprintf(stderr, "     kluge_xducer_depth_from_heave        %d\n", kluge_xducer_depth_from_heave);
    fprintf(stderr, "     kluge_xducer_depth_from_sensordepth  %d\n", kluge_xducer_depth_from_sensordepth);
    fprintf(stderr, "     kluge_xducer_depth_from_heaveandsensordepth  %d\n", kluge_xducer_depth_from_heaveandsensordepth);
    fprintf(stderr, "     kluge_rangescale                     %d\n", kluge_rangescale);
    fprintf(stderr, "     kluge_rangescale_factor              %f\n", kluge_rangescale_factor);
    fprintf(stderr, "     kluge_fix_wissl2_ranges              %d\n", kluge_fix_wissl2_ranges);
    fprintf(stderr, "Additional output:\n");
    fprintf(stderr, "     output_sensor_fnv:            %d\n", output_sensor_fnv);
    fprintf(stderr, "Skip existing output files:\n");
    fprintf(stderr, "     skip_existing:                %d\n", skip_existing);
  }

  /* platform definition file */
  struct mb_platform_struct *platform = nullptr;
  // struct mb_sensor_struct *sensor_bathymetry = nullptr;
  // struct mb_sensor_struct *sensor_backscatter = nullptr;
  // struct mb_sensor_struct *sensor_heave = nullptr;
  struct mb_sensor_struct *sensor_position = nullptr;
  struct mb_sensor_struct *sensor_depth = nullptr;
  struct mb_sensor_struct *sensor_heading = nullptr;
  struct mb_sensor_struct *sensor_rollpitch = nullptr;
  struct mb_sensor_struct *sensor_target = nullptr;

  /* apply the command line sensor choices to a platform model, and get its sensor structures */
  auto apply_platform_sources = [&]() {
    /* reset data sources according to commands */
    if (nav_sensor >= 0)
      platform->source_position = nav_sensor;
    if (sensordepth_sensor >= 0)
      platform->source_depth = sensordepth_sensor;
    if (heading_sensor >= 0)
      platform->source_heading = heading_sensor;
    if (attitude_sensor >= 0) {
      platform->source_rollpitch = attitude_sensor;
      platform->source_heave = attitude_sensor;
    }
    if (target_sensor < 0)
      target_sensor = platform->source_bathymetry;
    if (target_sensor < 0)
      fprintf(stderr, "\nWarning: no sensor of the platform is marked as the source of the bathymetry\n"
                      "(SOURCE_BATHYMETRY): the offsets of the sonar are not used. Use --platform-target-sensor.\n");
    for (const int sensor : {platform->source_position, platform->source_depth, platform->source_heading,
                             platform->source_rollpitch, target_sensor}) {
      if (sensor >= platform->num_sensors) {
        fprintf(stderr, "\nThe platform has no sensor %d: its %d sensors have the numbers 0 to %d\n", sensor,
                platform->num_sensors, platform->num_sensors - 1);
        fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
        exit(MB_ERROR_BAD_PARAMETER);
      }
    }

    /* get sensor structures */
    // if (platform->source_bathymetry >= 0)
    //   sensor_bathymetry = &(platform->sensors[platform->source_bathymetry]);
    // if (platform->source_backscatter >= 0)
    //   sensor_backscatter = &(platform->sensors[platform->source_backscatter]);
    if (platform->source_position >= 0)
      sensor_position = &(platform->sensors[platform->source_position]);
    if (platform->source_depth >= 0)
      sensor_depth = &(platform->sensors[platform->source_depth]);
    if (platform->source_heading >= 0)
      sensor_heading = &(platform->sensors[platform->source_heading]);
    if (platform->source_rollpitch >= 0)
      sensor_rollpitch = &(platform->sensors[platform->source_rollpitch]);
    // if (platform->source_heave >= 0)
    //   sensor_heave = &(platform->sensors[platform->source_heave]);
    if (target_sensor >= 0)
      sensor_target = &(platform->sensors[target_sensor]);
  };

  /*-------------------------------------------------------------------*/
  /* load platform definition if specified */
  if (use_platform_file) {
    status = mb_platform_read(verbose, platform_file, (void **)&platform, &error);
    if (status == MB_FAILURE) {
      fprintf(stderr, "\nUnable to open and parse platform file: %s\n", platform_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    apply_platform_sources();
    const char *missing_source = platform->source_position < 0    ? "position (SOURCE_POSITION)"
                                 : platform->source_heading < 0   ? "heading (SOURCE_HEADING)"
                                 : platform->source_rollpitch < 0 ? "roll and pitch (SOURCE_ROLLPITCH)"
                                                                  : nullptr;
    if (missing_source != nullptr)
      fprintf(stderr, "\nWarning: no sensor of the platform is marked as the source of the %s:\n"
                      "the offsets in the platform file are not used, or only in part.\n", missing_source);
  }

  /* asynchronous navigation, heading, altitude, attitude, soundspeed data */
  int n_nav = 0;
  int n_nav_alloc = 0;
  double *nav_time_d = nullptr;
  double *nav_navlon = nullptr;
  double *nav_navlat = nullptr;
  double *nav_speed = nullptr;

  int n_sensordepth = 0;
  int n_sensordepth_alloc = 0;
  double *sensordepth_time_d = nullptr;
  double *sensordepth_sensordepth = nullptr;

  int n_heading = 0;
  int n_heading_alloc = 0;
  double *heading_time_d = nullptr;
  double *heading_heading = nullptr;

  int n_altitude = 0;
  int n_altitude_alloc = 0;
  double *altitude_time_d = nullptr;
  double *altitude_altitude = nullptr;

  int n_attitude = 0;
  int n_attitude_alloc = 0;
  double *attitude_time_d = nullptr;
  double *attitude_roll = nullptr;
  double *attitude_pitch = nullptr;
  double *attitude_heave = nullptr;
  std::vector<double> delayed_heave_time_d;
  std::vector<double> delayed_heave_heave;

  int n_soundspeed = 0;
  int n_soundspeed_alloc = 0;
  double *soundspeed_time_d = nullptr;
  double *soundspeed_soundspeed = nullptr;

  int time_latency_num = 0;
  int time_latency_alloc = 0;
  double *time_latency_time_d = nullptr;
  double *time_latency_time_latency = nullptr;

  /* time domain filtering */

  /* file indexing (used by some formats) */
  int num_indextable = 0;
  int num_indextable_alloc = 0;
  struct mb_io_indextable_struct *indextable = nullptr;
  int i_num_indextable = 0;
  struct mb_io_indextable_struct *i_indextable = nullptr;

  /* kluge various data fixes */
  double kluge_first_time_d = 0.0;
  double kluge_last_time_d = 0.0;
  double kluge_last_raw_time_d = 0.0;
  double dtime_d_expect = 0.0;
  double dtime_d = 0.0;
  bool kluge_fix_wissl_timestamps_setup1 = false;
  bool kluge_fix_wissl_timestamps_setup2 = false;

  /* MBIO read control parameters */
  void *datalist = nullptr;
  double file_weight;
  int iformat;
  int oformat;
  double btime_d;
  double etime_d;
  mb_path ifile = "";
  memset(ifile, 0, sizeof(mb_path));
  mb_path dfile = "";
  memset(dfile, 0, sizeof(mb_path));
  char ofile[MB_PATH_MAXLINE+10] = "";
  memset(ofile, 0, sizeof(mb_path));
  mb_path fileroot = "";
  memset(fileroot, 0, sizeof(mb_path));
  int beams_bath;
  int beams_amp;
  int pixels_ss;
  int obeams_bath;
  int obeams_amp;
  int opixels_ss;

  /* MBIO read values */
  void *imbio_ptr = nullptr;
  void *ombio_ptr = nullptr;
  void *istore_ptr = nullptr;
  int kind;
  int time_i[7];
  double time_d;
  double navlon;
  double navlat;
  double speed;
  double heading;
  double distance;
  double altitude;
  double sensordepth;
  double draft;
  double roll;
  double pitch;
  double heave;
  char *beamflag = nullptr;
  double *bath = nullptr;
  double *bathacrosstrack = nullptr;
  double *bathalongtrack = nullptr;
  double *amp = nullptr;
  double *ss = nullptr;
  double *ssacrosstrack = nullptr;
  double *ssalongtrack = nullptr;
  char comment[MB_COMMENT_MAXLINE];
  double navlon_org;
  double navlat_org;
  double speed_org;
  double heading_org;
  double altitude_org;
  double sensordepth_org;
  double draft_org;
  double roll_org;
  double pitch_org;
  double heave_org;

  /* arrays for asynchronous data accessed using mb_extract_nnav() */
  int nanavmax = MB_NAV_MAX;
  int nanav;
  int atime_i[7 * MB_NAV_MAX];
  double atime_d[MB_NAV_MAX];
  double alon[MB_NAV_MAX];
  double alat[MB_NAV_MAX];
  double aspeed[MB_NAV_MAX];
  double aheading[MB_NAV_MAX];
  double asensordepth[MB_NAV_MAX];
  double aroll[MB_NAV_MAX];
  double apitch[MB_NAV_MAX];
  double aheave[MB_NAV_MAX];

  /* counts of records read and written */
  int n_rt_data = 0;
  int n_rt_comment = 0;
  int n_rt_nav = 0;
  int n_rt_nav1 = 0;
  int n_rt_nav2 = 0;
  int n_rt_nav3 = 0;
  int n_rt_att = 0;
  int n_rt_att1 = 0;
  int n_rt_att2 = 0;
  int n_rt_att3 = 0;
  int n_rt_files = 0;
  int n_rt_dup_timestamp = 0;
  int n_rt_data_missing = 0;

  int n_wt_data = 0;
  int n_wt_comment = 0;
  int n_wt_nav = 0;
  int n_wt_nav1 = 0;
  int n_wt_nav2 = 0;
  int n_wt_nav3 = 0;
  int n_wt_att = 0;
  int n_wt_att1 = 0;
  int n_wt_att2 = 0;
  int n_wt_att3 = 0;
  int n_wt_files = 0;

  char afile[MB_PATH_MAXLINE+100] = "";
  FILE *afp = nullptr;
  struct stat file_status;
  double start_time_d;
  double end_time_d;
  int istart, iend;
  int input_size, input_modtime, output_size, output_modtime;

  int isensor, ioffset;

  int testformat;
  int interp_error = MB_ERROR_NO_ERROR;
  int jnav = 0;
  int jsensordepth = 0;
  int jheading = 0;
  int jaltitude = 0;
  int jattitude = 0;
  char buffer[16] = "";

  /*-------------------------------------------------------------------*/
  /* load ancillary data from external files if requested */

  /* start by loading time latency model if required */
  if (time_latency_mode == MB_SENSOR_TIME_LATENCY_MODEL) {
    status = mb_loadtimeshiftdata(verbose, time_latency_file, time_latency_format, &time_latency_num, &time_latency_alloc,
                         &time_latency_time_d, &time_latency_time_latency, &error);

    if (status == MB_FAILURE) {
      fprintf(stderr, "\nUnable to open and parse time latency file: %s\n", time_latency_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (time_latency_num < 1) {
      fprintf(stderr, "\nNo time latency values read from: %s\n", time_latency_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (verbose > 0)
      fprintf(stderr, "%d time_latency records loaded from file %s\n", time_latency_num, time_latency_file);
  }

  /* import specified ancillary data */
  if (nav_mode == MBPREPROCESS_MERGE_FILE) {
    status = mb_loadnavdata(verbose, nav_file, nav_file_format, lonflip, &n_nav, &n_nav_alloc, &nav_time_d, &nav_navlon, &nav_navlat,
                   &nav_speed, &error);

    if (status == MB_FAILURE) {
      fprintf(stderr, "\nUnable to open and parse nav file: %s\n", nav_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (n_nav < 1) {
      fprintf(stderr, "\nNo nav values read from: %s\n", nav_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (verbose > 0)
      fprintf(stderr, "%d navigation records loaded from file %s\n", n_nav, nav_file);
  }
  if (sensordepth_mode == MBPREPROCESS_MERGE_FILE) {
    status = mb_loadsensordepthdata(verbose, sensordepth_file, sensordepth_file_format, &n_sensordepth, &n_sensordepth_alloc,
                           &sensordepth_time_d, &sensordepth_sensordepth, &error);

    if (status == MB_FAILURE) {
      fprintf(stderr, "\nUnable to open and parse sensordepth file: %s\n", sensordepth_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (n_sensordepth < 1) {
      fprintf(stderr, "\nNo sensordepth values read from: %s\n", sensordepth_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (verbose > 0)
      fprintf(stderr, "%d sensordepth records loaded from file %s\n", n_sensordepth, sensordepth_file);
  }
  if (heading_mode == MBPREPROCESS_MERGE_FILE) {
    status = mb_loadheadingdata(verbose, heading_file, heading_file_format, &n_heading, &n_heading_alloc, &heading_time_d,
                       &heading_heading, &error);

    if (status == MB_FAILURE) {
      fprintf(stderr, "\nUnable to open and parse heading file: %s\n", heading_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (n_heading < 1) {
      fprintf(stderr, "\nNo heading values read from: %s\n", heading_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (verbose > 0)
      fprintf(stderr, "%d heading records loaded from file %s\n", n_heading, heading_file);
  }
  if (altitude_mode == MBPREPROCESS_MERGE_FILE) {
    status = mb_loadaltitudedata(verbose, altitude_file, altitude_file_format, &n_altitude, &n_altitude_alloc, &altitude_time_d,
                        &altitude_altitude, &error);

    if (status == MB_FAILURE) {
      fprintf(stderr, "\nUnable to open and parse altitude file: %s\n", altitude_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (n_altitude < 1) {
      fprintf(stderr, "\nNo altitude values read from: %s\n", altitude_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (verbose > 0)
      fprintf(stderr, "%d altitude records loaded from file %s\n", n_altitude, altitude_file);
  }
  if (attitude_mode == MBPREPROCESS_MERGE_FILE) {
    status = mb_loadattitudedata(verbose, attitude_file, attitude_file_format, &n_attitude, &n_attitude_alloc, &attitude_time_d,
                        &attitude_roll, &attitude_pitch, &attitude_heave, &error);

    if (status == MB_FAILURE) {
      fprintf(stderr, "\nUnable to open and parse attitude file: %s\n", attitude_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (n_attitude < 1) {
      fprintf(stderr, "\nNo attitude values read from: %s\n", attitude_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (verbose > 0)
      fprintf(stderr, "%d attitude records loaded from file %s\n", n_attitude, attitude_file);
  }
  if (soundspeed_mode == MBPREPROCESS_MERGE_FILE) {
    status = mb_loadsoundspeeddata(verbose, soundspeed_file, soundspeed_file_format, &n_soundspeed, &n_soundspeed_alloc, &soundspeed_time_d,
                        &soundspeed_soundspeed, &error);

    if (status == MB_FAILURE) {
      fprintf(stderr, "\nUnable to open and parse soundspeed file: %s\n", soundspeed_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (n_soundspeed < 1) {
      fprintf(stderr, "\nNo soundspeed values read from: %s\n", soundspeed_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    else if (verbose > 0)
      fprintf(stderr, "%d soundspeed records loaded from file %s\n", n_soundspeed, soundspeed_file);
  }
  else if (preprocess_pars.modify_soundspeed) {
    /* sound speed values are not read from the data records of any format */
    fprintf(stderr, "\nWarning: sound speed values can only be taken from a file given with\n"
                    "--soundspeed-file, so the sound speed in the survey data is kept.\n");
    preprocess_pars.modify_soundspeed = false;
  }

  /*-------------------------------------------------------------------*/

  /* Do first pass through the data collecting ancillary data from the desired source records */

  /* The sources not given on the command line are chosen for each file from its own format. The
      second pass does not merge data into a file for which it has no source, and recalculates
      bathymetry if requested by options or by the choice of the sources. */
  const merge_t nav_mode_option = nav_mode;
  const merge_t sensordepth_mode_option = sensordepth_mode;
  const int sensordepth_async_option = sensordepth_async;
  const merge_t heading_mode_option = heading_mode;
  const merge_t attitude_mode_option = attitude_mode;
  const bool recalculate_bathymetry_option = preprocess_pars.recalculate_bathymetry;
  struct file_sources {
    bool no_nav;
    bool no_sensordepth;
    bool no_heading;
    bool no_attitude;
    bool recalculate_bathymetry;
    bool keep_positions;
  };
  std::map<std::string, file_sources> sources;

  /* output files and the input file of each */
  std::map<std::string, std::string> output_files;

  /* files read, their formats, and where the samples of each start in the ancillary data tables */
  std::vector<std::string> input_files;
  std::vector<int> input_formats;
  std::vector<int> nav_starts;
  std::vector<int> sensordepth_starts;
  std::vector<int> heading_starts;
  std::vector<int> altitude_starts;
  std::vector<int> attitude_starts;
  std::vector<int> delayed_heave_starts;

  /* open file list */
  bool read_data = false;
  if (read_datalist) {
    const int look_processed = MB_DATALIST_LOOK_UNSET;
    if (mb_datalist_open(verbose, &datalist, read_file, look_processed, &error) != MB_SUCCESS) {
      fprintf(stderr, "\nUnable to open data list file: %s\n", read_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    read_data = mb_datalist_read(verbose, datalist, ifile, dfile, &iformat, &file_weight, &error) == MB_SUCCESS;
  }  else {
    // else copy single filename to be read
    strcpy(ifile, read_file);
    iformat = format;
    read_data = true;
  }

  /* loop over all files to be read */
  while (read_data) {

    /* get output format - in some cases this may be a
     * different, generally extended format
     * more suitable for processing than the original */
    if (iformat == MBF_EMOLDRAW || iformat == MBF_EM12IFRM || iformat == MBF_EM12DARW || iformat == MBF_EM300RAW ||
        iformat == MBF_EM300MBA)
      oformat = MBF_EM300MBA;
    else if (iformat == MBF_EM710RAW || iformat == MBF_EM710MBA)
      oformat = MBF_EM710MBA;
    else if (iformat == MBF_IMAGE83P)
      oformat = MBF_IMAGEMBA;
    else if (iformat == MBF_3DWISSLR)
      oformat = MBF_3DWISSLP;
    else if (iformat == MBF_R2SONICR)
      oformat = MBF_R2SONICP;
    else if (iformat == MBF_OICGEODA)
      oformat = MBF_OICMBARI;
    else if (iformat == MBF_SB2100RW)
      oformat = MBF_SB2100B2;
    else
      oformat = iformat;

    /* figure out the output file name */
    status = mb_get_format(verbose, ifile, fileroot, &testformat, &error);
    snprintf(ofile, sizeof(ofile), "%s.mb%d", fileroot, oformat);
    if (strcmp(ifile, ofile) == 0)
      snprintf(ofile, sizeof(ofile), "%sr.mb%d", fileroot, oformat);

    /* if a different output directory was set by user, reset file path */
    if (output_directory_set) {
      char filenameptr_buf[MB_PATH_MAXLINE];
      const char *filenameptr = strrchr(ofile, '/');
      filenameptr = (filenameptr != nullptr) ? filenameptr + 1 : ofile;
      snprintf(filenameptr_buf, sizeof(filenameptr_buf), "%s", filenameptr);
      const size_t dirlen = strlen(output_directory);
      if (dirlen > 0 && output_directory[dirlen - 1] == '/')
        snprintf(ofile, sizeof(ofile), "%s%s", output_directory, filenameptr_buf);
      else
        snprintf(ofile, sizeof(ofile), "%s/%s", output_directory, filenameptr_buf);
    }

    /* the output of an input file must not replace that of another one - but the same file can be
       listed twice, also with its path written in two ways */
    const std::string &first_file = output_files.emplace(ofile, ifile).first->second;
    struct stat first_status;
    const bool same_file = first_file == ifile
                           || (stat(first_file.c_str(), &first_status) == 0 && stat(ifile, &file_status) == 0
                               && first_status.st_ino != 0 && first_status.st_ino == file_status.st_ino
                               && first_status.st_dev == file_status.st_dev);
    if (!same_file) {
      fprintf(stderr, "\nThe input files <%s> and <%s> have the same output file <%s>\n"
              "Preprocess them in separate runs with different output directories\n", first_file.c_str(), ifile, ofile);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_BAD_USAGE);
    }

    /* Figure out if the file should be preprocessed - don't if it looks like
      the file was previously preprocessed and looks up to date  AND the
      appropriate request has been made. The delayed heave of one file is partly in
      the next one, so then all files are read. */
    bool proceed = true;
    if (skip_existing && !delayed_heave) {
      if (stat(ifile, &file_status) == 0 && (file_status.st_mode & S_IFMT) != S_IFDIR) {
        input_modtime = file_status.st_mtime;
        input_size = file_status.st_size;
      }
      else {
        input_modtime = 0;
        input_size = 0;
      }
      if (stat(ofile, &file_status) == 0 && (file_status.st_mode & S_IFMT) != S_IFDIR) {
        output_modtime = file_status.st_mtime;
        output_size = file_status.st_size;
      }
      else {
        output_modtime = 0;
        output_size = 0;
      }
      if (output_modtime > input_modtime && output_size > input_size) {
        proceed = false;
      }
    }

    /* skip redo if requested and relevant */
    if (!proceed) {
      if (verbose > 0)
        fprintf(stderr, "\nPass 1: Skipping input file:  %s %d\n", ifile, iformat);
    }

    /* read ancillary data from the input file */
		else {
	
			/* if origin of the ancillary data has not been specified, figure out
				 defaults based on the file's format */
			nav_mode = nav_mode_option;
			sensordepth_mode = sensordepth_mode_option;
			sensordepth_async = sensordepth_async_option;
			heading_mode = heading_mode_option;
			attitude_mode = attitude_mode_option;
			preprocess_pars.recalculate_bathymetry = recalculate_bathymetry_option;

			/* Kongsberg .all data: formats 57 and 59 are written by this program, and their pings hold the
				 merged values. These are kept unless an option changes times, values or offsets - then
				 the records in the file are merged again as for formats 56 and 58. With new attitude data
				 the beam angles are calculated again, which needs the heading at the times of the beams, and
				 the position records for the way of the vessel until then: the pings keep their positions. */
			const bool merge_again = use_platform_file || time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE
			                         || filter_apply != MBPREPROCESS_TIME_LATENCY_APPLY_NONE || kluge_timejumps
			                         || kluge_timejumps_ancilliary || kluge_timejumps_mbaripressure || zero_heave
			                         || kluge_flipsign_roll || kluge_flipsign_pitch || kluge_sensordepth_from_heave
			                         || kluge_auv_sentry_sensordepth || kluge_xducer_depth_from_heave
			                         || kluge_xducer_depth_from_sensordepth || kluge_xducer_depth_from_heaveandsensordepth;
			const bool simrad_records = iformat == MBF_EMOLDRAW || iformat == MBF_EM300RAW || iformat == MBF_EM710RAW
			                            || (merge_again && (iformat == MBF_EM300MBA || iformat == MBF_EM710MBA));
			const bool keep_positions = iformat == MBF_EM710MBA && !merge_again && nav_mode == MBPREPROCESS_MERGE_OFF
			                            && attitude_mode != MBPREPROCESS_MERGE_OFF;
			if (nav_mode == MBPREPROCESS_MERGE_OFF) {
				if (simrad_records || keep_positions) {
					nav_mode = MBPREPROCESS_MERGE_ASYNC;
					nav_async = MB_DATA_NAV;
				}
				else if (iformat == MBF_KEMKMALL) {
					nav_mode = MBPREPROCESS_MERGE_ASYNC;
					nav_async = MB_DATA_NAV1;
					nav_async_kmall_auto = true;
				}
				else if (iformat == MBF_R2SONICP) {
					nav_mode = MBPREPROCESS_MERGE_ASYNC;
					nav_async = MB_DATA_NAV1;
				}
				else if (iformat == MBF_RESON7KR) {
					nav_mode = MBPREPROCESS_MERGE_ASYNC;
					nav_async = MB_DATA_NAV1;
				}
				else if (iformat == MBF_RESON7K3) {
					nav_mode = MBPREPROCESS_MERGE_ASYNC;
					nav_async = MB_DATA_NAV;
					nav_async_reson7k3_auto = true;
				}
			}
			if (sensordepth_mode == MBPREPROCESS_MERGE_OFF) {
				if (simrad_records) {
					sensordepth_mode = MBPREPROCESS_MERGE_ASYNC;
					sensordepth_async = MB_DATA_HEIGHT;
				}
				else if (iformat == MBF_KEMKMALL) {
					sensordepth_mode = MBPREPROCESS_MERGE_ASYNC;
					sensordepth_async = MB_DATA_SENSORDEPTH;
				}
				else if (iformat == MBF_R2SONICP) {
					sensordepth_mode = MBPREPROCESS_MERGE_ASYNC;
					sensordepth_async = MB_DATA_NAV1;
				}
				else if (iformat == MBF_RESON7KR) {
					sensordepth_mode = MBPREPROCESS_MERGE_ASYNC;
					sensordepth_async = MB_DATA_SENSORDEPTH;
				}
				else if (iformat == MBF_RESON7K3) {
					sensordepth_mode = MBPREPROCESS_MERGE_ASYNC;
					sensordepth_async = MB_DATA_NAV;
					sensordepth_async_reson7k3_auto = true;
				}
			}
			else if (iformat == MBF_KEMKMALL && sensordepth_mode == MBPREPROCESS_MERGE_ASYNC
			         && sensordepth_async != MB_DATA_SENSORDEPTH) {
				fprintf(stderr, "\nWarning: only the records of type %d (#SDE) of kmall data have a measured depth of the\n"
				                "sensor: --sensordepth-async=%d is not used for %s\n",
				        MB_DATA_SENSORDEPTH, sensordepth_async, ifile);
				sensordepth_async = MB_DATA_SENSORDEPTH;
			}
			if (heading_mode == MBPREPROCESS_MERGE_OFF) {
				/* the position records of format 51 have the course of the planned survey line, not the
					 heading of the ship: its pings keep the heading logged with them */
				if ((simrad_records && iformat != MBF_EMOLDRAW)
				    || (iformat == MBF_EM710MBA && attitude_mode != MBPREPROCESS_MERGE_OFF)) {
					heading_mode = MBPREPROCESS_MERGE_ASYNC;
					heading_async = MB_DATA_NAV;
				}
				else if (iformat == MBF_KEMKMALL) {
					heading_mode = MBPREPROCESS_MERGE_ASYNC;
					heading_async = MB_DATA_NAV1;
					heading_async_kmall_auto = true;
				}
				else if (iformat == MBF_R2SONICP) {
					heading_mode = MBPREPROCESS_MERGE_ASYNC;
					heading_async = MB_DATA_NAV1;
				}
				else if (iformat == MBF_RESON7KR) {
					heading_mode = MBPREPROCESS_MERGE_ASYNC;
					heading_async = MB_DATA_HEADING;
				}
				else if (iformat == MBF_RESON7K3) {
					heading_mode = MBPREPROCESS_MERGE_ASYNC;
					heading_async = MB_DATA_NAV;
					heading_async_reson7k3_auto = true;
				}
			}
			if (attitude_mode == MBPREPROCESS_MERGE_OFF) {
				attitude_async_simrad_auto = simrad_records && iformat != MBF_EMOLDRAW;
				if (simrad_records) {
					attitude_mode = MBPREPROCESS_MERGE_ASYNC;
					attitude_async = MB_DATA_ATTITUDE;
				}
				else if (iformat == MBF_KEMKMALL) {
					attitude_mode = MBPREPROCESS_MERGE_ASYNC;
					attitude_async = MB_DATA_NAV1;
					attitude_async_kmall_auto = true;
				}
				else if (iformat == MBF_R2SONICP) {
					attitude_mode = MBPREPROCESS_MERGE_ASYNC;
					attitude_async = MB_DATA_NAV1;
				}
				else if (iformat == MBF_RESON7KR) {
					attitude_mode = MBPREPROCESS_MERGE_ASYNC;
					attitude_async = MB_DATA_ATTITUDE;
				}
				else if (iformat == MBF_RESON7K3) {
					attitude_mode = MBPREPROCESS_MERGE_ASYNC;
					attitude_async = MB_DATA_ATTITUDE;
					attitude_async_reson7k3_auto = true;
				}
			}
	
			/* Reson 7k data: when reading, the format 89 reader already calculates
				 bathymetry for pings without it, using the ancillary data read so far
				 (with a file catalog these end before the ping). As with sources chosen
				 by the --*-async options, recalculate it from the merged ancillary data. */
			if (iformat == MBF_RESON7K3 && (nav_async_reson7k3_auto || sensordepth_async_reson7k3_auto
			                                || heading_async_reson7k3_auto || attitude_async_reson7k3_auto))
				preprocess_pars.recalculate_bathymetry = true;

			sources[ifile] = {nav_mode == MBPREPROCESS_MERGE_OFF, sensordepth_mode == MBPREPROCESS_MERGE_OFF,
			                  heading_mode == MBPREPROCESS_MERGE_OFF, attitude_mode == MBPREPROCESS_MERGE_OFF,
			                  preprocess_pars.recalculate_bathymetry, keep_positions};
	
			if (verbose > 0)
				fprintf(stderr, "\nPass 1: Opening file %s %d\n", ifile, iformat);
	
			/* initialize reading the swath file */
			if (mb_read_init(verbose, ifile, iformat, pings, lonflip, bounds, btime_i, etime_i, speedmin, timegap,
																 &imbio_ptr, &btime_d, &etime_d, &beams_bath, &beams_amp, &pixels_ss, &error) != MB_SUCCESS) {
				char *message;
				mb_error(verbose, error, &message);
				fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
				fprintf(stderr, "\nMBIO Error returned from function <mb_read_init>:\n%s\n", message);
				fprintf(stderr, "\nMultibeam File <%s> not initialized for reading\n", ifile);
				fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
				exit(error);
			}
	
			/* call preprocess function with pars settings before reading any data
					- for some formats this can set special read behavior
					- passing store_ptr == NULL indicates this is the pre-reading call
					- if this format has no preprocess function of its own then this
						call does nothing - reset the error on any failure */
			if (mb_preprocess(verbose, imbio_ptr, NULL, NULL, (void *)&preprocess_pars, &error) == MB_FAILURE) {
				status = MB_SUCCESS;
				error = MB_ERROR_NO_ERROR;
			}
	
			beamflag = nullptr;
			bath = nullptr;
			amp = nullptr;
			bathacrosstrack = nullptr;
			bathalongtrack = nullptr;
			ss = nullptr;
			ssacrosstrack = nullptr;
			ssalongtrack = nullptr;
			status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_BATHYMETRY, sizeof(char), (void **)&beamflag, &error);
			if (error == MB_ERROR_NO_ERROR)
				status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_BATHYMETRY, sizeof(double), (void **)&bath, &error);
			if (error == MB_ERROR_NO_ERROR)
				status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_AMPLITUDE, sizeof(double), (void **)&amp, &error);
			if (error == MB_ERROR_NO_ERROR)
				status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_BATHYMETRY, sizeof(double), (void **)&bathacrosstrack, &error);
			if (error == MB_ERROR_NO_ERROR)
				status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_BATHYMETRY, sizeof(double), (void **)&bathalongtrack, &error);
			if (error == MB_ERROR_NO_ERROR)
				status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_SIDESCAN, sizeof(double), (void **)&ss, &error);
			if (error == MB_ERROR_NO_ERROR)
				status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_SIDESCAN, sizeof(double), (void **)&ssacrosstrack, &error);
			if (error == MB_ERROR_NO_ERROR)
				status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_SIDESCAN, sizeof(double), (void **)&ssalongtrack, &error);
	
			/* if error initializing memory then quit */
			if (error != MB_ERROR_NO_ERROR) {
				char *message;
				mb_error(verbose, error, &message);
				fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
				fprintf(stderr, "\nMBIO Error allocating data arrays:\n%s\n", message);
				fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
				exit(error);
			}
	
			/* note where the samples of this file start in the ancillary data tables */
			input_files.push_back(ifile);
			input_formats.push_back(iformat);
			nav_starts.push_back(n_nav);
			sensordepth_starts.push_back(n_sensordepth);
			heading_starts.push_back(n_heading);
			altitude_starts.push_back(n_altitude);
			attitude_starts.push_back(n_attitude);
			delayed_heave_starts.push_back(static_cast<int>(delayed_heave_time_d.size()));
			bool attitude_in_use = false;

			/* zero file count records */
			int n_rf_data = 0;
			int n_rf_comment = 0;
			int n_rf_nav = 0;
			int n_rf_nav1 = 0;
			int n_rf_nav2 = 0;
			int n_rf_nav3 = 0;
			int n_rf_att = 0;
			int n_rf_att1 = 0;
			int n_rf_att2 = 0;
			int n_rf_att3 = 0;
	
			/* read data */
			while (error <= MB_ERROR_NO_ERROR) {
				/* reset error */
				error = MB_ERROR_NO_ERROR;
	
				/* read next data record */
				status = mb_get_all(verbose, imbio_ptr, &istore_ptr, &kind, time_i, &time_d, &navlon, &navlat, &speed, &heading,
														&distance, &altitude, &sensordepth, &beams_bath, &beams_amp, &pixels_ss, beamflag, bath, amp,
														bathacrosstrack, bathalongtrack, ss, ssacrosstrack, ssalongtrack, comment, &error);
	
				/* some nonfatal errors do not matter */
				if (error < MB_ERROR_NO_ERROR && error > MB_ERROR_UNINTELLIGIBLE) {
					error = MB_ERROR_NO_ERROR;
					status = MB_SUCCESS;
				}
	
				if (verbose >= 2) {
					fprintf(stderr, "\ndbg2  Data record read in program <%s>\n", program_name);
					fprintf(stderr, "dbg2       kind:           %d\n", kind);
					fprintf(stderr, "dbg2       error:          %d\n", error);
					fprintf(stderr, "dbg2       status:         %d\n", status);
				}
	
				/* count records */
				if (kind == MB_DATA_DATA) {
					n_rf_data++;
					n_rt_data++;
				}
				else if (kind == MB_DATA_COMMENT) {
					n_rf_comment++;
					n_rt_comment++;
				}
				else if (kind == MB_DATA_NAV) {
					n_rf_nav++;
					n_rt_nav++;
				}
				else if (kind == MB_DATA_NAV1) {
					n_rf_nav1++;
					n_rt_nav1++;
				}
				else if (kind == MB_DATA_NAV2) {
					n_rf_nav2++;
					n_rt_nav2++;
				}
				else if (kind == MB_DATA_NAV3) {
					n_rf_nav3++;
					n_rt_nav3++;
				}
				else if (kind == MB_DATA_ATTITUDE) {
					n_rf_att++;
					n_rt_att++;
				}
				else if (kind == MB_DATA_ATTITUDE1) {
					n_rf_att1++;
					n_rt_att1++;
				}
				else if (kind == MB_DATA_ATTITUDE2) {
					n_rf_att2++;
					n_rt_att2++;
				}
				else if (kind == MB_DATA_ATTITUDE3) {
					n_rf_att3++;
					n_rt_att3++;
				}
	
				/* look for nav if not externally defined */
				if (iformat == MBF_KEMKMALL && nav_async_kmall_auto) {
					const int active_system = mbsys_kmbes_active_navigation_system(istore_ptr);
					if (active_system > 0)
						nav_async = active_system;
				}
				if (status == MB_SUCCESS && iformat == MBF_RESON7K3 && nav_async_reson7k3_auto)
					mbpreprocess_auto_source(kind, MBPREPROCESS_RESON7K3_NAV_SOURCES, &nav_async, nav_starts.back(), &n_nav);
				if (status == MB_SUCCESS && nav_mode == MBPREPROCESS_MERGE_ASYNC && kind == nav_async) {
					/* extract nav data */
					int extract_status = mb_extract_nnav(verbose, imbio_ptr, istore_ptr, nanavmax, &kind, &nanav, atime_i, atime_d, alon, alat,
																	 aspeed, aheading, asensordepth, aroll, apitch, aheave, &error);
	
					/* allocate memory if needed */
					if (extract_status == MB_SUCCESS && nanav > 0 && n_nav + nanav >= n_nav_alloc) {
						error = MB_ERROR_NO_ERROR;
						n_nav_alloc += std::max(MBPREPROCESS_ALLOC_CHUNK, nanav);
						status = mb_reallocd(verbose, __FILE__, __LINE__, n_nav_alloc * sizeof(double), (void **)&nav_time_d, &error);
						status &= mb_reallocd(verbose, __FILE__, __LINE__, n_nav_alloc * sizeof(double), (void **)&nav_navlon, &error);
						status &= mb_reallocd(verbose, __FILE__, __LINE__, n_nav_alloc * sizeof(double), (void **)&nav_navlat, &error);
						status &= mb_reallocd(verbose, __FILE__, __LINE__, n_nav_alloc * sizeof(double), (void **)&nav_speed, &error);
						if (error != MB_ERROR_NO_ERROR) {
							char *message;
							mb_error(verbose, error, &message);
							fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
							fprintf(stderr, "\nMBIO Error allocating data arrays:\n%s\n", message);
							fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
							exit(error);
						}
					}
	
					/* copy the nav data */
					if (extract_status == MB_SUCCESS && nanav > 0) {
						for (int i = 0; i < nanav; i++) {
							if (atime_d[i] > 0.0 && alon[i] != 0.0 && alat[i] != 0.0) {
								nav_time_d[n_nav] = atime_d[i];
								nav_navlon[n_nav] = alon[i];
								nav_navlat[n_nav] = alat[i];
								nav_speed[n_nav] = aspeed[i];
								n_nav++;
							}
						}
					}
				}
	
				/* look for sensordepth if not externally defined */
				if (status == MB_SUCCESS && iformat == MBF_RESON7K3 && sensordepth_async_reson7k3_auto)
					mbpreprocess_auto_source(kind, MBPREPROCESS_RESON7K3_SENSORDEPTH_SOURCES, &sensordepth_async,
					                         sensordepth_starts.back(), &n_sensordepth);
				if (status == MB_SUCCESS && sensordepth_mode == MBPREPROCESS_MERGE_ASYNC && kind == sensordepth_async) {
					/* extract sensordepth data */
					int extract_status = status = mb_extract_nnav(verbose, imbio_ptr, istore_ptr, nanavmax, &kind, &nanav, atime_i, atime_d, alon, alat,
																	 aspeed, aheading, asensordepth, aroll, apitch, aheave, &error);
	
					/* allocate memory if needed */
					if (extract_status == MB_SUCCESS && nanav > 0 && n_sensordepth + nanav >= n_sensordepth_alloc) {
						error = MB_ERROR_NO_ERROR;
						n_sensordepth_alloc += std::max(MBPREPROCESS_ALLOC_CHUNK, nanav);
						status = mb_reallocd(verbose, __FILE__, __LINE__, n_sensordepth_alloc * sizeof(double),
																 (void **)&sensordepth_time_d, &error);
						status &= mb_reallocd(verbose, __FILE__, __LINE__, n_sensordepth_alloc * sizeof(double),
																 (void **)&sensordepth_sensordepth, &error);
						if (error != MB_ERROR_NO_ERROR) {
							char *message;
							mb_error(verbose, error, &message);
							fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
							fprintf(stderr, "\nMBIO Error allocating data arrays:\n%s\n", message);
							fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
							exit(error);
						}
					}
	
					/* copy the sensordepth data */
					if (extract_status == MB_SUCCESS && nanav > 0) {
						for (int i = 0; i < nanav; i++) {
							sensordepth_time_d[n_sensordepth] = atime_d[i];
							sensordepth_sensordepth[n_sensordepth] = asensordepth[i];
							n_sensordepth++;
						}
					}
				}
	
				/* look for heading if not externally defined */
				if (iformat == MBF_KEMKMALL && heading_async_kmall_auto) {
					const int active_system = mbsys_kmbes_active_attitude_system(istore_ptr);
					if (active_system > 0)
						heading_async = active_system;
				}
				if (status == MB_SUCCESS && iformat == MBF_RESON7K3 && heading_async_reson7k3_auto)
					mbpreprocess_auto_source(kind, MBPREPROCESS_RESON7K3_HEADING_SOURCES, &heading_async,
					                         heading_starts.back(), &n_heading);
				if (status == MB_SUCCESS && heading_mode == MBPREPROCESS_MERGE_ASYNC && kind == heading_async) {
					/* extract heading data */
					int extract_status = mb_extract_nnav(verbose, imbio_ptr, istore_ptr, nanavmax, &kind, &nanav, atime_i, atime_d, alon, alat,
																	 aspeed, aheading, asensordepth, aroll, apitch, aheave, &error);
	
					/* allocate memory if needed */
					if (extract_status == MB_SUCCESS && nanav > 0 && n_heading + nanav >= n_heading_alloc) {
						error = MB_ERROR_NO_ERROR;
						n_heading_alloc += std::max(MBPREPROCESS_ALLOC_CHUNK, nanav);
						status = mb_reallocd(verbose, __FILE__, __LINE__, n_heading_alloc * sizeof(double), (void **)&heading_time_d,
																 &error);
						status &= mb_reallocd(verbose, __FILE__, __LINE__, n_heading_alloc * sizeof(double), (void **)&heading_heading,
																 &error);
						if (error != MB_ERROR_NO_ERROR) {
							char *message;
							mb_error(verbose, error, &message);
							fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
							fprintf(stderr, "\nMBIO Error allocating data arrays:\n%s\n", message);
							fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
							exit(error);
						}
					}
	
					/* copy the heading data */
					if (extract_status == MB_SUCCESS && nanav > 0) {
						for (int i = 0; i < nanav; i++) {
							heading_time_d[n_heading] = atime_d[i];
							heading_heading[n_heading] = aheading[i];
							n_heading++;
						}
					}
				}
	
				/* look for altitude if not externally defined */
				if (status == MB_SUCCESS && altitude_mode == MBPREPROCESS_MERGE_ASYNC && kind == altitude_async) {
					/* extract altitude data */
					int extract_status = mb_extract_altitude(verbose, imbio_ptr, istore_ptr, &kind, &sensordepth, &altitude, &error);
	
					/* allocate memory if needed */
					if (extract_status == MB_SUCCESS && n_altitude + 1 >= n_altitude_alloc) {
						error = MB_ERROR_NO_ERROR;
						n_altitude_alloc += MBPREPROCESS_ALLOC_CHUNK;
						status = mb_reallocd(verbose, __FILE__, __LINE__, n_altitude_alloc * sizeof(double),
																 (void **)&altitude_time_d, &error);
						status &= mb_reallocd(verbose, __FILE__, __LINE__, n_altitude_alloc * sizeof(double),
																 (void **)&altitude_altitude, &error);
						if (error != MB_ERROR_NO_ERROR) {
							char *message;
							mb_error(verbose, error, &message);
							fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
							fprintf(stderr, "\nMBIO Error allocating data arrays:\n%s\n", message);
							fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
							exit(error);
						}
					}
	
					/* copy the altitude data */
					if (extract_status == MB_SUCCESS) {
						altitude_time_d[n_altitude] = time_d;
						altitude_altitude[n_altitude] = altitude;
						n_altitude++;
					}
				}
	
				/* look for attitude if not externally defined */
				if (attitude_async_simrad_auto
				    && (kind == MB_DATA_ATTITUDE || kind == MB_DATA_ATTITUDE1 || kind == MB_DATA_ATTITUDE2)) {
					const int active_system = iformat == MBF_EM300RAW || iformat == MBF_EM300MBA
					                          ? mbsys_simrad2_active_attitude_system(istore_ptr)
					                          : mbsys_simrad3_active_attitude_system(istore_ptr);
					/* the records of sensor 1 are only taken as they are if the sonar notes no sensor in use */
					if (active_system != MB_DATA_NONE && !attitude_in_use) {
						attitude_in_use = true;
						n_attitude = attitude_starts.back();
					}
					if (attitude_in_use)
						attitude_async = active_system;
				}
				if (iformat == MBF_KEMKMALL && attitude_async_kmall_auto) {
					const int active_system = mbsys_kmbes_active_attitude_system(istore_ptr);
					if (active_system > 0)
						attitude_async = active_system;
				}
				if (status == MB_SUCCESS && iformat == MBF_RESON7K3 && attitude_async_reson7k3_auto)
					mbpreprocess_auto_source(kind, MBPREPROCESS_RESON7K3_ATTITUDE_SOURCES, &attitude_async,
					                         attitude_starts.back(), &n_attitude);
				if (status == MB_SUCCESS && attitude_mode == MBPREPROCESS_MERGE_ASYNC && kind == attitude_async) {
					/* extract attitude data */
					int extract_status = mb_extract_nnav(verbose, imbio_ptr, istore_ptr, nanavmax, &kind, &nanav, atime_i, atime_d, alon, alat,
																	 aspeed, aheading, asensordepth, aroll, apitch, aheave, &error);
	
					/* allocate memory if needed */
					if (extract_status == MB_SUCCESS && nanav > 0 && n_attitude + nanav >= n_attitude_alloc) {
						error = MB_ERROR_NO_ERROR;
						n_attitude_alloc += std::max(MBPREPROCESS_ALLOC_CHUNK, nanav);
						status = mb_reallocd(verbose, __FILE__, __LINE__, n_attitude_alloc * sizeof(double),
																 (void **)&attitude_time_d, &error);
						status &= mb_reallocd(verbose, __FILE__, __LINE__, n_attitude_alloc * sizeof(double), (void **)&attitude_roll,
																 &error);
						status &= mb_reallocd(verbose, __FILE__, __LINE__, n_attitude_alloc * sizeof(double), (void **)&attitude_pitch,
																 &error);
						status &= mb_reallocd(verbose, __FILE__, __LINE__, n_attitude_alloc * sizeof(double), (void **)&attitude_heave,
																 &error);
						if (error != MB_ERROR_NO_ERROR) {
							char *message;
							mb_error(verbose, error, &message);
							fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
							fprintf(stderr, "\nMBIO Error allocating data arrays:\n%s\n", message);
							fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
							exit(error);
						}
					}
	
					/* copy the attitude data */
					if (extract_status == MB_SUCCESS && nanav > 0) {
						for (int i = 0; i < nanav; i++) {
							attitude_time_d[n_attitude] = atime_d[i];
							attitude_roll[n_attitude] = aroll[i];
							attitude_pitch[n_attitude] = apitch[i];
							attitude_heave[n_attitude] = aheave[i];
							n_attitude++;
						}
					}

					/* get the delayed heave of a kmall motion sensor, too */
					if (delayed_heave && iformat == MBF_KEMKMALL) {
						nanav = mbsys_kmbes_delayed_heave(istore_ptr, nanavmax, atime_d, aheave);
						for (int i = 0; i < nanav; i++) {
							if (delayed_heave_time_d.empty() || atime_d[i] != delayed_heave_time_d.back()) {
								delayed_heave_time_d.push_back(atime_d[i]);
								delayed_heave_heave.push_back(aheave[i]);
							}
						}
					}
				}
			}
	
			/* kmall data without sensordepth records of their own keep the sonar depth of the ping
				 records - sensordepth records of other files are those of another platform */
			if (iformat == MBF_KEMKMALL && sensordepth_mode == MBPREPROCESS_MERGE_ASYNC
			    && n_sensordepth == sensordepth_starts.back())
				sources[ifile].no_sensordepth = true;

			/* say if the file has no navigation or heading data in the records chosen by an option */
			const auto warn_no_records = [&](const char *values, const char *option, int async, bool missing) {
				if (missing)
					fprintf(stderr, "\nWarning: no %s data were found in records of type %d (--%s-async) of %s%s\n", values, async,
					        option, ifile,
					        iformat == MBF_KEMKMALL ? ":\nits pings keep the values that the sonar logged with them" : "");
			};
			warn_no_records("navigation", "nav", nav_async,
			                nav_mode_option == MBPREPROCESS_MERGE_ASYNC && n_nav == nav_starts.back());
			warn_no_records("heading", "heading", heading_async,
			                heading_mode_option == MBPREPROCESS_MERGE_ASYNC && n_heading == heading_starts.back());

			/* copy data record index if used for this format */
			status &= mb_indextable(verbose, imbio_ptr, &i_num_indextable, (void **)&i_indextable, &error);
			if (i_num_indextable > 0) {
				if (num_indextable_alloc <= num_indextable + i_num_indextable) {
					/* allocate space */
					num_indextable_alloc += i_num_indextable;
					status &= mb_reallocd(verbose, __FILE__, __LINE__,
															num_indextable_alloc * sizeof(struct mb_io_indextable_struct),
															(void **)(&indextable), &error);
					if (error != MB_ERROR_NO_ERROR) {
						char *message;
						mb_error(verbose, error, &message);
						fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
						fprintf(stderr, "\nMBIO Error allocating data arrays:\n%s\n", message);
						fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
						exit(error);
					}
				}
	
				/* copy the index */
				memcpy(&indextable[num_indextable], i_indextable,
									 i_num_indextable * sizeof(struct mb_io_indextable_struct));
				for (int i = num_indextable; i < num_indextable + i_num_indextable; i++) {
					indextable[i].file_index = n_rt_files;
				}
				num_indextable += i_num_indextable;
			}
	
			/* output data counts */
			if (verbose > 0) {
				fprintf(stderr, "Pass 1: Records read from input file %d: %s\n", n_rt_files, ifile);
				fprintf(stderr, "     %d survey records\n", n_rf_data);
				fprintf(stderr, "     %d comment records\n", n_rf_comment);
				fprintf(stderr, "     %d nav records\n", n_rf_nav);
				fprintf(stderr, "     %d nav1 records\n", n_rf_nav1);
				fprintf(stderr, "     %d nav2 records\n", n_rf_nav2);
				fprintf(stderr, "     %d nav3 records\n", n_rf_nav3);
				fprintf(stderr, "     %d att records\n", n_rf_att);
				fprintf(stderr, "     %d att1 records\n", n_rf_att1);
				fprintf(stderr, "     %d att2 records\n", n_rf_att2);
				fprintf(stderr, "     %d att3 records\n", n_rf_att3);
				if (iformat == MBF_RESON7K3 && (nav_async_reson7k3_auto || sensordepth_async_reson7k3_auto
				                                || heading_async_reson7k3_auto || attitude_async_reson7k3_auto))
					fprintf(stderr, "     record kinds chosen as sources: navigation:%d sensordepth:%d heading:%d attitude:%d\n",
					        nav_async, sensordepth_async, heading_async, attitude_async);
			}
	
			/* close the swath file */
			status &= mb_close(verbose, &imbio_ptr, &error);
					n_rt_files++;
		}

    /* figure out whether and what to read next */
    if (read_datalist) {
      if (mb_datalist_read(verbose, datalist, ifile, dfile, &iformat, &file_weight, &error) == MB_SUCCESS)
        read_data = true;
      else
        read_data = false;
    }
    else {
      read_data = false;
    }

    /* end loop over files in list */
  }
  if (read_datalist)
    mb_datalist_close(verbose, &datalist, &error);

  /* output data counts */
  if (verbose > 0) {
    fprintf(stderr, "\n-----------------------------------------------\n");
    fprintf(stderr, "Pass 1: Total records read from %d input files:\n", n_rt_files);
    fprintf(stderr, "     %d survey records\n", n_rt_data);
    fprintf(stderr, "     %d comment records\n", n_rt_comment);
    fprintf(stderr, "     %d nav records\n", n_rt_nav);
    fprintf(stderr, "     %d nav1 records\n", n_rt_nav1);
    fprintf(stderr, "     %d nav2 records\n", n_rt_nav2);
    fprintf(stderr, "     %d nav3 records\n", n_rt_nav3);
    fprintf(stderr, "     %d att records\n", n_rt_att);
    fprintf(stderr, "     %d att1 records\n", n_rt_att1);
    fprintf(stderr, "     %d att2 records\n", n_rt_att2);
    fprintf(stderr, "     %d att3 records\n", n_rt_att3);
    fprintf(stderr, "Pass 1: Asynchronous data available for merging:\n");
    fprintf(stderr, "     %d navigation data (mode:%d)\n", n_nav, nav_mode);
    fprintf(stderr, "     %d sensordepth data (mode:%d)\n", n_sensordepth, sensordepth_mode);
    fprintf(stderr, "     %d heading data (mode:%d)\n", n_heading, heading_mode);
    fprintf(stderr, "     %d altitude data (mode:%d)\n", n_altitude, altitude_mode);
    fprintf(stderr, "     %d attitude data (mode:%d)\n", n_attitude, attitude_mode);
    fprintf(stderr, "     %d time_latency data (mode:%d)\n", time_latency_num, time_latency_mode);
    fprintf(stderr, "-----------------------------------------------\n");
  }

  /* Reson 7k data: warn if none of the records searched for a value were found */
  if ((nav_async_reson7k3_auto && n_nav == 0) || (sensordepth_async_reson7k3_auto && n_sensordepth == 0)
      || (heading_async_reson7k3_auto && n_heading == 0) || (attitude_async_reson7k3_auto && n_attitude == 0)) {
    fprintf(stderr, "\nWarning: no asynchronous");
    if (nav_async_reson7k3_auto && n_nav == 0)
      fprintf(stderr, " navigation (records 1015, 1003)");
    if (sensordepth_async_reson7k3_auto && n_sensordepth == 0)
      fprintf(stderr, " sensordepth (records 1015, 1008)");
    if (heading_async_reson7k3_auto && n_heading == 0)
      fprintf(stderr, " heading (records 1015, 1016, 1013, 1004)");
    if (attitude_async_reson7k3_auto && n_attitude == 0)
      fprintf(stderr, " attitude (records 1016, 1012, 1004)");
    fprintf(stderr, "\nfound in the input; give these data with the --*-file options\n");
  }

  /* end first pass through data */

  /*-------------------------------------------------------------------*/

  /* a source that is not chosen by an option is only filled from files of the same format, because
      files of another format can hold the data of another platform */
  const auto no_records = [&](int format, const std::vector<int> &starts, int num) {
    for (size_t i = 0; i < input_files.size(); i++) {
      if (input_formats[i] == format && (i + 1 < starts.size() ? starts[i + 1] : num) > starts[i])
        return false;
    }
    return true;
  };
  for (size_t i = 0; i < input_files.size(); i++) {
    file_sources &source = sources[input_files[i]];
    if (nav_mode_option == MBPREPROCESS_MERGE_OFF && no_records(input_formats[i], nav_starts, n_nav))
      source.no_nav = true;
    if (sensordepth_mode_option == MBPREPROCESS_MERGE_OFF && no_records(input_formats[i], sensordepth_starts, n_sensordepth))
      source.no_sensordepth = true;
    if (heading_mode_option == MBPREPROCESS_MERGE_OFF && no_records(input_formats[i], heading_starts, n_heading))
      source.no_heading = true;
    if (attitude_mode_option == MBPREPROCESS_MERGE_OFF && no_records(input_formats[i], attitude_starts, n_attitude))
      source.no_attitude = true;
  }

  /* the files of a datalist can be in any order, but the ancillary data must be in time order */
  std::set<std::pair<int, int>> overlaps;
  mbpreprocess_sort_table(nav_starts, n_nav, {nav_time_d, nav_navlon, nav_navlat, nav_speed}, &overlaps);
  mbpreprocess_sort_table(sensordepth_starts, n_sensordepth, {sensordepth_time_d, sensordepth_sensordepth}, &overlaps);
  mbpreprocess_sort_table(heading_starts, n_heading, {heading_time_d, heading_heading}, &overlaps);
  mbpreprocess_sort_table(altitude_starts, n_altitude, {altitude_time_d, altitude_altitude}, &overlaps);
  mbpreprocess_sort_table(attitude_starts, n_attitude, {attitude_time_d, attitude_roll, attitude_pitch, attitude_heave},
                          &overlaps);
  if (!overlaps.empty()) {
    fprintf(stderr, "\nWarning: the navigation or motion data of two files overlap in time, so their pings can get\n"
            "each other's values:\n     %s\n     %s\n",
            input_files[overlaps.begin()->first].c_str(), input_files[overlaps.begin()->second].c_str());
    if (overlaps.size() > 1)
      fprintf(stderr, "     and %d more pair(s) of files\n", static_cast<int>(overlaps.size()) - 1);
    fprintf(stderr, "Preprocess the files of different sonars or vessels separately\n");
  }

#ifdef DEBUG_MBPREPROCESS
  for (int i=0;i<n_nav;i++) {
    mb_get_date(verbose,nav_time_d[i],time_i);
    fprintf(stderr,"NAV: %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d %.6f %.6f\n",
      time_i[0],time_i[1],time_i[2],time_i[3],time_i[4],time_i[5],time_i[6],
      nav_navlon[i], nav_navlat[i]);
  }

  for (int i=0;i<n_sensordepth;i++) {
    mb_get_date(verbose,sensordepth_time_d[i],time_i);
    fprintf(stderr,"DEP: %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d %.3f\n",
      time_i[0],time_i[1],time_i[2],time_i[3],time_i[4],time_i[5],time_i[6],
      sensordepth_sensordepth[i]);
  }

  for (int i=0;i<n_heading;i++) {
    mb_get_date(verbose,heading_time_d[i],time_i);
    fprintf(stderr,"HDG: %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d %.3f\n",
      time_i[0],time_i[1],time_i[2],time_i[3],time_i[4],time_i[5],time_i[6],
      heading_heading[i]);
  }

  for (int i=0;i<n_altitude;i++) {
    mb_get_date(verbose,altitude_time_d[i],time_i);
    fprintf(stderr,"ALT: %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d %.3f\n",
      time_i[0],time_i[1],time_i[2],time_i[3],time_i[4],time_i[5],time_i[6],
      altitude_altitude[i]);
  }

  for (int i=0;i<n_attitude;i++) {
    mb_get_date(verbose,attitude_time_d[i],time_i);
    fprintf(stderr,"RPH: %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d %6.3f %6.3f %6.3f\n",
      time_i[0],time_i[1],time_i[2],time_i[3],time_i[4],time_i[5],time_i[6],
      attitude_roll[i], attitude_pitch[i], attitude_heave[i]);
  }
#endif

  /* take the delayed heave of the motion sensors, if requested, where there is one */
  const int n_delayed_heave = static_cast<int>(delayed_heave_time_d.size());
  if (n_delayed_heave > 0) {
    std::set<std::pair<int, int>> overlaps_delayed_heave; /* those of the attitude data are reported above */
    mbpreprocess_sort_table(delayed_heave_starts, n_delayed_heave,
                            {delayed_heave_time_d.data(), delayed_heave_heave.data()}, &overlaps_delayed_heave);
    for (int i = 0; i < n_attitude; i++) {
      if (outside_records::covered(delayed_heave_time_d.data(), n_delayed_heave, MBPREPROCESS_HEAVE_GAP_MAX,
                                   attitude_time_d[i])) {
        int jdelayed = 0;
        int interp_error = MB_ERROR_NO_ERROR;
        mb_linear_interp(verbose, delayed_heave_time_d.data() - 1, delayed_heave_heave.data() - 1, n_delayed_heave,
                         attitude_time_d[i], &attitude_heave[i], &jdelayed, &interp_error);
      }
    }
  }
  else if (delayed_heave) {
    fprintf(stderr, "\nWarning: %s, so --attitude-delayed-heave\nchanges nothing\n",
            attitude_mode_option == MBPREPROCESS_MERGE_FILE
                ? "the heave is taken from the attitude file"
                : "no delayed heave was found in the attitude data of the input files");
  }

	/* zero heave values if requested */
	if (zero_heave) {
		for (int i=0;i<n_attitude;i++) {
			attitude_heave[i] = 0.0;
		}
	}

  /* deal with correcting MBARI Mapping AUV pressure depth time jumps */
  if (kluge_timejumps_mbaripressure) {
    if (verbose > 0) {
      fprintf(stderr, "\n-----------------------------------------------\n");
      fprintf(stderr, "Applying time jump corrections to MBARI pressure depth data:\n");
    }

    /* sensordepth */
    if (n_sensordepth > 2 && n_sensordepth_alloc >= n_sensordepth) {
      dtime_d_expect = (sensordepth_time_d[n_sensordepth-1] - sensordepth_time_d[0]) / (n_sensordepth - 1);
      if (fabs((sensordepth_time_d[1] - sensordepth_time_d[0]) -  dtime_d_expect) < kluge_timejumps_mba_threshold) {
          dtime_d_expect = (sensordepth_time_d[1] - sensordepth_time_d[0]);
      }
      bool correction_on = false;
      double correction_start_time_d = 0.0;
      int correction_start_index = 0;
      int correction_end_index = -1;
      for (int i = 2;i<n_sensordepth;i++) {
        dtime_d = sensordepth_time_d[i] - sensordepth_time_d[i-1];
        if (fabs(dtime_d - dtime_d_expect) >= kluge_timejumps_mba_threshold) {
          if (!correction_on) {
            correction_on = true;
            correction_start_time_d = sensordepth_time_d[i-1];
            correction_start_index = i;
            correction_end_index = i - 1;
          }
          fprintf(stderr, "DEP MBARI FIX: i:%d t: %f %f dt: %f %f ",
              i, sensordepth_time_d[i-1], sensordepth_time_d[i], dtime_d, dtime_d_expect);
          if (sensordepth_time_d[i] < correction_start_time_d) {
            correction_end_index = i;
          }
          sensordepth_time_d[i] = sensordepth_time_d[i-1] + dtime_d_expect;
          fprintf(stderr, "newt[%d]: %f\n", i, sensordepth_time_d[i]);
        } else {
          /* if correction has been on and there was a negative jump that needs deleting */
          if (correction_on && correction_end_index > correction_start_index) {
            for (int ii = correction_start_index; ii <= correction_end_index; ii++) {
              fprintf(stderr,"DEP MBARI DELETE: i:%d t:%f\n", ii, sensordepth_time_d[ii]);
              sensordepth_time_d[ii] = 0.0;
            }
          }

          /* correction is off */
          correction_on = false;
        }
      }

      /* remove any samples that have had the timestamps zeroed */
      int nn = n_sensordepth;
      for (int i = n_sensordepth-1;i>=0;i--) {
        if (sensordepth_time_d[i] == 0.0) {
          for (int ii = i; ii < nn - 1; ii++) {
            sensordepth_time_d[ii] = sensordepth_time_d[ii+1];
            sensordepth_sensordepth[ii] = sensordepth_sensordepth[ii+1];
          }
          nn--;
        }
      }
      n_sensordepth = nn;
    }
  }

  /* deal with ancillary data time jump corrections */
  if  (kluge_timejumps_ancilliary) {
    if (verbose > 0) {
      fprintf(stderr, "\n-----------------------------------------------\n");
      fprintf(stderr, "Applying time jump corrections to ancillary data:\n");
    }

    /* position */
    if (n_nav > 2 && n_nav_alloc >= n_nav) {
      dtime_d_expect = (nav_time_d[n_nav-1] - nav_time_d[0]) / (n_nav - 1);
      if (fabs((nav_time_d[1] - nav_time_d[0]) -  dtime_d_expect) < kluge_timejumps_anc_threshold)
          dtime_d_expect = (nav_time_d[1] - nav_time_d[0]);
      for (int i = 2;i<n_nav;i++) {
        dtime_d = nav_time_d[i] - nav_time_d[i-1];
        if (fabs(dtime_d - dtime_d_expect) >= kluge_timejumps_anc_threshold) {
          fprintf(stderr, "NAV TIME JUMP FIX: i:%d t: %f %f dt: %f %f ",
              i, nav_time_d[i-1], nav_time_d[i], dtime_d, dtime_d_expect);
          nav_time_d[i] = nav_time_d[i-1] + dtime_d_expect;
          fprintf(stderr, "newt[%d]: %f\n", i, nav_time_d[i]);
        }
      }
    }

    /* sensordepth */
    if (n_sensordepth > 2 && n_sensordepth_alloc >= n_sensordepth) {
      dtime_d_expect = (sensordepth_time_d[n_sensordepth-1] - sensordepth_time_d[0]) / (n_sensordepth - 1);
      if (fabs((sensordepth_time_d[1] - sensordepth_time_d[0]) -  dtime_d_expect) < kluge_timejumps_anc_threshold)
          dtime_d_expect = (sensordepth_time_d[1] - sensordepth_time_d[0]);
      for (int i = 2;i<n_sensordepth;i++) {
        dtime_d = sensordepth_time_d[i] - sensordepth_time_d[i-1];
        if (fabs(dtime_d - dtime_d_expect) >= kluge_timejumps_anc_threshold) {
          fprintf(stderr, "DEP TIME JUMP FIX: i:%d t: %f %f dt: %f %f ",
              i, sensordepth_time_d[i-1], sensordepth_time_d[i], dtime_d, dtime_d_expect);
          sensordepth_time_d[i] = sensordepth_time_d[i-1] + dtime_d_expect;
          fprintf(stderr, "newt[%d]: %f\n", i, sensordepth_time_d[i]);
        }
      }
    }

    /* heading */
    if (n_heading > 2 && n_heading_alloc >= n_heading) {
      dtime_d_expect = (heading_time_d[n_heading-1] - heading_time_d[0]) / (n_heading - 1);
      if (fabs((heading_time_d[1] - heading_time_d[0]) -  dtime_d_expect) < kluge_timejumps_anc_threshold)
          dtime_d_expect = (heading_time_d[1] - heading_time_d[0]);
      for (int i = 2;i<n_heading;i++) {
        dtime_d = heading_time_d[i] - heading_time_d[i-1];
        if (fabs(dtime_d - dtime_d_expect) >= kluge_timejumps_anc_threshold) {
          fprintf(stderr, "HDG TIME JUMP FIX: i:%d t: %f %f dt: %f %f ",
              i, heading_time_d[i-1], heading_time_d[i], dtime_d, dtime_d_expect);
          heading_time_d[i] = heading_time_d[i-1] + dtime_d_expect;
          fprintf(stderr, "newt[%d]: %f\n", i, heading_time_d[i]);
        }
      }
    }

    /* altitude */
    if (n_altitude > 2 && n_altitude_alloc >= n_altitude) {
      dtime_d_expect = (altitude_time_d[n_altitude-1] - altitude_time_d[0]) / (n_altitude - 1);
      if (fabs((altitude_time_d[1] - altitude_time_d[0]) -  dtime_d_expect) < kluge_timejumps_anc_threshold)
          dtime_d_expect = (altitude_time_d[1] - altitude_time_d[0]);
      for (int i = 2;i<n_altitude;i++) {
        dtime_d = altitude_time_d[i] - altitude_time_d[i-1];
        if (fabs(dtime_d - dtime_d_expect) >= kluge_timejumps_anc_threshold) {
          fprintf(stderr, "ALT TIME JUMP FIX: i:%d t: %f %f dt: %f %f ",
              i, altitude_time_d[i-1], altitude_time_d[i], dtime_d, dtime_d_expect);
          altitude_time_d[i] = altitude_time_d[i-1] + dtime_d_expect;
          fprintf(stderr, "newt[%d]: %f\n", i, altitude_time_d[i]);
        }
      }
    }

    /* attitude */
    if (n_attitude > 2 && n_attitude_alloc >= n_attitude) {
      dtime_d_expect = (attitude_time_d[n_attitude-1] - attitude_time_d[0]) / (n_attitude - 1);
      if (fabs((attitude_time_d[1] - attitude_time_d[0]) -  dtime_d_expect) < kluge_timejumps_anc_threshold)
          dtime_d_expect = (attitude_time_d[1] - attitude_time_d[0]);
      for (int i = 2;i<n_attitude;i++) {
        dtime_d = attitude_time_d[i] - attitude_time_d[i-1];
        if (fabs(dtime_d - dtime_d_expect) >= kluge_timejumps_anc_threshold) {
          fprintf(stderr, "ATT TIME JUMP FIX: i:%d t: %f %f dt: %f %f ",
              i, attitude_time_d[i-1], attitude_time_d[i], dtime_d, dtime_d_expect);
          attitude_time_d[i] = attitude_time_d[i-1] + dtime_d_expect;
          fprintf(stderr, "newt[%d]: %f\n", i, attitude_time_d[i]);
        }
      }
    }

#ifdef DEBUG_MBPREPROCESS
    for (int i = 0;i<n_nav;i++) {
      mb_get_date(verbose,nav_time_d[i],time_i);
      fprintf(stderr,"NAV: %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d %.6f %.6f\n",
        time_i[0],time_i[1],time_i[2],time_i[3],time_i[4],time_i[5],time_i[6],
        nav_navlon[i], nav_navlat[i]);
    }

    for (int i = 0;i<n_sensordepth;i++) {
      mb_get_date(verbose,sensordepth_time_d[i],time_i);
      fprintf(stderr,"DEP: %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d %.3f\n",
        time_i[0],time_i[1],time_i[2],time_i[3],time_i[4],time_i[5],time_i[6],
        sensordepth_sensordepth[i]);
    }

    for (int i = 0;i<n_heading;i++) {
      mb_get_date(verbose,heading_time_d[i],time_i);
      fprintf(stderr,"HDG: %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d %.3f\n",
        time_i[0],time_i[1],time_i[2],time_i[3],time_i[4],time_i[5],time_i[6],
        heading_heading[i]);
    }

    for (int i = 0;i<n_altitude;i++) {
      mb_get_date(verbose,altitude_time_d[i],time_i);
      fprintf(stderr,"HDG: %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d %.3f\n",
        time_i[0],time_i[1],time_i[2],time_i[3],time_i[4],time_i[5],time_i[6],
        altitude_altitude[i]);
    }

    for (int i = 0;i<n_attitude;i++) {
      mb_get_date(verbose,attitude_time_d[i],time_i);
      fprintf(stderr,"RPH: %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d %.3f %.3f\n",
        time_i[0],time_i[1],time_i[2],time_i[3],time_i[4],time_i[5],time_i[6],
        attitude_roll[i], attitude_pitch[i]);
    }
#endif

    for (int i = 0;i<n_sensordepth;i++) {
      mb_get_date(verbose,sensordepth_time_d[i],time_i);
      fprintf(stderr,"DEP: %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d %.3f\n",
        time_i[0],time_i[1],time_i[2],time_i[3],time_i[4],time_i[5],time_i[6],
        sensordepth_sensordepth[i]);
    }
  }

  /* deal with time latency corrections */
  if (verbose > 0) {
    fprintf(stderr, "\n-----------------------------------------------\n");
    fprintf(stderr, "Applying time latency corrections:\n");
  }

  /* position */
  if (n_nav > 0 && n_nav_alloc >= n_nav) {
    /* apply time latency correction called for in the platform file */
    if (sensor_position != nullptr && sensor_position->time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE) {
      if (verbose > 0) {
        if (sensor_position->time_latency_mode == MB_SENSOR_TIME_LATENCY_STATIC)
          fprintf(stderr,
                  "Applying time latency correction from platform model to %d position data using constant offset %f\n",
                  n_nav, sensor_position->time_latency_static);
        else
          fprintf(stderr,
                  "Applying time latency correction from platform model to %d position data using time-varying model\n",
                  n_nav);
      }
      mb_apply_time_latency(verbose, n_nav, nav_time_d, sensor_position->time_latency_mode,
                            sensor_position->time_latency_static, sensor_position->num_time_latency,
                            sensor_position->time_latency_time_d, sensor_position->time_latency_value, &error);
    }

    /* apply time latency correction called for on the command line */
    if ((time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE) && (time_latency_apply & MBPREPROCESS_TIME_LATENCY_APPLY_NAV)) {
      if (verbose > 0) {
        if (time_latency_mode == MB_SENSOR_TIME_LATENCY_STATIC)
          fprintf(stderr,
                  "Applying time latency correction from command line to %d position data using constant offset %f\n",
                  n_nav, time_latency_constant);
        else
          fprintf(stderr,
                  "Applying time latency correction from command line to %d position data using time-varying model\n",
                  n_nav);
      }
      mb_apply_time_latency(verbose, n_nav, nav_time_d, time_latency_mode, time_latency_constant, time_latency_num,
                            time_latency_time_d, time_latency_time_latency, &error);
    }
  }

  /* sensordepth */
  if (n_sensordepth > 0 && n_sensordepth_alloc >= n_sensordepth) {
    /* apply time latency correction called for in the platform file */
    if (sensor_depth != nullptr && sensor_depth->time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE) {
      if (verbose > 0) {
        if (sensor_depth->time_latency_mode == MB_SENSOR_TIME_LATENCY_STATIC)
          fprintf(
              stderr,
              "Applying time latency correction from platform model to %d sensordepth data using constant offset %f\n",
              n_sensordepth, sensor_depth->time_latency_static);
        else
          fprintf(
              stderr,
              "Applying time latency correction from platform model to %d sensordepth data using time-varying model\n",
              n_sensordepth);
      }
      mb_apply_time_latency(verbose, n_sensordepth, sensordepth_time_d, sensor_depth->time_latency_mode,
                            sensor_depth->time_latency_static, sensor_depth->num_time_latency,
                            sensor_depth->time_latency_time_d, sensor_depth->time_latency_value, &error);
    }

    /* apply time latency correction called for on the command line */
    if ((time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE) &&
        (time_latency_apply & MBPREPROCESS_TIME_LATENCY_APPLY_SENSORDEPTH)) {
      if (verbose > 0) {
        if (time_latency_mode == MB_SENSOR_TIME_LATENCY_STATIC)
          fprintf(
              stderr,
              "Applying time latency correction from command line to %d sensordepth data using constant offset %f\n",
              n_sensordepth, time_latency_constant);
        else
          fprintf(
              stderr,
              "Applying time latency correction from command line to %d sensordepth data using time-varying model\n",
              n_sensordepth);
      }
      mb_apply_time_latency(verbose, n_sensordepth, sensordepth_time_d, time_latency_mode, time_latency_constant,
                            time_latency_num, time_latency_time_d, time_latency_time_latency, &error);
    }
  }

  /* heading */
  if (n_heading > 0 && n_heading_alloc >= n_heading) {
    /* apply time latency correction called for in the platform file */
    if (sensor_heading != nullptr && sensor_heading->time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE) {
      if (verbose > 0) {
        if (sensor_heading->time_latency_mode == MB_SENSOR_TIME_LATENCY_STATIC)
          fprintf(stderr,
                  "Applying time latency correction from platform model to %d heading data using constant offset %f\n",
                  n_heading, sensor_heading->time_latency_static);
        else
          fprintf(stderr,
                  "Applying time latency correction from platform model to %d heading data using time-varying model\n",
                  n_heading);
      }
      mb_apply_time_latency(verbose, n_heading, heading_time_d, sensor_heading->time_latency_mode,
                            sensor_heading->time_latency_static, sensor_heading->num_time_latency,
                            sensor_heading->time_latency_time_d, sensor_heading->time_latency_value, &error);
    }

    /* apply time latency correction called for on the command line */
    if ((time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE) &&
        (time_latency_apply & MBPREPROCESS_TIME_LATENCY_APPLY_HEADING)) {
      if (verbose > 0) {
        if (time_latency_mode == MB_SENSOR_TIME_LATENCY_STATIC)
          fprintf(stderr,
                  "Applying time latency correction from command line to %d heading data using constant offset %f\n",
                  n_heading, time_latency_constant);
        else
          fprintf(stderr,
                  "Applying time latency correction from command line to %d heading data using time-varying model\n",
                  n_heading);
      }
      mb_apply_time_latency(verbose, n_heading, heading_time_d, time_latency_mode, time_latency_constant, time_latency_num,
                            time_latency_time_d, time_latency_time_latency, &error);
    }
  }

  /* altitude */
  if (n_altitude > 0 && n_altitude_alloc >= n_altitude) {
    /* apply time latency correction called for on the command line */
    if ((time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE) &&
        (time_latency_apply & MBPREPROCESS_TIME_LATENCY_APPLY_ALTITUDE)) {
      if (verbose > 0) {
        if (time_latency_mode == MB_SENSOR_TIME_LATENCY_STATIC)
          fprintf(stderr,
                  "Applying time latency correction from command line to %d altitude data using constant offset %f\n",
                  n_altitude, time_latency_constant);
        else
          fprintf(stderr,
                  "Applying time latency correction from command line to %d altitude data using time-varying model\n",
                  n_altitude);
      }
      mb_apply_time_latency(verbose, n_altitude, altitude_time_d, time_latency_mode, time_latency_constant,
                            time_latency_num, time_latency_time_d, time_latency_time_latency, &error);
    }
  }

  /* attitude */
  if (n_attitude > 0 && n_attitude_alloc >= n_attitude) {
    /* apply time latency correction called for in the platform file */
    if (sensor_rollpitch != nullptr && sensor_rollpitch->time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE) {
      if (verbose > 0) {
        if (sensor_rollpitch->time_latency_mode == MB_SENSOR_TIME_LATENCY_STATIC)
          fprintf(stderr,
                  "Applying time latency correction from platform model to %d attitude data using constant offset %f\n",
                  n_attitude, sensor_rollpitch->time_latency_static);
        else
          fprintf(stderr,
                  "Applying time latency correction from platform model to %d attitude data using time-varying model\n",
                  n_attitude);
      }
      mb_apply_time_latency(verbose, n_attitude, attitude_time_d, sensor_rollpitch->time_latency_mode,
                            sensor_rollpitch->time_latency_static, sensor_rollpitch->num_time_latency,
                            sensor_rollpitch->time_latency_time_d, sensor_rollpitch->time_latency_value, &error);
    }

    /* apply time latency correction called for on the command line */
    if ((time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE) &&
        (time_latency_apply & MBPREPROCESS_TIME_LATENCY_APPLY_ATTITUDE)) {
      if (verbose > 0) {
        if (time_latency_mode == MB_SENSOR_TIME_LATENCY_STATIC)
          fprintf(stderr,
                  "Applying time latency correction from command line to %d attitude data using constant offset %f\n",
                  n_attitude, time_latency_constant);
        else
          fprintf(stderr,
                  "Applying time latency correction from command line to %d attitude data using time-varying model\n",
                  n_attitude);
      }
      mb_apply_time_latency(verbose, n_attitude, attitude_time_d, time_latency_mode, time_latency_constant,
                            time_latency_num, time_latency_time_d, time_latency_time_latency, &error);
    }

  }

  /*-------------------------------------------------------------------*/

  /* deal with filtering */
  if (verbose > 0) {
    fprintf(stderr, "\n-----------------------------------------------\n");
    fprintf(stderr, "Applying time domain filtering:\n");
  }

  /* filter position */
  if ((filter_apply & MBPREPROCESS_TIME_LATENCY_APPLY_NAV) && n_nav > 0 && n_nav_alloc >= n_nav) {
    if (verbose > 0)
      fprintf(stderr, "Applying %f second Gaussian filter to %d position data\n", filter_length, n_nav);
    /* longitudes on both sides of 180 degrees are filtered like headings on both sides of north */
    mb_apply_time_filter_heading(verbose, n_nav, nav_time_d, nav_navlon, filter_length, &error);
    for (int i = 0; i < n_nav; i++)
      if (nav_navlon[i] > 180.0)
        nav_navlon[i] -= 360.0;
    mb_apply_time_filter(verbose, n_nav, nav_time_d, nav_navlat, filter_length, &error);
  }

  /* filter sensordepth */
  if ((filter_apply & MBPREPROCESS_TIME_LATENCY_APPLY_SENSORDEPTH) && n_sensordepth > 0 &&
      n_sensordepth_alloc >= n_sensordepth) {
    if (verbose > 0)
      fprintf(stderr, "Applying %f second Gaussian filter to %d sensordepth data\n", filter_length, n_sensordepth);
    mb_apply_time_filter(verbose, n_sensordepth, sensordepth_time_d, sensordepth_sensordepth, filter_length, &error);
  }

  /* heading */
  if ((filter_apply & MBPREPROCESS_TIME_LATENCY_APPLY_HEADING) && n_heading > 0 && n_heading_alloc >= n_heading) {
    if (verbose > 0)
      fprintf(stderr, "Applying %f second Gaussian filter to %d heading data\n", filter_length, n_heading);
    mb_apply_time_filter_heading(verbose, n_heading, heading_time_d, heading_heading, filter_length, &error);
  }

  /* altitude */
  if ((filter_apply & MBPREPROCESS_TIME_LATENCY_APPLY_ALTITUDE) && n_altitude > 0 && n_altitude_alloc >= n_altitude) {
    if (verbose > 0)
      fprintf(stderr, "Applying %f second Gaussian filter to %d altitude data\n", filter_length, n_altitude);
    mb_apply_time_filter(verbose, n_altitude, altitude_time_d, altitude_altitude, filter_length, &error);
  }

  /* attitude */
  if ((filter_apply & MBPREPROCESS_TIME_LATENCY_APPLY_ATTITUDE) && n_attitude > 0 && n_attitude_alloc >= n_attitude) {
    if (verbose > 0)
      fprintf(stderr, "Applying %f second Gaussian filter to %d attitude data\n", filter_length, n_attitude);
    mb_apply_time_filter(verbose, n_attitude, attitude_time_d, attitude_roll, filter_length, &error);
    mb_apply_time_filter(verbose, n_attitude, attitude_time_d, attitude_pitch, filter_length, &error);
    mb_apply_time_filter(verbose, n_attitude, attitude_time_d, attitude_heave, filter_length, &error);
  }

  if (verbose > 0) {
    fprintf(stderr, "-----------------------------------------------\n");
  }


  /*-------------------------------------------------------------------*/

  /* deal with flipping the sign of heading */
  bool flipsign_heading = false;
  if (n_heading_alloc >= n_heading) {
  	if (sensor_heading != nullptr && sensor_heading->heading_flipsign_heading)
  		flipsign_heading = true;
		if (verbose > 0 && flipsign_heading) {
			fprintf(stderr, "\n-----------------------------------------------\n");
			if (flipsign_heading)
				fprintf(stderr, "Flipping sign of heading\n");
		}

		/* heading */
		if (flipsign_heading) {
			for (int i = 0;i<n_heading;i++) {
				heading_heading[i] = -heading_heading[i];
			}
		}

		/* the platform functions would flip the merged values again */
		if (sensor_heading != nullptr && n_heading > 0)
			sensor_heading->heading_flipsign_heading = false;
	}

  /* deal with flipping the sign of roll and/or pitch */
  bool flipsign_roll = false;
  bool flipsign_pitch = false;
  if (n_attitude_alloc >= n_attitude) {
  	if (kluge_flipsign_roll)
  		flipsign_roll = true;
  	if (kluge_flipsign_pitch)
  		flipsign_pitch = true;
  	if (sensor_rollpitch != nullptr && sensor_rollpitch->attitude_flipsign_roll)
  		flipsign_roll = true;
  	if (sensor_rollpitch != nullptr && sensor_rollpitch->attitude_flipsign_pitch)
  		flipsign_pitch = true;
		if (verbose > 0) {
			fprintf(stderr, "\n-----------------------------------------------\n");
			if (flipsign_roll)
				fprintf(stderr, "Roll sign flipped\n");
			else
				fprintf(stderr, "Roll sign unchanged\n");
			if (flipsign_pitch)
				fprintf(stderr, "Pitch sign flipped\n");
			else
				fprintf(stderr, "Pitch sign unchanged\n");
		}

		/* roll */
		if (flipsign_roll) {
			for (int i = 0;i<n_attitude;i++) {
				attitude_roll[i] = -attitude_roll[i];
			}
		}

		/* pitch */
		if (flipsign_pitch) {
			for (int i = 0;i<n_attitude;i++) {
				attitude_pitch[i] = -attitude_pitch[i];
			}
		}

		/* the platform functions would flip the merged values again */
		if (sensor_rollpitch != nullptr && n_attitude > 0) {
			sensor_rollpitch->attitude_flipsign_roll = false;
			sensor_rollpitch->attitude_flipsign_pitch = false;
		}
	}

	if (verbose > 0) {
	  fprintf(stderr, "-----------------------------------------------\n");
	}

  /* The soundings of kmall data move with the sonar if the user has given, chosen or changed its
      depth, or anything else that this depth follows from if there is a depth sensor: the
      attitude, the platform model, or the times of these data or of the pings. */
  const bool move_soundings = use_platform_file || sensordepth_sensor >= 0 || attitude_sensor >= 0 || target_sensor >= 0
                              || sensordepth_mode_option != MBPREPROCESS_MERGE_OFF
                              || attitude_mode_option != MBPREPROCESS_MERGE_OFF
                              || (filter_apply & (MBPREPROCESS_TIME_LATENCY_APPLY_SENSORDEPTH
                                                  | MBPREPROCESS_TIME_LATENCY_APPLY_ATTITUDE))
                              || (time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE
                                  && (time_latency_apply
                                      & (MBPREPROCESS_TIME_LATENCY_APPLY_SENSORDEPTH | MBPREPROCESS_TIME_LATENCY_APPLY_ATTITUDE
                                         | MBPREPROCESS_TIME_LATENCY_APPLY_SURVEY)));

  /* The sonar depth logged in kmall data contains the heave, roll and pitch that the sonar used.
      Those of the attitude data replace them if the user has given, chosen or changed these data or
      the times of the pings, but not if the survey data must not change. Data without heave (zero
      throughout) replace only roll and pitch. */
  const bool replace_heave = !preprocess_pars.no_change_survey
                             && (zero_heave || attitude_mode_option != MBPREPROCESS_MERGE_OFF
                                 || (filter_apply & MBPREPROCESS_TIME_LATENCY_APPLY_ATTITUDE)
                                 || (time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE
                                     && (time_latency_apply
                                         & (MBPREPROCESS_TIME_LATENCY_APPLY_ATTITUDE | MBPREPROCESS_TIME_LATENCY_APPLY_SURVEY)))
                                 || (sensor_rollpitch != nullptr
                                     && sensor_rollpitch->time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE)
                                 || (sensor_target != nullptr
                                     && sensor_target->time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE));
  const bool heave_missing = !zero_heave
                             && std::all_of(attitude_heave, attitude_heave + n_attitude, [](double value) { return value == 0.0; });

  /*-------------------------------------------------------------------*/

  /* Do second pass through the data reading everything,
      correcting survey data, and outputting everything */

  /* zero file count records */
  int n_rf_data = 0;
  int n_rf_comment = 0;
  int n_rf_nav = 0;
  int n_rf_nav1 = 0;
  int n_rf_nav2 = 0;
  int n_rf_nav3 = 0;
  int n_rf_att = 0;
  int n_rf_att1 = 0;
  int n_rf_att2 = 0;
  int n_rf_att3 = 0;
  int n_rf_dup_timestamp = 0;
  int n_rf_data_missing = 0;
  int n_rf_attitude_missing = 0;
  int n_rf_attitude_unknown = 0;
  int n_rf_attitude_coarse = 0;
  int n_rf_delayed_heave_missing = 0;
  double attitude_missing_max = 0.0;
  int n_rf_data_uncovered = 0;
  double data_uncovered_max = 0.0;
  outside_records nav_outside;
  outside_records sensordepth_outside;
  outside_records heading_outside;
  outside_records attitude_outside;
  outside_records soundspeed_outside;
  const double nav_gap_limit = outside_records::gap_limit(nav_time_d, n_nav);
  const double sensordepth_gap_limit = outside_records::gap_limit(sensordepth_time_d, n_sensordepth);
  const double heading_gap_limit = outside_records::gap_limit(heading_time_d, n_heading);
  const double attitude_gap_limit = outside_records::gap_limit(attitude_time_d, n_attitude);
  const double soundspeed_gap_limit = outside_records::gap_limit(soundspeed_time_d, n_soundspeed);
  n_rt_data = 0;
  n_rt_comment = 0;
  n_rt_nav = 0;
  n_rt_nav1 = 0;
  n_rt_nav2 = 0;
  n_rt_nav3 = 0;
  n_rt_att = 0;
  n_rt_att1 = 0;
  n_rt_att2 = 0;
  n_rt_att3 = 0;
  n_rt_files = 0;
  n_rt_dup_timestamp = 0;
  n_rt_data_missing = 0;

  int n_wf_data = 0;
  int n_wf_comment = 0;
  int n_wf_nav = 0;
  int n_wf_nav1 = 0;
  int n_wf_nav2 = 0;
  int n_wf_nav3 = 0;
  int n_wf_att = 0;
  int n_wf_att1 = 0;
  int n_wf_att2 = 0;
  int n_wf_att3 = 0;
  n_wt_data = 0;
  n_wt_comment = 0;
  n_wt_nav = 0;
  n_wt_nav1 = 0;
  n_wt_nav2 = 0;
  n_wt_nav3 = 0;
  n_wt_att = 0;
  n_wt_att1 = 0;
  n_wt_att2 = 0;
  n_wt_att3 = 0;
  n_wt_files = 0;

  /* if requested to output integrated nav for all survey sensors, open files - a file opened for
      the platform model of one input file is continued with those of the next ones */
  std::map<std::string, FILE *> sensor_fnv_files;
  auto open_sensor_fnv_files = [&]() {
    if (verbose > 0)
      fprintf(stderr, "\nOutputting fnv files for survey sensors\n");
    for (isensor = 0; isensor < platform->num_sensors; isensor++) {
      //if (platform->sensors[isensor].capability2 != 0) {
        if (verbose > 0)
          fprintf(stderr, "Outputting sensor %d with capability %d\n", isensor, platform->sensors[isensor].capability2);
        for (ioffset = 0; ioffset < platform->sensors[isensor].num_offsets; ioffset++) {
          mb_path fnvfile = "";
          snprintf(fnvfile, sizeof(fnvfile), "sensor_%2.2d_%2.2d_%2.2d.fnv", isensor, ioffset, platform->sensors[isensor].type);
          if (verbose > 0)
            fprintf(stderr, "Outputting sensor %d offset %d in fnv file:%s\n", isensor, ioffset, fnvfile);
          FILE *&ofp = sensor_fnv_files[fnvfile];
          if (ofp == nullptr && (ofp = fopen(fnvfile, "wb")) == nullptr) {
            fprintf(stderr, "\nUnable to open sensor fnv data file <%s> for writing\n", fnvfile);
            fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
            exit(MB_ERROR_OPEN_FAIL);
          }
          platform->sensors[isensor].offsets[ioffset].ofp = ofp;
        }
      //}
    }
  };
  if (output_sensor_fnv && platform != nullptr)
    open_sensor_fnv_files();

  /* numbers of merged data - a file only gets those for which it has a source */
  const int n_nav_all = n_nav;
  const int n_sensordepth_all = n_sensordepth;
  const int n_heading_all = n_heading;
  const int n_attitude_all = n_attitude;

  /* without a platform file the platform model of each kmall file is taken from the file itself */
  const int target_sensor_option = target_sensor;
  std::vector<double> platform_values_prior;
  std::vector<double> platform_values_installed;
  bool platform_arrays_checked = false;
  bool platform_depth_checked = false;

  /* open file list */
  if (read_datalist) {
    const int look_processed = MB_DATALIST_LOOK_UNSET;
    if (mb_datalist_open(verbose, &datalist, read_file, look_processed, &error) != MB_SUCCESS) {
      fprintf(stderr, "\nUnable to open data list file: %s\n", read_file);
      fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
      exit(MB_ERROR_OPEN_FAIL);
    }
    read_data = mb_datalist_read(verbose, datalist, ifile, dfile, &iformat, &file_weight, &error) == MB_SUCCESS;
  } else {
    // else copy single filename to be read
    strcpy(ifile, read_file);
    iformat = format;
    read_data = true;
  }

  /* loop over all files to be read */
  while (read_data) {
    int sensorhead = 0;
    int sensortype = 0;

    /* get output format - in some cases this may be a
     * different, generally extended format
     * more suitable for processing than the original */
    if (iformat == MBF_EMOLDRAW || iformat == MBF_EM12IFRM || iformat == MBF_EM12DARW || iformat == MBF_EM300RAW ||
        iformat == MBF_EM300MBA)
      oformat = MBF_EM300MBA;
    else if (iformat == MBF_EM710RAW || iformat == MBF_EM710MBA)
      oformat = MBF_EM710MBA;
    else if (iformat == MBF_IMAGE83P)
      oformat = MBF_IMAGEMBA;
    else if (iformat == MBF_3DWISSLR)
      oformat = MBF_3DWISSLP;
    else if (iformat == MBF_R2SONICR)
      oformat = MBF_R2SONICP;
    else if (iformat == MBF_OICGEODA)
      oformat = MBF_OICMBARI;
    else if (iformat == MBF_SB2100RW)
      oformat = MBF_SB2100B2;
    else
      oformat = iformat;

    /* figure out the output file name */
    status = mb_get_format(verbose, ifile, fileroot, &testformat, &error);
    snprintf(ofile, sizeof(ofile), "%s.mb%d", fileroot, oformat);
    if (strcmp(ifile, ofile) == 0)
      snprintf(ofile, sizeof(ofile), "%sr.mb%d", fileroot, oformat);

    /* if a different output directory was set by user, reset file path */
    if (output_directory_set) {
      char filenameptr_buf[MB_PATH_MAXLINE];
      const char *filenameptr = strrchr(ofile, '/');
      filenameptr = (filenameptr != nullptr) ? filenameptr + 1 : ofile;
      snprintf(filenameptr_buf, sizeof(filenameptr_buf), "%s", filenameptr);
      const size_t dirlen = strlen(output_directory);
      if (dirlen > 0 && output_directory[dirlen - 1] == '/')
        snprintf(ofile, sizeof(ofile), "%s%s", output_directory, filenameptr_buf);
      else
        snprintf(ofile, sizeof(ofile), "%s/%s", output_directory, filenameptr_buf);
    }

    /* Figure out if the file should be preprocessed - don't if it looks like
      the file was previously preprocessed and looks up to date  AND the
      appropriate request has been made */
    bool proceed = true;
    if (skip_existing) {
      if (stat(ifile, &file_status) == 0 && (file_status.st_mode & S_IFMT) != S_IFDIR) {
        input_modtime = file_status.st_mtime;
        input_size = file_status.st_size;
      }
      else {
        input_modtime = 0;
        input_size = 0;
      }
      if (stat(ofile, &file_status) == 0 && (file_status.st_mode & S_IFMT) != S_IFDIR) {
        output_modtime = file_status.st_mtime;
        output_size = file_status.st_size;
      }
      else {
        output_modtime = 0;
        output_size = 0;
      }
      if (output_modtime > input_modtime && output_size > input_size) {
        proceed = false;
      }
    }

    /* skip redo if requested and relevant */
    if (!proceed) {
      if (verbose > 0)
        fprintf(stderr, "\nPass 2: Skipping input file:  %s %d\n", ifile, iformat);
    }

    /* preprocess the input file */
    else {
      if (verbose > 0)
        fprintf(stderr, "\nPass 2: Opening input file:  %s %d\n", ifile, iformat);

      /* only use the ancillary data for which this file has a source */
      n_nav = sources[ifile].no_nav ? 0 : n_nav_all;
      n_sensordepth = sources[ifile].no_sensordepth ? 0 : n_sensordepth_all;
      n_heading = sources[ifile].no_heading ? 0 : n_heading_all;
      n_attitude = sources[ifile].no_attitude ? 0 : n_attitude_all;
      preprocess_pars.recalculate_bathymetry = recalculate_bathymetry_option || sources[ifile].recalculate_bathymetry;
      preprocess_pars.keep_positions = sources[ifile].keep_positions;

      /* the platform model of the file before does not apply to this one */
      if (!use_platform_file) {
        if (platform != nullptr)
          mb_platform_deall(verbose, (void **)&platform, &error);
        platform = nullptr;
        sensor_position = nullptr;
        sensor_depth = nullptr;
        sensor_heading = nullptr;
        sensor_rollpitch = nullptr;
        sensor_target = nullptr;
        target_sensor = target_sensor_option;
      }

      /* Without a depth sensor in the platform file the depth of the sonar stays that of the data. Kongsberg sonars
          of ships log the depth of the sonar itself, but other data may have the depth of another sensor, or none. */
      else if (platform->source_depth < 0 && target_sensor >= 0 && !platform_depth_checked
               && (iformat != MBF_KEMKMALL || n_sensordepth > 0) && iformat != MBF_EM300RAW
               && iformat != MBF_EM300MBA && iformat != MBF_EM710RAW && iformat != MBF_EM710MBA) {
        platform_depth_checked = true;
        fprintf(stderr, "\nWarning: no sensor of the platform is marked as the source of the depth (SOURCE_DEPTH):\n"
                        "the offsets of the sonar are used for its position, but not for its depth.\n");
      }

      /* initialize reading the input file */
      if (mb_read_init(verbose, ifile, iformat, pings, lonflip, bounds, btime_i, etime_i, speedmin, timegap,
                     &imbio_ptr, &btime_d, &etime_d, &beams_bath, &beams_amp, &pixels_ss, &error) != MB_SUCCESS) {
        char *message;
        mb_error(verbose, error, &message);
        fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
        fprintf(stderr, "\nMBIO Error returned from function <mb_read_init>:\n%s\n", message);
        fprintf(stderr, "\nMultibeam File <%s> not initialized for reading\n", ifile);
        fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
        exit(error);
      }

      /* call preprocess function with pars settings before reading any data
          - for some formats this can set special read behavior
          - passing store_ptr == NULL indicates this is the pre-reading call
          - if this format has no preprocess function of its own then this
            call does nothing - reset the error on any failure */
      if (mb_preprocess(verbose, imbio_ptr, NULL, NULL, (void *)&preprocess_pars, &error) == MB_FAILURE) {
        status = MB_SUCCESS;
        error = MB_ERROR_NO_ERROR;
      }

      if (verbose > 0)
        fprintf(stderr, "Pass 2: Opening output file: %s %d\n", ofile, oformat);

      /* initialize writing the output swath file */
      if (mb_write_init(verbose, ofile, oformat, &ombio_ptr, &obeams_bath, &obeams_amp, &opixels_ss, &error) !=
        MB_SUCCESS) {
        char *message;
        mb_error(verbose, error, &message);
        fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
        fprintf(stderr, "\nMBIO Error returned from function <mb_write_init>:\n%s\n", message);
        fprintf(stderr, "\nMultibeam File <%s> not initialized for writing\n", ofile);
        fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
        exit(error);
      }

      /* data from the old Simrad formats (51, 53, 54: mbsys_simrad) are written
         in format 57 (MBF_EM300MBA: mbsys_simrad2), so each record must be
         translated into the output store before writing */
      struct mb_io_struct *omb_io_ptr = (struct mb_io_struct *)ombio_ptr;
      const bool translate_simrad_to_simrad2 =
        ((struct mb_io_struct *)imbio_ptr)->system == MB_SYS_SIMRAD && omb_io_ptr->system == MB_SYS_SIMRAD2;

      /* initialize writing the output fast bathymetry *fbt file */
      bool make_fbt = false;
      void *fmbio_ptr = nullptr;
      void *fstore_ptr = nullptr;
      struct mb_io_struct *fmb_io_ptr = nullptr;
      struct mbsys_ldeoih_struct *fstore = nullptr;
      if (mb_should_make_fbt(verbose, oformat)) {
        char fbtfile[MB_PATH_MAXLINE+100];

        snprintf(fbtfile, sizeof(fbtfile), "%s.fbt", ofile);
        int fbeams_bath = 0;
        int fbeams_amp = 0;
        int fpixels_ss = 0;
        if (mb_write_init(verbose, fbtfile, MBF_MBLDEOIH,
                          &fmbio_ptr, &fbeams_bath, &fbeams_amp, &fpixels_ss,
                          &error) != MB_SUCCESS) {
          char *message = nullptr;
          mb_error(verbose, error, &message);
          fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
          fprintf(stderr, "\nMBIO Error returned from function <mb_write_init>:\n%s\n", message);
          fprintf(stderr, "\nMultibeam File <%s> not initialized for writing\n", ofile);
          fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
          exit(error);
        }
        fmb_io_ptr = (struct mb_io_struct *)fmbio_ptr;
        fstore = (struct mbsys_ldeoih_struct *) fmb_io_ptr->store_data;
        fstore_ptr = (void *) fstore;
        make_fbt = true;
      }

      /* initialize writing the output fast navigation *.fnv file */
      bool make_fnv = false;
      FILE *nfp = nullptr;
      if (mb_should_make_fnv(verbose, oformat)) {
        char fnvfile[MB_PATH_MAXLINE+100];
        snprintf(fnvfile, sizeof(fnvfile), "%s.fnv", ofile);
        if ((nfp = fopen(fnvfile, "w")) == nullptr) {
            fprintf(stderr, "\nUnable to open output *.fnv file <%s> for reading\n",
            fnvfile);
            fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
            exit(MB_ERROR_OPEN_FAIL);
        }
        make_fnv = true;
        fprintf(nfp,  "## <yyyy mm dd hh mm ss.ssssss> <epoch seconds> "
                      "<longitude (deg)> <latitude (deg)> <heading (deg)> <speed (km/hr)> "
                      "<draft (m)> <roll (deg)> <pitch (deg)> <heave (m)> <portlon (deg)> "
                      "<portlat (deg)> <stbdlon (deg)> <stbdlat (deg)>\n");
      }

      /* initialize bounds that will be used in call to mbinfo to generate the *.inf file */
      bool mask_bounds_init = false;
      double mask_bounds[4] = {0.0, 0.0, 0.0, 0.0};

      beamflag = nullptr;
      bath = nullptr;
      amp = nullptr;
      bathacrosstrack = nullptr;
      bathalongtrack = nullptr;
      ss = nullptr;
      ssacrosstrack = nullptr;
      ssalongtrack = nullptr;
      if (error == MB_ERROR_NO_ERROR)
        status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_BATHYMETRY, sizeof(char), (void **)&beamflag, &error);
      if (error == MB_ERROR_NO_ERROR)
        status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_BATHYMETRY, sizeof(double), (void **)&bath, &error);
      if (error == MB_ERROR_NO_ERROR)
        status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_AMPLITUDE, sizeof(double), (void **)&amp, &error);
      if (error == MB_ERROR_NO_ERROR)
        status =
          mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_BATHYMETRY, sizeof(double), (void **)&bathacrosstrack, &error);
      if (error == MB_ERROR_NO_ERROR)
        status =
          mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_BATHYMETRY, sizeof(double), (void **)&bathalongtrack, &error);
      if (error == MB_ERROR_NO_ERROR)
        status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_SIDESCAN, sizeof(double), (void **)&ss, &error);
      if (error == MB_ERROR_NO_ERROR)
        status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_SIDESCAN, sizeof(double), (void **)&ssacrosstrack, &error);
      if (error == MB_ERROR_NO_ERROR)
        status = mb_register_array(verbose, imbio_ptr, MB_MEM_TYPE_SIDESCAN, sizeof(double), (void **)&ssalongtrack, &error);

      /* these arrays are also used to extract records from the output file
         (e.g. format 57 with up to 256 beams written from format 51 with
         121 beams), so make sure they are large enough for the output format */
      if (error == MB_ERROR_NO_ERROR)
        status = mb_update_arrays(verbose, imbio_ptr, obeams_bath, obeams_amp, opixels_ss, &error);

      /* if error initializing memory then quit */
      if (error != MB_ERROR_NO_ERROR) {
        char *message;
        mb_error(verbose, error, &message);
        fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
        fprintf(stderr, "\nMBIO Error allocating data arrays:\n%s\n", message);
        fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
        exit(error);
      }

      /* delete old synchronous and synchronous files */
      snprintf(afile, sizeof(afile), "%s.ata", ofile);
      if (stat(afile, &file_status) == 0 && (file_status.st_mode & S_IFMT) != S_IFDIR) {
        if (verbose > 0)
          fprintf(stderr, "Deleting old ancillary file %s\n", afile);
        remove(afile);
      }
      snprintf(afile, sizeof(afile), "%s.ath", ofile);
      if (stat(afile, &file_status) == 0 && (file_status.st_mode & S_IFMT) != S_IFDIR) {
        if (verbose > 0)
          fprintf(stderr, "Deleting old ancillary file %s\n", afile);
        remove(afile);
      }
      snprintf(afile, sizeof(afile), "%s.ats", ofile);
      if (stat(afile, &file_status) == 0 && (file_status.st_mode & S_IFMT) != S_IFDIR) {
        if (verbose > 0)
          fprintf(stderr, "Deleting old ancillary file %s\n", afile);
        remove(afile);
      }
      snprintf(afile, sizeof(afile), "%s.sta", ofile);
      if (stat(afile, &file_status) == 0 && (file_status.st_mode & S_IFMT) != S_IFDIR) {
        if (verbose > 0)
          fprintf(stderr, "Deleting old ancillary file %s\n", afile);
        remove(afile);
      }
      snprintf(afile, sizeof(afile), "%s.baa", ofile);
      if (stat(afile, &file_status) == 0 && (file_status.st_mode & S_IFMT) != S_IFDIR) {
        if (verbose > 0)
          fprintf(stderr, "Deleting old ancillary file %s\n", afile);
        remove(afile);
      }
      snprintf(afile, sizeof(afile), "%s.bah", ofile);
      if (stat(afile, &file_status) == 0 && (file_status.st_mode & S_IFMT) != S_IFDIR) {
        if (verbose > 0)
          fprintf(stderr, "Deleting old ancillary file %s\n", afile);
        remove(afile);
      }
      snprintf(afile, sizeof(afile), "%s.bas", ofile);
      if (stat(afile, &file_status) == 0 && (file_status.st_mode & S_IFMT) != S_IFDIR) {
        if (verbose > 0)
          fprintf(stderr, "Deleting old ancillary file %s\n", afile);
        remove(afile);
      }
      snprintf(afile, sizeof(afile), "%s.bsa", ofile);
      if (stat(afile, &file_status) == 0 && (file_status.st_mode & S_IFMT) != S_IFDIR) {
        if (verbose > 0)
          fprintf(stderr, "Deleting old ancillary file %s\n", afile);
        remove(afile);
      }

      /* open synchronous attitude file */
      snprintf(afile, sizeof(afile), "%s.bsa", ofile);
      if ((afp = fopen(afile, "wb")) == nullptr) {
        fprintf(stderr, "\nUnable to open synchronous attitude data file <%s> for writing\n", afile);
        fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
        exit(MB_ERROR_OPEN_FAIL);
      }

      /* zero file count records */
      n_rf_data = 0;
      n_rf_comment = 0;
      n_rf_nav = 0;
      n_rf_nav1 = 0;
      n_rf_nav2 = 0;
      n_rf_nav3 = 0;
      n_rf_att = 0;
      n_rf_att1 = 0;
      n_rf_att2 = 0;
      n_rf_att3 = 0;
	    n_rf_dup_timestamp = 0;
      n_rf_data_missing = 0;
      n_rf_attitude_missing = 0;
      n_rf_attitude_unknown = 0;
      n_rf_attitude_coarse = 0;
      n_rf_delayed_heave_missing = 0;
      attitude_missing_max = 0.0;
      n_rf_data_uncovered = 0;
      data_uncovered_max = 0.0;
      nav_outside = outside_records();
      sensordepth_outside = outside_records();
      heading_outside = outside_records();
      attitude_outside = outside_records();
      soundspeed_outside = outside_records();
      n_wf_data = 0;
      n_wf_comment = 0;
      n_wf_nav = 0;
      n_wf_nav1 = 0;
      n_wf_nav2 = 0;
      n_wf_nav3 = 0;
      n_wf_att = 0;
      n_wf_att1 = 0;
      n_wf_att2 = 0;
      n_wf_att3 = 0;
      start_time_d = -1.0;
      end_time_d = -1.0;

      if (kluge_fix_wissl_timestamps)
        kluge_fix_wissl_timestamps_setup2 = false;

      double last_survey_time_d[MB_SUBSENSOR_NUM_MAX];
      memset(last_survey_time_d, 0, MB_SUBSENSOR_NUM_MAX * sizeof(double));
      double time_prior_d = 0.0;

      /* ------------------------------- */
      /* write comments to output file   */

      /* ------------------------------- */
      /* start read+process,+output loop */
      while (error <= MB_ERROR_NO_ERROR) {
        /* reset error */
        status = MB_SUCCESS;
        error = MB_ERROR_NO_ERROR;
        bool output_ok = true;

        /* read next data record */
        status = mb_get_all(verbose, imbio_ptr, &istore_ptr, &kind, time_i, &time_d, &navlon_org, &navlat_org, &speed_org,
                  &heading_org, &distance, &altitude_org, &sensordepth_org, &beams_bath, &beams_amp, &pixels_ss,
                  beamflag, bath, amp, bathacrosstrack, bathalongtrack, ss, ssacrosstrack, ssalongtrack, comment,
                  &error);

        /* the old Simrad formats hold one transducer depth for all pings: keep it, because mb_preprocess() puts
           that of the ping in its place */
        struct mbsys_simrad_struct *simrad_store =
            translate_simrad_to_simrad2 ? static_cast<mbsys_simrad_struct *>(istore_ptr) : nullptr;
        const double em12_td = simrad_store != nullptr ? simrad_store->em12_td : 0.0;
        const double em100_td = simrad_store != nullptr ? simrad_store->em100_td : 0.0;
        const double em1000_td = simrad_store != nullptr ? simrad_store->em1000_td : 0.0;

        /* some nonfatal errors do not matter */
        if (error < MB_ERROR_NO_ERROR && error > MB_ERROR_UNINTELLIGIBLE) {
          error = MB_ERROR_NO_ERROR;
          status = MB_SUCCESS;
        }

        /* If no platform file was specified, kmall data carry the installation parameters
           in the #IIP datagram that starts each file, so extract the platform model of
           this file from it. */
        if (status == MB_SUCCESS && kind == MB_DATA_INSTALLATION && platform == nullptr && !use_platform_file
            && iformat == MBF_KEMKMALL) {
          int platform_kind = kind;
          int platform_error = MB_ERROR_NO_ERROR;
          if (mb_extract_platform(verbose, imbio_ptr, istore_ptr, &platform_kind, (void **)&platform,
                                  &platform_error) == MB_SUCCESS && platform != nullptr) {
            platform_values_installed = mbpreprocess_platform_values(platform);

            /* the model uses the angular offsets of the active motion system - if the user has
               chosen the system, use those of the sensor of that one */
            const auto set_motion_sensor = [&](merge_t mode_option, int async_kind, int *source) {
              const int sensor = async_kind == MB_DATA_NAV1   ? platform->source_rollpitch1
                                 : async_kind == MB_DATA_NAV2 ? platform->source_rollpitch2
                                                              : -1;
              if (mode_option == MBPREPROCESS_MERGE_ASYNC && sensor >= 0)
                *source = sensor;
            };
            set_motion_sensor(heading_mode_option, heading_async, &platform->source_heading);
            set_motion_sensor(attitude_mode_option, attitude_async, &platform->source_rollpitch);
            set_motion_sensor(attitude_mode_option, attitude_async, &platform->source_heave);
            apply_platform_sources();
            const std::vector<double> platform_values = mbpreprocess_platform_values(platform);
            if (platform_values != platform_values_prior)
              fprintf(stderr, "Platform model extracted from the installation datagram of %s\n", ifile);
            platform_values_prior = platform_values;
            if (output_sensor_fnv)
              open_sensor_fnv_files();
          }
          else if (platform != nullptr) {
            mb_platform_deall(verbose, (void **)&platform, &platform_error);
            platform = nullptr;
          }
        }

        /* the installation parameters at the start of the file are used for all of it: say so if a later
           #IIP datagram has other ones */
        else if (status == MB_SUCCESS && kind == MB_DATA_INSTALLATION && platform != nullptr && !use_platform_file
            && iformat == MBF_KEMKMALL) {
          struct mb_platform_struct *later_platform = nullptr;
          int platform_kind = kind;
          int platform_error = MB_ERROR_NO_ERROR;
          if (mb_extract_platform(verbose, imbio_ptr, istore_ptr, &platform_kind, (void **)&later_platform,
                                  &platform_error) == MB_SUCCESS && later_platform != nullptr) {
            const std::vector<double> platform_values = mbpreprocess_platform_values(later_platform);
            if (platform_values != platform_values_installed) {
              const int *later_time_i = static_cast<mbsys_kmbes_struct *>(istore_ptr)->time_i;
              fprintf(stderr, "\nWarning: the installation parameters in %s change at\n"
                      "%4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d. Those at the start of the file are used for all of its data.\n",
                      ifile, later_time_i[0], later_time_i[1], later_time_i[2], later_time_i[3], later_time_i[4],
                      later_time_i[5], later_time_i[6]);
              platform_values_installed = platform_values;
            }
          }
          if (later_platform != nullptr)
            mb_platform_deall(verbose, (void **)&later_platform, &platform_error);
        }

        /* The offsets of the sonar in a platform file are those of its transmit and receive arrays. Say so
           if there is only one set, but the arrays of this sonar are not at the same place. */
        if (status == MB_SUCCESS && kind == MB_DATA_INSTALLATION && use_platform_file && !platform_arrays_checked
            && iformat == MBF_KEMKMALL && target_sensor >= 0 && platform->sensors[target_sensor].num_offsets == 1) {
          struct mb_platform_struct *file_platform = nullptr;
          int platform_kind = kind;
          int platform_error = MB_ERROR_NO_ERROR;
          if (mb_extract_platform(verbose, imbio_ptr, istore_ptr, &platform_kind, (void **)&file_platform,
                                  &platform_error) == MB_SUCCESS && file_platform != nullptr
              && file_platform->source_bathymetry >= 0
              && file_platform->sensors[file_platform->source_bathymetry].num_offsets > 1) {
            platform_arrays_checked = true;
            const struct mb_sensor_offset_struct *array = file_platform->sensors[file_platform->source_bathymetry].offsets;
            const double dx = array[1].position_offset_x - array[0].position_offset_x;
            const double dy = array[1].position_offset_y - array[0].position_offset_y;
            const double dz = array[1].position_offset_z - array[0].position_offset_z;
            if (dx != 0.0 || dy != 0.0 || dz != 0.0)
              fprintf(stderr, "\nWarning: the platform file has only one set of offsets for the sonar, which is used for the\n"
                      "transmit and the receive array, but the installation datagram of %s has the\n"
                      "receive array %.3f m from the transmit array. Give the sonar two sets of offsets, the first\n"
                      "for the transmit array, or let mbmakeplatform take them from this file (--swath)\n", ifile,
                      sqrt(dx * dx + dy * dy + dz * dz));
          }
          if (file_platform != nullptr)
            mb_platform_deall(verbose, (void **)&file_platform, &platform_error);
        }

        /* obtain sensorhead and sensortype */
        int sensorhead = 0;
        int sensortype = 0;
        if (error == MB_ERROR_NO_ERROR && kind == MB_DATA_DATA) {
          int sensorhead_error = MB_ERROR_NO_ERROR;
          mb_sensorhead(verbose, imbio_ptr, istore_ptr, &sensorhead, &sensorhead_error);
          mb_sonartype(verbose, imbio_ptr, istore_ptr, &sensortype, &sensorhead_error);
        }

        /* count records */
        if (kind == MB_DATA_DATA) {
          if (n_rf_data == 0)
            start_time_d = time_d;
          end_time_d = time_d;
          n_rf_data++;
          n_rt_data++;
        }
        else if (kind == MB_DATA_COMMENT) {
          n_rf_comment++;
          n_rt_comment++;
        }
        else if (kind == MB_DATA_NAV) {
          n_rf_nav++;
          n_rt_nav++;
        }
        else if (kind == MB_DATA_NAV1) {
          n_rf_nav1++;
          n_rt_nav1++;
        }
        else if (kind == MB_DATA_NAV2) {
          n_rf_nav2++;
          n_rt_nav2++;
        }
        else if (kind == MB_DATA_NAV3) {
          n_rf_nav3++;
          n_rt_nav3++;
        }
        else if (kind == MB_DATA_ATTITUDE) {
          n_rf_att++;
          n_rt_att++;
        }
        else if (kind == MB_DATA_ATTITUDE1) {
          n_rf_att1++;
          n_rt_att1++;
        }
        else if (kind == MB_DATA_ATTITUDE2) {
          n_rf_att2++;
          n_rt_att2++;
        }
        else if (kind == MB_DATA_ATTITUDE3) {
          n_rf_att3++;
          n_rt_att3++;
        }

        /* apply preprocessing to survey data records */
        if (status == MB_SUCCESS &&
          (kind == MB_DATA_DATA || kind == MB_DATA_SUBBOTTOM_MCS || kind == MB_DATA_SUBBOTTOM_CNTRBEAM ||
           kind == MB_DATA_SUBBOTTOM_SUBBOTTOM || kind == MB_DATA_SIDESCAN2 || kind == MB_DATA_SIDESCAN3 ||
           kind == MB_DATA_WATER_COLUMN)) {
           
					bool output_ok = true;

          /* call mb_extract_nav to get attitude */
          status = mb_extract_nav(verbose, imbio_ptr, istore_ptr, &kind, time_i, &time_d, &navlon_org, &navlat_org,
                      &speed_org, &heading_org, &draft_org, &roll_org, &pitch_org, &heave_org, &error);

          /* call mb_extract_altitude to get altitude */
          status &= mb_extract_altitude(verbose, imbio_ptr, istore_ptr, &kind, &sensordepth_org, &altitude_org, &error);

          /* detect multiple data records from the same subsensor with the same time stamps 
              - if found adjust new timestamp so it is different than the prior */
          bool timestamp_changed = false;
          if (error == MB_ERROR_NO_ERROR && kind == MB_DATA_DATA) {
            if (sensorhead >= 0 && sensorhead < MB_SUBSENSOR_NUM_MAX) {
              if (fabs(time_d - last_survey_time_d[sensorhead]) < MB_ESF_MAXTIMEDIFF) {
                time_d += MB_ESF_MAXTIMEDIFF_X10;
                timestamp_changed = true;
                n_rf_dup_timestamp++;
                n_rt_dup_timestamp++;
              }
              last_survey_time_d[sensorhead] = time_d;
            }
          }

          /* apply time jump fix to survey record time stamps */
          double dtime_d_expect = 0.0;
          double dtime_d_raw = 0.0;
          double dtime_d = 0.0;
          double time_d_raw = 0.0;
          if (kluge_timejumps) {
            if (kind == MB_DATA_DATA) {
              if (n_rt_data == 1)
                kluge_first_time_d = time_d;
              time_d_raw = time_d;
            }
            if (n_rt_data > 2) {
              dtime_d_expect = (kluge_last_time_d - kluge_first_time_d) / (n_rt_data - 2);
              dtime_d_raw = time_d - kluge_last_raw_time_d;
              dtime_d = time_d - kluge_last_time_d;
              if (fabs(dtime_d - dtime_d_expect) >= kluge_timejumps_threshold) {
                if (fabs(dtime_d_raw - dtime_d_expect) >= kluge_timejumps_threshold) {
                  time_d = kluge_last_time_d + dtime_d_expect;
                  timestamp_changed = true;
                } else {
                  time_d = kluge_last_time_d + dtime_d_raw;
                  timestamp_changed = true;
                }
              }
            }
            if (kind == MB_DATA_DATA) {
              dtime_d = time_d - kluge_last_time_d;
              kluge_last_time_d = time_d;
              kluge_last_raw_time_d = time_d_raw;
            }
          }          

          /* if the input data are WiSSL data in format MBF_3DWISSLR
           * and kluge_fix_wissl_timestamps is enabled, call special function
           * to fix the timestmps in the file's internal index table */
          if (kind == MB_DATA_DATA && iformat == MBF_3DWISSLR
            && kluge_fix_wissl_timestamps) {
            if (!kluge_fix_wissl_timestamps_setup1) {
                status &= mb_indextablefix(verbose, imbio_ptr,
                                          num_indextable, indextable,
                                          &error);
                kluge_fix_wissl_timestamps_setup1 = true;
            }
            if (!kluge_fix_wissl_timestamps_setup2) {
                status = mb_indextableapply(verbose, imbio_ptr,
                                            num_indextable, indextable,
                                            n_rt_files, &error);
                kluge_fix_wissl_timestamps_setup2 = true;
            }
          }

          /* apply time latency correction called for in the platform file */

          if (sensor_target != nullptr && sensor_target->time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE) {
            mb_apply_time_latency(verbose, 1, &time_d, sensor_target->time_latency_mode,
                        sensor_target->time_latency_static, sensor_target->num_time_latency,
                        sensor_target->time_latency_time_d, sensor_target->time_latency_value, &error);
            timestamp_changed = true;
          }

          /* apply time latency correction called for on the command line */
          if ((time_latency_mode != MB_SENSOR_TIME_LATENCY_NONE) &&
            (time_latency_apply & MBPREPROCESS_TIME_LATENCY_APPLY_SURVEY)) {
            mb_apply_time_latency(verbose, 1, &time_d, time_latency_mode, time_latency_constant, time_latency_num,
                        time_latency_time_d, time_latency_time_latency, &error);
            timestamp_changed = true;
          }

          /* use available asynchronous ancillary data to replace
            nav sensordepth heading attitude values for record timestamp  */
          // int interp_status = MB_SUCCESS;
          bool nav_changed = false;
          if (n_nav > 0) {
            /* interp_status = */ mb_linear_interp_longitude(verbose, nav_time_d - 1, nav_navlon - 1, n_nav, time_d,
                                  &navlon_org, &jnav, &interp_error);
            /* interp_status = */ mb_linear_interp_latitude(verbose, nav_time_d - 1, nav_navlat - 1, n_nav, time_d, &navlat_org,
                                  &jnav, &interp_error);
            /* interp_status = */
            mb_linear_interp(verbose, nav_time_d - 1, nav_speed - 1, n_nav, time_d, &speed_org, &jnav, &interp_error);
            nav_changed = true;
            if (nav_mode_option == MBPREPROCESS_MERGE_FILE && kind == MB_DATA_DATA)
              nav_outside.add(nav_time_d, n_nav, nav_gap_limit, time_d);
          }
          bool sensordepth_changed = false;
          if (n_sensordepth > 0) {
            /* interp_status = */ mb_linear_interp(verbose, sensordepth_time_d - 1, sensordepth_sensordepth - 1, n_sensordepth,
                             time_d, &sensordepth_org, &jsensordepth, &interp_error);
            sensordepth_changed = true;
            if (sensordepth_mode_option == MBPREPROCESS_MERGE_FILE && kind == MB_DATA_DATA)
              sensordepth_outside.add(sensordepth_time_d, n_sensordepth, sensordepth_gap_limit, time_d);
          }
          bool heading_changed = false;
          if (n_heading > 0) {
            /* interp_status = */ mb_linear_interp_heading(verbose, heading_time_d - 1, heading_heading - 1, n_heading, time_d,
                                 &heading_org, &jheading, &interp_error);
            heading_changed = true;
            if (heading_mode_option == MBPREPROCESS_MERGE_FILE && kind == MB_DATA_DATA)
              heading_outside.add(heading_time_d, n_heading, heading_gap_limit, time_d);
          }
          bool altitude_changed = false;
          if (n_altitude > 0) {
            /* interp_status = */ mb_linear_interp(verbose, altitude_time_d - 1, altitude_altitude - 1, n_altitude, time_d,
                             &altitude_org, &jaltitude, &interp_error);
            altitude_changed = true;
          }
          bool attitude_changed = false;
          /* the delayed heave replaces the real-time heave of the kmall pings that have one */
          const bool use_delayed_heave = iformat == MBF_KEMKMALL && !preprocess_pars.no_change_survey
                                         && outside_records::covered(delayed_heave_time_d.data(), n_delayed_heave,
                                                                     MBPREPROCESS_HEAVE_GAP_MAX, time_d);
          if (n_attitude > 0) {
            /* interp_status = */ mb_linear_interp(verbose, attitude_time_d - 1, attitude_roll - 1, n_attitude, time_d,
                             &roll_org, &jattitude, &interp_error);
            /* interp_status = */ mb_linear_interp(verbose, attitude_time_d - 1, attitude_pitch - 1, n_attitude, time_d,
                             &pitch_org, &jattitude, &interp_error);
            /* interp_status = */ mb_linear_interp(verbose, attitude_time_d - 1, attitude_heave - 1, n_attitude, time_d,
                             &heave_org, &jattitude, &interp_error);
            attitude_changed = true;

            /* count kmall pings that the attitude samples do not cover (those of a file given by the
                user are used even if they are farther apart) */
            if (iformat == MBF_KEMKMALL && kind == MB_DATA_DATA) {
              const bool heave_used = !zero_heave && n_sensordepth < 1;
              const double gap_max =
                  attitude_mode_option == MBPREPROCESS_MERGE_FILE ? MBPREPROCESS_GAP_MAX : MBPREPROCESS_ATTITUDE_GAP_MAX;
              const double time_before = time_d - attitude_time_d[jattitude - 1];
              const double time_after = attitude_time_d[std::min(jattitude, n_attitude - 1)] - time_d;
              if (time_before < 0.0 || time_after < 0.0 || time_before + time_after > gap_max) {
                n_rf_attitude_missing++;
                attitude_missing_max = std::max(attitude_missing_max, std::min(fabs(time_before), fabs(time_after)));
              }
              else if (heave_used && (replace_heave || use_delayed_heave)
                       && time_before + time_after > MBPREPROCESS_HEAVE_GAP_MAX) {
                n_rf_attitude_coarse++;
              }
              /* without motion samples close to the ping the depth of the sonar stays as logged, with the
                 real-time heave */
              const bool heave_samples =
                  time_before >= 0.0 && time_after >= 0.0 && time_before + time_after <= MBPREPROCESS_HEAVE_GAP_MAX;
              if (heave_used && n_delayed_heave > 0 && !(use_delayed_heave && heave_samples)
                  && !preprocess_pars.no_change_survey)
                n_rf_delayed_heave_missing++;
            }
            else if (attitude_mode_option == MBPREPROCESS_MERGE_FILE && kind == MB_DATA_DATA) {
              attitude_outside.add(attitude_time_d, n_attitude, attitude_gap_limit, time_d);
            }
          }

          /* count survey records of other formats that the records of the input files do not cover */
          if (iformat != MBF_KEMKMALL && kind == MB_DATA_DATA) {
            double time_nearest = 0.0;
            if (nav_mode_option != MBPREPROCESS_MERGE_FILE)
              time_nearest = std::max(time_nearest, outside_records::not_covered(nav_time_d, n_nav, nav_gap_limit, time_d));
            /* the height records of Kongsberg .all data are those of a satellite antenna, except for vehicles */
            if (sensordepth_mode_option != MBPREPROCESS_MERGE_FILE && iformat != MBF_EMOLDRAW && iformat != MBF_EM300RAW
                && iformat != MBF_EM300MBA && iformat != MBF_EM710RAW && iformat != MBF_EM710MBA)
              time_nearest = std::max(time_nearest, outside_records::not_covered(sensordepth_time_d, n_sensordepth,
                                                                                 sensordepth_gap_limit, time_d));
            if (heading_mode_option != MBPREPROCESS_MERGE_FILE)
              time_nearest = std::max(time_nearest,
                                      outside_records::not_covered(heading_time_d, n_heading, heading_gap_limit, time_d));
            if (attitude_mode_option != MBPREPROCESS_MERGE_FILE)
              time_nearest = std::max(time_nearest,
                                      outside_records::not_covered(attitude_time_d, n_attitude, attitude_gap_limit, time_d));
            if (time_nearest > outside_records::time_tolerance) {
              n_rf_data_uncovered++;
              data_uncovered_max = std::max(data_uncovered_max, time_nearest);
            }
          }
          if (preprocess_pars.modify_soundspeed && kind == MB_DATA_DATA)
            soundspeed_outside.add(soundspeed_time_d, n_soundspeed, soundspeed_gap_limit, time_d);
          if (n_sensordepth > 0 || n_attitude > 0) {
            draft_org = sensordepth_org - heave_org;
          }

          /* save the original values prior to lever arm correction */
          navlon = navlon_org;
          navlat = navlat_org;
          speed = speed_org;
          heading = heading_org;
          altitude = altitude_org;
          sensordepth = sensordepth_org;
          draft = draft_org;
          roll = roll_org;
          pitch = pitch_org;
          heave = heave_org;
		  
					/* reset time_i */
					if (timestamp_changed) {
						mb_get_date(verbose, time_d, time_i);
					}

          /* set up preprocess structure */
          preprocess_pars.target_sensor = target_sensor;
          preprocess_pars.timestamp_changed = timestamp_changed;
          preprocess_pars.time_d = time_d;
          preprocess_pars.n_nav = n_nav;
          preprocess_pars.nav_time_d = nav_time_d;
          preprocess_pars.nav_lon = nav_navlon;
          preprocess_pars.nav_lat = nav_navlat;
          preprocess_pars.nav_speed = n_nav > 0 ? nav_speed : nullptr;
          preprocess_pars.n_sensordepth = n_sensordepth;
          preprocess_pars.sensordepth_time_d = sensordepth_time_d;
          preprocess_pars.sensordepth_sensordepth = sensordepth_sensordepth;
          preprocess_pars.n_heading = n_heading;
          preprocess_pars.heading_time_d = heading_time_d;
          preprocess_pars.heading_heading = heading_heading;
          preprocess_pars.n_altitude = n_altitude;
          preprocess_pars.altitude_time_d = altitude_time_d;
          preprocess_pars.altitude_altitude = altitude_altitude;
          preprocess_pars.n_attitude = n_attitude;
          preprocess_pars.attitude_time_d = attitude_time_d;
          preprocess_pars.attitude_roll = attitude_roll;
          preprocess_pars.attitude_pitch = attitude_pitch;
          preprocess_pars.attitude_heave = attitude_heave;
          preprocess_pars.n_soundspeed = n_soundspeed;
          preprocess_pars.soundspeed_time_d = soundspeed_time_d;
          preprocess_pars.soundspeed_soundspeed = soundspeed_soundspeed;
          preprocess_pars.nav_gap_max = nav_mode_option == MBPREPROCESS_MERGE_FILE ? 0.0 : MBPREPROCESS_GAP_MAX;
          preprocess_pars.heading_gap_max = heading_mode_option == MBPREPROCESS_MERGE_FILE ? 0.0 : MBPREPROCESS_GAP_MAX;
          preprocess_pars.sensordepth_gap_max =
              sensordepth_mode_option == MBPREPROCESS_MERGE_FILE ? 0.0 : MBPREPROCESS_GAP_MAX;
          preprocess_pars.attitude_gap_max =
              attitude_mode_option == MBPREPROCESS_MERGE_FILE ? 0.0 : MBPREPROCESS_ATTITUDE_GAP_MAX;
          preprocess_pars.move_soundings = move_soundings || use_delayed_heave;
          preprocess_pars.heave_gap_max = replace_heave || use_delayed_heave ? MBPREPROCESS_HEAVE_GAP_MAX : 0.0;
          if (zero_heave)
            preprocess_pars.heave_gap_max *= -1.0;
          preprocess_pars.heave_missing = heave_missing;

          /* Execute a preprocess function for these data - mb_preprocess()
           * dispatches to this format's own mb_io_preprocess function if one
           * is registered, and otherwise falls back to mb_preprocess_generic()
           * (lever arm repositioning plus attitude-driven rigid rotation of
           * the already-extracted bathymetry), so platform-based preprocessing
           * is applied here regardless of whether this format has a dedicated
           * implementation. */
          status = mb_preprocess(verbose, imbio_ptr, istore_ptr, (void *)platform, (void *)&preprocess_pars, &error);

          /* count survey records left out because navigation, heading or attitude
              are missing at the ping time */
          if (kind == MB_DATA_DATA && error == MB_ERROR_MISSING_NAVATTITUDE) {
            n_rf_data_missing++;
            n_rt_data_missing++;
          }
          if (kind == MB_DATA_DATA && preprocess_pars.attitude_unknown)
            n_rf_attitude_unknown++;
        }
        
        if (kluge_ignore_duplicate_pings && kind == MB_DATA_DATA) {
        	if (fabs(time_d - time_prior_d) < MB_ESF_MAXTIMEDIFF) {
        		output_ok = false;
        		fprintf(stderr, "Kluge ignore duplicate pings - duplicate ping skipped - Timestamps: %.6f %.6f\n", time_d, time_prior_d);
        	}
        }
        if (kind == MB_DATA_DATA)
        	time_prior_d = time_d;

        /* translate the record into the output data structure if needed */
        void *ostore_ptr = istore_ptr;
        if (translate_simrad_to_simrad2 && error == MB_ERROR_NO_ERROR && output_ok) {
          ostore_ptr = omb_io_ptr->store_data;
          status = mbsys_simrad2_from_simrad(verbose, static_cast<mbsys_simrad_struct *>(istore_ptr),
                                             static_cast<mbsys_simrad2_struct *>(ostore_ptr), &error);
        }

        if (simrad_store != nullptr) {
          simrad_store->em12_td = em12_td;
          simrad_store->em100_td = em100_td;
          simrad_store->em1000_td = em1000_td;
        }

        /* write some data */
        if (error == MB_ERROR_NO_ERROR && output_ok) {
          status = mb_put_all(verbose, ombio_ptr, ostore_ptr, false, kind, time_i, time_d, navlon, navlat, speed, heading,
                    obeams_bath, obeams_amp, opixels_ss, beamflag, bath, amp, bathacrosstrack, bathalongtrack, ss,
                    ssacrosstrack, ssalongtrack, comment, &error);
          if (status != MB_SUCCESS) {
            char *message;
            mb_error(verbose, error, &message);
            fprintf(stderr, "%s:%d:%s\n", __FILE__, __LINE__, __FUNCTION__);
            fprintf(stderr, "\nMBIO Error returned from function <mb_put_all>:\n%s\n", message);
            fprintf(stderr, "\nMultibeam Data Not Written To File <%s>\n", ofile);
            fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
            exit(error);
          }

          // output ancilliary files
          if (kind == MB_DATA_DATA) {

            status = mb_extract(verbose, ombio_ptr, ostore_ptr, &kind, time_i, &time_d,
                                &navlon, &navlat, &speed, &heading,
                                &obeams_bath, &obeams_amp, &opixels_ss,
                                beamflag, bath, amp, bathacrosstrack, bathalongtrack,
                                ss, ssacrosstrack, ssalongtrack, comment, &error);
            status = mb_extract_nav(verbose, ombio_ptr, ostore_ptr, &kind, time_i, &time_d,
                                &navlon, &navlat, &speed, &heading, &draft,
                                &roll, &pitch, &heave, &error);
            status = mb_extract_altitude(verbose, ombio_ptr, ostore_ptr, &kind,
                                &sensordepth, &altitude, &error);


            /* output fbt */
            if (make_fbt) {
              fstore->sensorhead = sensorhead;
              fstore->topo_type = sensortype;
              struct mb_io_struct *imb_io_ptr = (struct mb_io_struct *)imbio_ptr;
              fstore->beam_xwidth = imb_io_ptr->beamwidth_xtrack;
              fstore->beam_lwidth = imb_io_ptr->beamwidth_ltrack;
              fstore->kind = kind;
              mb_insert_nav(verbose, fmbio_ptr, fstore_ptr, time_i, time_d,
                            navlon, navlat, speed, heading, draft,
                            roll, pitch, heave, &error);
              mb_insert_altitude(verbose, fmbio_ptr, fstore_ptr, sensordepth, altitude, &error);
              status = mb_insert(verbose, fmbio_ptr, fstore_ptr, kind, time_i, time_d,
                                  navlon, navlat, speed, heading, obeams_bath, obeams_amp, opixels_ss,
                                  beamflag, bath, amp, bathacrosstrack, bathalongtrack,
                                  ss, ssacrosstrack, ssalongtrack, comment, &error);
              status &= mb_put_all(verbose, fmbio_ptr, fstore_ptr, false,
                                  kind, time_i, time_d, navlon, navlat, speed,
                                  heading, obeams_bath, 0, 0,
                                  beamflag, bath, nullptr, bathacrosstrack, bathalongtrack,
                                  nullptr, nullptr, nullptr, comment, &error);
            }

            // get scaling for both fnv and inf calculations
            double mtodeglon;
            double mtodeglat;
            mb_coor_scale(verbose, navlat, &mtodeglon, &mtodeglat);
            const double headingx = sin(heading * DTR);
            const double headingy = cos(heading * DTR);

            /* output fnv */
            /* mblist output: tMXYHScRPr=X=Y+X+Y */
            if (make_fnv) {
              double seconds = time_i[5] + 1e-6 * time_i[6];
              int beam_port;
              int beam_vertical;
              int beam_stbd;
              int pixel_port;
              int pixel_vertical;
              int pixel_stbd;
              status = mb_swathbounds(verbose, true, obeams_bath, 0,
                                  beamflag, bathacrosstrack, nullptr, nullptr,
                                  &beam_port, &beam_vertical, &beam_stbd,
                                  &pixel_port, &pixel_vertical, &pixel_stbd, &error);
              double portlon = navlon;
              double portlat = navlat;
              double stbdlon = navlon;
              double stbdlat = navlat;
              /* a ping without usable beams keeps the ship's position: mb_swathbounds() returns
                  the middle beam for it, or sets no beam at all if the ping has no beams */
              if (obeams_bath > 0 && !mb_beam_check_flag_unusable(beamflag[beam_port])) {
                portlon = navlon
                          + headingy * mtodeglon * bathacrosstrack[beam_port]
                          + headingx * mtodeglon * bathalongtrack[beam_port];
                portlat = navlat
                          - headingx * mtodeglat * bathacrosstrack[beam_port]
                          + headingy * mtodeglat * bathalongtrack[beam_port];
                stbdlon = navlon
                          + headingy * mtodeglon * bathacrosstrack[beam_stbd]
                          + headingx * mtodeglon * bathalongtrack[beam_stbd];
                stbdlat = navlat
                          - headingx * mtodeglat * bathacrosstrack[beam_stbd]
                          + headingy * mtodeglat * bathalongtrack[beam_stbd];
              }

              fprintf(nfp,
                      "%.4d %.2d %.2d %.2d %.2d %09.6f\t%.6f\t"
                      "%15.10f\t%15.10f\t%7.3f\t%6.3f\t%.4f\t%6.3f\t%6.3f\t%7.4f\t"
                      "%15.10f\t%15.10f\t%15.10f\t%15.10f\n",
                      time_i[0], time_i[1], time_i[2], time_i[3], time_i[4], seconds,
                      time_d, navlon, navlat, heading, speed, sensordepth, roll, pitch, heave,
                      portlon, portlat, stbdlon, stbdlat);
            }

            /* get bounds for mbinfo call to generate the *.inf file
                - use only data with good navigation and valid soundings or pixels */
            if (fabs(navlon) >= 0.005 || fabs(navlat) >= 0.005) {
              if (mask_bounds_init) {
                mask_bounds[0] = std::min(mask_bounds[0], navlon);
                mask_bounds[1] = std::max(mask_bounds[1], navlon);
                mask_bounds[2] = std::min(mask_bounds[2], navlat);
                mask_bounds[3] = std::max(mask_bounds[3], navlat);
              } else {
                mask_bounds[0] = navlon;
                mask_bounds[1] = navlon;
                mask_bounds[2] = navlat;
                mask_bounds[3] = navlat;
                mask_bounds_init = true;
              }
              for (int i=0; i<obeams_bath; i++) {
                if (mb_beam_ok(beamflag[i])) {
                  double bathlon = navlon
                              + headingy * mtodeglon * bathacrosstrack[i]
                              + headingx * mtodeglon * bathalongtrack[i];
                  double bathlat = navlat
                              - headingx * mtodeglat * bathacrosstrack[i]
                              + headingy * mtodeglat * bathalongtrack[i];

                  mask_bounds[0] = std::min(mask_bounds[0], bathlon);
                  mask_bounds[1] = std::max(mask_bounds[1], bathlon);
                  mask_bounds[2] = std::min(mask_bounds[2], bathlat);
                  mask_bounds[3] = std::max(mask_bounds[3], bathlat);
                }
              }
              for (int i=0; i<opixels_ss; i++) {
                if (ss[i] > MB_SIDESCAN_NULL) {
                  double sslon = navlon
                              + headingy * mtodeglon * ssacrosstrack[i]
                              + headingx * mtodeglon * ssalongtrack[i];
                  double sslat = navlat
                              - headingx * mtodeglat * ssacrosstrack[i]
                              + headingy * mtodeglat * ssalongtrack[i];
                  mask_bounds[0] = std::min(mask_bounds[0], sslon);
                  mask_bounds[1] = std::max(mask_bounds[1], sslon);
                  mask_bounds[2] = std::min(mask_bounds[2], sslat);
                  mask_bounds[3] = std::max(mask_bounds[3], sslat);
                }
              }
            }

            /* output synchronous attitude */
            int index = 0;
            mb_put_binary_double(true, time_d, &buffer[index]);
            index += 8;
            mb_put_binary_float(true, (float)roll, &buffer[index]);
            index += 4;
            mb_put_binary_float(true, (float)pitch, &buffer[index]);
            index += 4;
            fwrite(buffer, (size_t)index, 1, afp);
          }

          /* count records */
          if (kind == MB_DATA_DATA) {
            n_wf_data++;
            n_wt_data++;
          }
          else if (kind == MB_DATA_COMMENT) {
            n_wf_comment++;
            n_wt_comment++;
          }
          else if (kind == MB_DATA_NAV) {
            n_wf_nav++;
            n_wt_nav++;
          }
          else if (kind == MB_DATA_NAV1) {
            n_wf_nav1++;
            n_wt_nav1++;
          }
          else if (kind == MB_DATA_NAV2) {
            n_wf_nav2++;
            n_wt_nav2++;
          }
          else if (kind == MB_DATA_NAV3) {
            n_wf_nav3++;
            n_wt_nav3++;
          }
          else if (kind == MB_DATA_ATTITUDE) {
            n_wf_att++;
            n_wt_att++;
          }
          else if (kind == MB_DATA_ATTITUDE1) {
            n_wf_att1++;
            n_wt_att1++;
          }
          else if (kind == MB_DATA_ATTITUDE2) {
            n_wf_att2++;
            n_wt_att2++;
          }
          else if (kind == MB_DATA_ATTITUDE3) {
            n_wf_att3++;
            n_wt_att3++;
          }
        }

        /* if requested output integrated nav */
        if (output_sensor_fnv && platform != nullptr && status == MB_SUCCESS && kind == MB_DATA_DATA) {
          /* the depth is that of the depth sensor, or that of the mapping sensor if there is no depth sensor */
          const int source_depth = platform->source_depth;
          const double source_sensordepth = source_depth >= 0 ? sensordepth_org : sensordepth;
          if (source_depth < 0)
            platform->source_depth = target_sensor;

          /* loop over all sensors and output integrated nav for all
            sensors producing mapping data */
          for (isensor = 0; isensor < platform->num_sensors; isensor++) {
            //if (platform->sensors[isensor].capability2 != 0) {
              for (ioffset = 0; ioffset < platform->sensors[isensor].num_offsets; ioffset++) {
                if (platform->sensors[isensor].offsets[ioffset].ofp != nullptr) {
                  /* calculate position and attitude of target sensor */
                  int sensor_status = MB_SUCCESS;
                  int sensor_error = MB_ERROR_NO_ERROR;
                  if (iformat == MBF_KEMKMALL) {
                    sensor_status = mbpreprocess_kmall_sensor_nav(verbose, static_cast<mbsys_kmbes_struct *>(istore_ptr),
                                      platform, target_sensor, isensor, ioffset, &navlon, &navlat, &sensordepth,
                                      &heading, &roll, &pitch, &sensor_error);
                  }
                  else {
                    sensor_status = mb_platform_position(verbose, (void *)platform, isensor, ioffset, navlon_org, navlat_org,
                                      source_sensordepth, heading_org, roll_org, pitch_org, &navlon, &navlat,
                                      &sensordepth, &sensor_error);
                    if (sensor_status == MB_SUCCESS)
                      sensor_status = mb_platform_orientation_target(verbose, (void *)platform, isensor, ioffset, heading_org,
                                        roll_org, pitch_org, &heading, &roll, &pitch, &sensor_error);
                  }

                  /* output integrated navigation */
                  if (sensor_status == MB_SUCCESS)
                    fprintf(platform->sensors[isensor].offsets[ioffset].ofp,
                      "%4.4d %2.2d %2.2d %2.2d %2.2d "
                      "%2.2d.%6.6d\t%.6f\t%.10f\t%.10f\t%.3f\t%.3f\t%.4f\t%.3f\t%.3f\t%.3f\n",
                      time_i[0], time_i[1], time_i[2], time_i[3], time_i[4], time_i[5], time_i[6], time_d,
                      navlon, navlat, heading, speed, sensordepth, roll, pitch, heave);
                }
              }
            //}
          }
          platform->source_depth = source_depth;
        }
      }

      /* end read+process+output data loop */
      /* --------------------------------- */

      /* warn about survey records left out for lack of ancillary data */
      if (n_rf_data_missing > 0) {
        fprintf(stderr, "\nWarning: %d of %d survey records of %s not written: navigation, heading\n"
                "or attitude missing (choose their sources with --nav-async, --heading-async\n"
                "and --attitude-async, or give them with the --*-file options)\n",
                n_rf_data_missing, n_rf_data, ifile);
      }

      /* warn about a kmall file without the installation parameters */
      if (iformat == MBF_KEMKMALL && n_rf_data > 0 && platform == nullptr && !use_platform_file) {
        fprintf(stderr, "\nWarning: no installation datagram (#IIP) was found in %s: its navigation, heading\n"
                "and attitude data are used without sensor offsets and, if not chosen by options, from the first\n"
                "motion system. Give the offsets with --platform-file, and the motion system that is active in\n"
                "other files of the vessel with --nav-async, --heading-async and --attitude-async\n", ifile);
      }

      /* warn about survey records that the attitude data do not cover: the roll and pitch of their beams
          are calculated from the soundings stored in the file (see attitude_gap_max in mb_process.h), but
          not without a sound speed profile and installation parameters in the file, and not if the user
          has given the attitude */
      const bool attitude_from_soundings = n_rf_attitude_unknown == 0 && attitude_mode_option != MBPREPROCESS_MERGE_FILE;
      if (iformat == MBF_KEMKMALL && n_rf_data > 0 && n_attitude == 0) {
        fprintf(stderr, "\nWarning: no attitude data were found for %s: %s.\n"
                "Choose their source with --attitude-async or give them with --attitude-file\n", ifile,
                attitude_from_soundings ? "roll and pitch of its\nbeams are calculated from the soundings that the sonar stored"
                                        : "soundings (depths and\npositions) recalculated from it are unreliable");
      }
      if (n_rf_attitude_missing > 0) {
        fprintf(stderr, "\nWarning: %d of %d survey records of %s are not covered by attitude data\n"
                "(up to %.2f s from the nearest sample). %s\n",
                n_rf_attitude_missing, n_rf_data, ifile, attitude_missing_max,
                attitude_from_soundings ? "Roll and pitch of their beams are calculated from the\n"
                                          "soundings that the sonar stored"
                                        : "Their roll, pitch and heave are interpolated between,\n"
                                          "or taken from, the nearest samples, and soundings (depths and positions) "
                                          "recalculated for them\nare unreliable");
      }
      if (n_rf_attitude_coarse > 0) {
        fprintf(stderr, "\nWarning: the attitude samples around %d of %d survey records of %s are more\n"
                "than %.2f s apart, too far for the heave: the depth of the sonar is kept as logged there\n",
                n_rf_attitude_coarse, n_rf_data, ifile, MBPREPROCESS_HEAVE_GAP_MAX);
      }
      if (n_rf_delayed_heave_missing > 0) {
        fprintf(stderr, "\nWarning: %d of %d survey records of %s keep the real-time heave, because there is\n"
                "no delayed heave or no attitude data for them. The delayed heave comes about two minutes later, so that of\n"
                "the last survey records is in the next file of the survey: preprocess all files together in a datalist\n",
                n_rf_delayed_heave_missing, n_rf_data, ifile);
      }

      /* warn about survey records of other formats that the records of the input files do not cover */
      if (n_rf_data_uncovered > 0) {
        fprintf(stderr, "\nWarning: %d of %d survey records of %s are not covered by the navigation and\n"
                "motion records of the input files (up to %.2f s from the nearest record). They have the values of that\n"
                "record, or values interpolated over a gap. If there is a file before or after it from the same survey,\n"
                "preprocess them together in a datalist\n",
                n_rf_data_uncovered, n_rf_data, ifile, data_uncovered_max);
      }

      /* warn about survey records that files given by options do not cover */
      nav_outside.warn("navigation", n_rf_data, ifile);
      sensordepth_outside.warn("sensor depth", n_rf_data, ifile);
      heading_outside.warn("heading", n_rf_data, ifile);
      attitude_outside.warn("attitude", n_rf_data, ifile);
      soundspeed_outside.warn("sound speed", n_rf_data, ifile);

      /* output data counts */
      if (verbose > 0) {
        fprintf(stderr, "Pass 2: Records read from input file %d: %s\n", n_rt_files, ifile);
        fprintf(stderr, "     %d survey records\n", n_rf_data);
        fprintf(stderr, "     %d comment records\n", n_rf_comment);
        fprintf(stderr, "     %d nav records\n", n_rf_nav);
        fprintf(stderr, "     %d nav1 records\n", n_rf_nav1);
        fprintf(stderr, "     %d nav2 records\n", n_rf_nav2);
        fprintf(stderr, "     %d nav3 records\n", n_rf_nav3);
        fprintf(stderr, "     %d att records\n", n_rf_att);
        fprintf(stderr, "     %d att1 records\n", n_rf_att1);
        fprintf(stderr, "     %d att2 records\n", n_rf_att2);
        fprintf(stderr, "     %d att3 records\n", n_rf_att3);
        if (n_rf_dup_timestamp > 0) {
          fprintf(stderr, "     %d duplicate timestamps fixed ****\n", n_rf_dup_timestamp);
        }
        fprintf(stderr, "Pass 2: Records written to output file %d: %s\n", n_wt_files, ofile);
        fprintf(stderr, "     %d survey records\n", n_wf_data);
        fprintf(stderr, "     %d comment records\n", n_wf_comment);
        fprintf(stderr, "     %d nav records\n", n_wf_nav);
        fprintf(stderr, "     %d nav1 records\n", n_wf_nav1);
        fprintf(stderr, "     %d nav2 records\n", n_wf_nav2);
        fprintf(stderr, "     %d nav3 records\n", n_wf_nav3);
        fprintf(stderr, "     %d att records\n", n_wf_att);
        fprintf(stderr, "     %d att1 records\n", n_wf_att1);
        fprintf(stderr, "     %d att2 records\n", n_wf_att2);
        fprintf(stderr, "     %d att3 records\n", n_wf_att3);
      }

      /* close the input ("logged") swath file */
      status = mb_close(verbose, &imbio_ptr, &error);
      n_rt_files++;

      /* close the output ("raw") swath file */
      status &= mb_close(verbose, &ombio_ptr, &error);
      n_wt_files++;

      // close the output fbt file
      if (make_fbt)
        status = mb_close(verbose, &fmbio_ptr, &error);

      //close the output fnv file
      if (make_fnv)
        fclose(nfp);

      // use mbinfo to generate the inf file - specify the mask bounds so that
      // only one read pass is necessary
      char qfile[2 * MB_PATH_MAXLINE + 2];
      char command[2 * MB_PATH_MAXLINE + 200];
      // TODO(schwehr): Is is possible to have mask_bounds[0] not set.
      snprintf(command, sizeof(command), "mbinfo -F %d -I %s -G -N -O -M10/10/%.9f/%.9f/%.9f/%.9f",
              oformat, shell_word(ofile, qfile, sizeof(qfile)),
              mask_bounds[0], mask_bounds[1], mask_bounds[2], mask_bounds[3]);
      if (system(command) != 0)
        fprintf(stderr, "\nWarning: the program mbinfo failed or was not found: %s.inf is missing or not complete\n", ofile);

      /* close the synchronous attitude file */
      fclose(afp);

      /* if success then generate other ancillary files */
      if (status == MB_SUCCESS) {

        /* generate asynchronous heading file */
        if (n_heading > 0) {
          /* use only the samples relevant to survey data for this file, but
           * allow 10 seconds before and after to insure time latency corrections
           * do not overshoot the data */
          istart = 0;
          iend = 0;
          for (int i = 0; i < n_heading; i++) {
            if (heading_time_d[i] < start_time_d - 10.0)
              istart = i;
            if (heading_time_d[i] < end_time_d + 10.0)
              iend = i;
          }
          if (iend < n_heading - 1)
            iend++;
          if (iend > istart) {
            snprintf(afile, sizeof(afile), "%s.bah", ofile);
            if ((afp = fopen(afile, "wb")) == nullptr) {
              fprintf(stderr, "\nUnable to open asynchronous heading data file <%s> for writing\n", afile);
              fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
              exit(MB_ERROR_OPEN_FAIL);
            }
            if (verbose > 0)
              fprintf(stderr, "Generating bah file for %s using samples %d:%d out of %d\n", ofile, istart, iend, n_heading);
            for (int i = istart; i < iend; i++) {
              int index = 0;
              mb_put_binary_double(true, heading_time_d[i], &buffer[index]);
              index += 8;
              mb_put_binary_float(true, (float)heading_heading[i], &buffer[index]);
              index += 4;
              fwrite(buffer, (size_t)index, 1, afp);
            }
            fclose(afp);
          }
        }

        /* generate asynchronous sensordepth file */
        if (n_sensordepth > 0) {
          /* use only the samples relevant to survey data for this file, but
           * allow 10 seconds before and after to insure time latency corrections
           * do not overshoot the data */
          istart = 0;
          iend = 0;
          for (int i = 0; i < n_sensordepth; i++) {
            if (sensordepth_time_d[i] < start_time_d - 10.0)
              istart = i;
            if (sensordepth_time_d[i] < end_time_d + 10.0)
              iend = i;
          }
          if (iend < n_sensordepth - 1)
            iend++;
          if (iend > istart) {
            snprintf(afile, sizeof(afile), "%s.bas", ofile);
            if ((afp = fopen(afile, "wb")) == nullptr) {
              fprintf(stderr, "\nUnable to open asynchronous sensordepth data file <%s> for writing\n", afile);
              fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
              exit(MB_ERROR_OPEN_FAIL);
            }
            if (verbose > 0)
              fprintf(stderr, "Generating bas file for %s using samples %d:%d out of %d\n", ofile, istart, iend,
                n_sensordepth);
            for (int i = istart; i < iend; i++) {
              int index = 0;
              mb_put_binary_double(true, sensordepth_time_d[i], &buffer[index]);
              index += 8;
              mb_put_binary_float(true, (float)sensordepth_sensordepth[i], &buffer[index]);
              index += 4;
              fwrite(buffer, (size_t)index, 1, afp);
            }
            fclose(afp);
          }
        }

        /* generate asynchronous attitude file */
        if (n_attitude > 0) {
          /* use only the samples relevant to survey data for this file, but
           * allow 10 seconds before and after to insure time latency corrections
           * do not overshoot the data */
          istart = 0;
          iend = 0;
          for (int i = 0; i < n_attitude; i++) {
            if (attitude_time_d[i] < start_time_d - 10.0)
              istart = i;
            if (attitude_time_d[i] < end_time_d + 10.0)
              iend = i;
          }
          if (iend < n_attitude - 1)
            iend++;
          if (iend > istart) {
            snprintf(afile, sizeof(afile), "%s.baa", ofile);
            if ((afp = fopen(afile, "wb")) == nullptr) {
              fprintf(stderr, "\nUnable to open asynchronous attitude data file <%s> for writing\n", afile);
              fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
              exit(MB_ERROR_OPEN_FAIL);
            }
            if (verbose > 0)
              fprintf(stderr, "Generating baa file for %s using samples %d:%d out of %d\n", ofile, istart, iend,
                n_attitude);
            for (int i = istart; i < iend; i++) {
              int index = 0;
              mb_put_binary_double(true, attitude_time_d[i], &buffer[index]);
              index += 8;
              mb_put_binary_float(true, (float)attitude_roll[i], &buffer[index]);
              index += 4;
              mb_put_binary_float(true, (float)attitude_pitch[i], &buffer[index]);
              index += 4;
              fwrite(buffer, (size_t)index, 1, afp);
            }
            fclose(afp);
          }
        }
      }
    }

    /* figure out whether and what to read next */
    if (read_datalist) {
      if (mb_datalist_read(verbose, datalist, ifile, dfile, &iformat, &file_weight, &error) == MB_SUCCESS)
        read_data = true;
      else
        read_data = false;
    }
    else {
      read_data = false;
    }

    /* end loop over files in list */
  }
  if (read_datalist)
    mb_datalist_close(verbose, &datalist, &error);

  /* warn about survey records left out for lack of ancillary data */
  if (n_rt_data_missing > 0 && n_rt_files > 1) {
    fprintf(stderr, "\nWarning: %d of %d survey records in total not written: navigation, heading\n"
            "or attitude missing\n", n_rt_data_missing, n_rt_data);
  }

  /* output data counts */
  if (verbose > 0) {
    fprintf(stderr, "\nPass 2: Total records read from %d input files\n", n_rt_files);
    fprintf(stderr, "     %d survey records\n", n_rt_data);
    fprintf(stderr, "     %d comment records\n", n_rt_comment);
    fprintf(stderr, "     %d nav records\n", n_rt_nav);
    fprintf(stderr, "     %d nav1 records\n", n_rt_nav1);
    fprintf(stderr, "     %d nav2 records\n", n_rt_nav2);
    fprintf(stderr, "     %d nav3 records\n", n_rt_nav3);
    fprintf(stderr, "     %d att records\n", n_rt_att);
    fprintf(stderr, "     %d att1 records\n", n_rt_att1);
    fprintf(stderr, "     %d att2 records\n", n_rt_att2);
    fprintf(stderr, "     %d att3 records\n", n_rt_att3);
        if (n_rt_dup_timestamp > 0) {
          fprintf(stderr, "     %d duplicate timestamps fixed ****\n", n_rt_dup_timestamp);
        }
    fprintf(stderr, "Pass 2: Total records written to %d output files\n", n_wt_files);
    fprintf(stderr, "     %d survey records\n", n_wt_data);
    fprintf(stderr, "     %d comment records\n", n_wt_comment);
    fprintf(stderr, "     %d nav records\n", n_wt_nav);
    fprintf(stderr, "     %d nav1 records\n", n_wt_nav1);
    fprintf(stderr, "     %d nav2 records\n", n_wt_nav2);
    fprintf(stderr, "     %d nav3 records\n", n_wt_nav3);
    fprintf(stderr, "     %d att records\n", n_wt_att);
    fprintf(stderr, "     %d att1 records\n", n_wt_att1);
    fprintf(stderr, "     %d att2 records\n", n_wt_att2);
    fprintf(stderr, "     %d att3 records\n", n_wt_att3);
  }

  /* end second pass through data */

  /*-------------------------------------------------------------------*/

  /* close any integrated navigation files */
  for (const auto &sensor_fnv_file : sensor_fnv_files)
    fclose(sensor_fnv_file.second);

  /* deallocate nav, sensordepth, heading, attitude, and time_latency arrays */
  if (n_nav_alloc > 0) {
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&nav_time_d, &error);
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&nav_navlon, &error);
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&nav_navlat, &error);
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&nav_speed, &error);
  }
  if (n_sensordepth_alloc > 0) {
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&sensordepth_time_d, &error);
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&sensordepth_sensordepth, &error);
  }
  if (n_heading_alloc > 0) {
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&heading_time_d, &error);
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&heading_heading, &error);
  }
  if (n_attitude_alloc > 0) {
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&attitude_time_d, &error);
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&attitude_roll, &error);
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&attitude_pitch, &error);
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&attitude_heave, &error);
  }
  if (time_latency_alloc > 0) {
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&time_latency_time_d, &error);
    status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&time_latency_time_latency, &error);
  }

  /* deallocate platform structure */
  if (platform != nullptr) {
    status &= mb_platform_deall(verbose, (void **)&platform, &error);
  }

  /* check memory */
  if (verbose >= 4)
    status &= mb_memory_list(verbose, &error);

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  Program <%s> completed\n", program_name);
    fprintf(stderr, "dbg2  Ending status:\n");
    fprintf(stderr, "dbg2       status:  %d\n", status);
  }

  exit(error);
}
/*--------------------------------------------------------------------*/
