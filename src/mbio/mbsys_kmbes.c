 /*--------------------------------------------------------------------
 *    The MB-system:  mbsys_kmbes.c  3.00  5/25/2018
 *
 *    Copyright (c) 2018-2025 by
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
 * mbsys_kmbes.c contains the MBIO functions for handling data from
 * the following data formats:
 *    MBSYS_KMBES formats (code in mbsys_kmbes.c and mbsys_kmbes.h):
 *      MBF_KEMKMALL : MBIO ID 261 (code in mbr_kemkmall.c)
 *
 * Author:  D. W. Caress
 * Date:  May 25, 2018
 *
 *
 */

#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "mb_define.h"
#include "mb_format.h"
#include "mb_io.h"
#include "mb_status.h"
#include "mbsys_kmbes.h"

/* MinGW-w64 already supplies clock_gettime() via pthread_time.h (included
 * from time.h), so this replacement is only needed for MSVC. */
#if defined(_MSC_VER)

/* Based on https://stackoverflow.com/questions/5404277/porting-clock-gettime-to-windows */
/* - modified to not use static variables for thread safety */
#include <Windows.h>
#define CLOCK_REALTIME 0
#if _MSC_VER <= 1800
struct timespec { long tv_sec; long tv_nsec; };
#endif

int clock_gettime(int dummy, struct timespec *ct) {
    LARGE_INTEGER g_counts_per_sec, count;
    if (NULL == ct) {
      return -1;
    }
    if (0 == QueryPerformanceFrequency(&g_counts_per_sec) || g_counts_per_sec.QuadPart == 0) {
      return -1;
    }
    if (0 == QueryPerformanceCounter(&count)) {
        return -1;
    }

    ct->tv_sec = count.QuadPart / g_counts_per_sec.QuadPart;
    ct->tv_nsec = ((count.QuadPart % g_counts_per_sec.QuadPart) * 1e9) / g_counts_per_sec.QuadPart;

    return 0;
}
#endif

/*--------------------------------------------------------------------*/
int mbsys_kmbes_alloc(int verbose, void *mbio_ptr, void **store_ptr, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* allocate memory for data structure */
  const int status = mb_mallocd(verbose, __FILE__, __LINE__, sizeof(struct mbsys_kmbes_struct), (void **)store_ptr, error);

  /* initialize allocated structure to zero */
  if (status == MB_SUCCESS) {
    memset(*store_ptr, 0, sizeof(struct mbsys_kmbes_struct));
  }

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)*store_ptr;

  /* initialize data record kind */
  store->kind = MB_DATA_NONE;

  /* -1 means "not yet parsed from iip.install_txt" - see mbsys_kmbes_active_attitude_system() */
  store->active_attitude_system = -1;

  /* initialize data struct pointers to NULL */
  for (int i = 0; i < MBSYS_KMBES_MAX_NUM_MWC_DGMS; i++)
    store->mwc[i].beamData_p = NULL;

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)*store_ptr);
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_deall(int verbose, void *mbio_ptr, void **store_ptr, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)*store_ptr);
  }

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)*store_ptr;
  int status = MB_SUCCESS;

  /* deallocate any arrays or structures contained within the store data structure */
  for (int i = 0; i < MBSYS_KMBES_MAX_NUM_MWC_DGMS; i++) {
    if (store->mwc[i].beamData_p != NULL && store->mwc[i].beamData_p_alloc_size > 0) {
      /* free the sample arrays of all allocated beams, not only those of the last datagram read */
      const int num_beams_alloc = (int)(store->mwc[i].beamData_p_alloc_size / sizeof(struct mbsys_kmbes_mwc_rx_beam_data));
      for (int k = 0; k < num_beams_alloc; k++) {
        if (store->mwc[i].beamData_p[k].sampleAmplitude05dB_p != NULL
          && store->mwc[i].beamData_p[k].sampleAmplitude05dB_p_alloc_size > 0) {
          status = mb_freed(verbose, __FILE__, __LINE__,
                    (void **)(&store->mwc[i].beamData_p[k].sampleAmplitude05dB_p), error);
        store->mwc[i].beamData_p[k].sampleAmplitude05dB_p_alloc_size = 0;
        }
        if (store->mwc[i].beamData_p[k].samplePhase8bit != NULL
          && store->mwc[i].beamData_p[k].samplePhase8bit_alloc_size > 0) {
          status = mb_freed(verbose, __FILE__, __LINE__,
                    (void **)(&store->mwc[i].beamData_p[k].samplePhase8bit), error);
        store->mwc[i].beamData_p[k].samplePhase8bit_alloc_size = 0;
        }
        if (store->mwc[i].beamData_p[k].samplePhase16bit != NULL
          && store->mwc[i].beamData_p[k].samplePhase16bit_alloc_size > 0) {
          status = mb_freed(verbose, __FILE__, __LINE__,
                    (void **)(&store->mwc[i].beamData_p[k].samplePhase16bit), error);
        store->mwc[i].beamData_p[k].samplePhase16bit_alloc_size = 0;
        }
      }

      status = mb_freed(verbose, __FILE__, __LINE__, (void **)(&store->mwc[i].beamData_p), error);
      store->mwc[i].beamData_p_alloc_size = 0;
    }
    if (store->msc.rawbytes != NULL && store->msc.num_rawbytes_alloc > 0) {
      store->msc.num_rawbytes_alloc = 0;
      store->msc.num_rawbytes = 0;
      status = mb_freed(verbose, __FILE__, __LINE__, (void **)(&store->msc.rawbytes), error);
    }
  }

  /* deallocate memory for data structure */
  status = mb_freed(verbose, __FILE__, __LINE__, (void **)store_ptr, error);

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}

/*--------------------------------------------------------------------*/
/* Helper functions for parsing the #IIP datagram's free-text install_txt,
    used by mbsys_kmbes_extract_platform() below. install_txt is a series of
    comma-delimited segments; most have the form "PREFIX:key1=val1;key2=
    val2;..." (e.g. "TRAI_TX1:N=0;X=4.221;Y=0.914;Z=6.225;R=0.060;P=-0.070;
    H=0.120;S=1.0") but a few are bare "KEY=value" (e.g. "SN=10055") or
    "PREFIX:freetext" with no key=value structure (e.g. "SYSTEM:EM 124"). A
    single '\n' may follow any comma as cosmetic formatting and is skipped
    when looking for the next segment's prefix. */

/* Finds the first install_txt segment beginning with the exact string
    prefix (e.g. "TRAI_TX1:" or "SN=") and returns the segment's remaining
    text (after prefix) in [*value_start, *value_end). Returns false if no
    such segment is found or install_txt has not been read yet. */
static bool mbsys_kmbes_iip_segment(void *store_ptr, const char *prefix, const char **value_start, const char **value_end) {
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;
  const size_t prefixlen = strlen(prefix);
  const char *p = (const char *)store->iip.install_txt;
  const char *const txt_end = p + sizeof(store->iip.install_txt);
  while (p < txt_end && *p != '\0') {
    const char *comma = memchr(p, ',', (size_t)(txt_end - p));
    const char *segend = comma != NULL ? comma : (const char *)memchr(p, '\0', (size_t)(txt_end - p));
    if (segend == NULL)
      segend = txt_end;
    if ((size_t)(segend - p) >= prefixlen && strncmp(p, prefix, prefixlen) == 0) {
      *value_start = p + prefixlen;
      *value_end = segend;
      return true;
    }
    p = comma != NULL ? comma + 1 : txt_end;
    if (p < txt_end && *p == '\n')
      p++;
  }
  return false;
}

/* Within a single install_txt segment's value range [start, end) (as
    returned by mbsys_kmbes_iip_segment()), locates the value of a ';'
    delimited "key=value" field. Returns false if the field is not present. */
static bool mbsys_kmbes_iip_field(const char *start, const char *end, const char *key, const char **value_start,
                                   size_t *value_len) {
  const size_t keylen = strlen(key);
  const char *p = start;
  while (p < end) {
    const char *semi = memchr(p, ';', (size_t)(end - p));
    const char *fieldend = semi != NULL ? semi : end;
    if ((size_t)(fieldend - p) > keylen && strncmp(p, key, keylen) == 0 && p[keylen] == '=') {
      *value_start = p + keylen + 1;
      *value_len = (size_t)(fieldend - *value_start);
      return true;
    }
    p = semi != NULL ? semi + 1 : end;
  }
  return false;
}

/* Parses a ';'-delimited "key=value" field within [start, end) as a double.
    Returns false if the field is absent or not parseable as a number. */
static bool mbsys_kmbes_iip_double(const char *start, const char *end, const char *key, double *value) {
  const char *value_start;
  size_t value_len;
  if (!mbsys_kmbes_iip_field(start, end, key, &value_start, &value_len) || value_len == 0)
    return false;
  char buffer[32];
  if (value_len >= sizeof(buffer))
    value_len = sizeof(buffer) - 1;
  memcpy(buffer, value_start, value_len);
  buffer[value_len] = '\0';
  return sscanf(buffer, "%lf", value) == 1;
}

/* Returns true if the ';'-delimited "U=" field within [start, end) is
    present and set to value (e.g. "ACTIVE", "PASSIVE" or "NOT_SET"). */
static bool mbsys_kmbes_iip_use(const char *start, const char *end, const char *value) {
  const char *value_start;
  size_t value_len;
  return mbsys_kmbes_iip_field(start, end, "U", &value_start, &value_len) && value_len == strlen(value) &&
         strncmp(value_start, value, value_len) == 0;
}

/* Returns true if the "U=" field within [start, end) marks the sensor as the
    one in use. An installation that takes the attitude velocity from a second
    motion sensor has "ACTIVE_EM" instead of "ACTIVE" on the ATTI line of the
    sensor whose heading, roll, pitch and heave are used, and "ACTIVE_VEL" on
    that of the other one. */
static bool mbsys_kmbes_iip_active(const char *start, const char *end) {
  return mbsys_kmbes_iip_use(start, end, "ACTIVE") || mbsys_kmbes_iip_use(start, end, "ACTIVE_EM");
}

/*--------------------------------------------------------------------*/
/* A Kongsberg installation can log #SKM (attitude/heading) samples from more
    than one physical sensor system - mbr_kemkmall_rd_skm() always assigns
    sensorSystem 0 to kind MB_DATA_NAV1 and sensorSystem 1 to kind
    MB_DATA_NAV2, with no guarantee that NAV1 is the one actually used by the
    sonar's own real-time processing. The #IIP installation datagram's
    free-text install_txt separately documents, per sensor, an ATTI_<n> line
    (1-based n) ending in "U=ACTIVE" or "U=PASSIVE" (or "U=NOT_SET", or see
    mbsys_kmbes_iip_active()); ATTI_1 corresponds to MB_DATA_NAV1
    (sensorSystem 0) and ATTI_2 to MB_DATA_NAV2 (sensorSystem 1). This parses
    install_txt once (caching the result in store->active_attitude_system) and
    returns MB_DATA_NAV1 or MB_DATA_NAV2 according to whichever ATTI_<n> line
    is marked active, or -1 if install_txt has not been read yet or no line is
    marked active. The samples of this sensor are used when a raw file is
    read, and by mbpreprocess unless the user chooses others with the options
    --nav-async, --heading-async and --attitude-async, for an installation
    whose #IIP tagging cannot be trusted. */
int mbsys_kmbes_active_attitude_system(void *store_ptr) {
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  if (store->active_attitude_system == -1) {
    const char *start;
    const char *end;
    if (mbsys_kmbes_iip_segment(store, "ATTI_1:", &start, &end) && mbsys_kmbes_iip_active(start, end))
      store->active_attitude_system = MB_DATA_NAV1;
    if (mbsys_kmbes_iip_segment(store, "ATTI_2:", &start, &end) && mbsys_kmbes_iip_active(start, end))
      store->active_attitude_system = MB_DATA_NAV2;
  }

  return store->active_attitude_system;
}

/*--------------------------------------------------------------------*/
/* The same for the navigation in the #SKM samples: MB_DATA_NAV1 or MB_DATA_NAV2,
    or -1. This is the active attitude system, unless the installation has a second
    motion sensor for the velocity ("U=ACTIVE_VEL"): the samples of that one hold
    positions, while those of the "ACTIVE_EM" sensor need not (an EM304 of 2021 logs
    only its heading, roll, pitch and heave). */
int mbsys_kmbes_active_navigation_system(void *store_ptr) {
  const char *start;
  const char *end;
  if (mbsys_kmbes_iip_segment(store_ptr, "ATTI_1:", &start, &end) && mbsys_kmbes_iip_use(start, end, "ACTIVE_VEL"))
    return MB_DATA_NAV1;
  if (mbsys_kmbes_iip_segment(store_ptr, "ATTI_2:", &start, &end) && mbsys_kmbes_iip_use(start, end, "ACTIVE_VEL"))
    return MB_DATA_NAV2;
  return mbsys_kmbes_active_attitude_system(store_ptr);
}

/*--------------------------------------------------------------------*/
/* Returns true if the current #SPO (MB_DATA_NAV) or #CPO (MB_DATA_NAV3) datagram
    comes from the position system that the sonar uses (bit 0 of the sensor status),
    and gives the time of the position in any case: the time from the sensor if the
    sonar uses that one (bit 9), or else the time of the datagram. */
bool mbsys_kmbes_active_position(void *store_ptr, double *time_d) {
  const struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;
  const struct mbsys_kmbes_spo *spo = &store->spo;
  const struct mbsys_kmbes_cpo *cpo = &store->cpo;
  const bool is_cpo = store->kind == MB_DATA_NAV3;
  const unsigned short sensor_status = is_cpo ? cpo->cmnPart.sensorStatus : spo->cmnPart.sensorStatus;
  if (sensor_status & 0x0200) {
    *time_d = is_cpo ? cpo->sensorData.timeFromSensor_sec + 0.000000001 * cpo->sensorData.timeFromSensor_nanosec
                     : spo->sensorData.timeFromSensor_sec + 0.000000001 * spo->sensorData.timeFromSensor_nanosec;
  }
  else {
    const struct mbsys_kmbes_header *header = is_cpo ? &cpo->header : &spo->header;
    *time_d = header->time_sec + 0.000000001 * header->time_nanosec;
  }
  return sensor_status & 0x0001;
}

/*--------------------------------------------------------------------*/
/* Gives the delayed heave (m) in the samples of the current #SKM datagram (MB_DATA_NAV1
    or MB_DATA_NAV2), with the sign of the heave from mb_extract_nnav(), and the times it
    is valid for: motion sensors calculate it from the motion before and after a time, and
    send it about two minutes later. Returns the number of values. This is 0 for sensors
    without a delayed heave, and less than the number of samples if values are repeated or,
    in damaged data, not possible. */
int mbsys_kmbes_delayed_heave(void *store_ptr, int nmax, double *time_d, double *heave) {
  const struct mbsys_kmbes_skm *skm = &((struct mbsys_kmbes_struct *)store_ptr)->skm;
  int n = 0;
  if (skm->infoPart.sensorDataContents & 0x0040) {
    for (int i = 0; i < skm->infoPart.numSamplesArray && n < nmax; i++) {
      const struct mbsys_kmbes_skm_sample *sample = &skm->sample[i];
      const double sample_time_d = sample->delayedHeave.time_sec + 0.000000001 * sample->delayedHeave.time_nanosec;
      if (sample->delayedHeave.time_sec > 0 && !(sample->KMdefault.status & 0x00000040)
          && fabs(sample->delayedHeave.delayedHeave_m) < 100.0
          && (n == 0 || sample_time_d != time_d[n - 1])) {
        time_d[n] = sample_time_d;
        heave[n] = sample->delayedHeave.delayedHeave_m;
        n++;
      }
    }
  }
  return n;
}
/*--------------------------------------------------------------------*/
/* Returns the speed of a #SPO or #CPO datagram (m/s), or 0.0 if it has none (-1 or 65535), so that the
    speed is calculated from the positions. */
double mbsys_kmbes_logged_speed(double speed) {
  return speed > 0.0 && speed < 65535.0 ? speed : 0.0;
}

/*--------------------------------------------------------------------*/
/* Constructs a platform model from the #IIP installation datagram's
    install_txt free text, following the pattern of
    mbsys_simrad3_extract_platform(). The multibeam sensor's two offsets come
    from the TRAI_TX1/TRAI_RX1 lines (transmit/receive transducer; model name
    from the SYSTEM line); up to three position sensors come from the
    POSI_1/POSI_2/POSI_3 lines; up to two motion (attitude) sensors come from
    the ATTI_1/ATTI_2 lines; the depth sensor of an underwater vehicle comes
    from the DPHI line. Whichever POSI_n/ATTI_n line is marked
    "U=ACTIVE" selects the platform's primary source of
    position/heading/rollpitch/heave. install_txt reports offsets in
    Kongsberg's own SCS convention (X=forward, Y=starboard, Z=down); as in
    mbsys_simrad3_extract_platform(), these are swapped/negated to match
    MB-System's platform convention. */
int mbsys_kmbes_extract_platform(int verbose, void *mbio_ptr, void *store_ptr, int *kind, void **platform_ptr, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:        %d\n", verbose);
    fprintf(stderr, "dbg2       mbio_ptr:       %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:      %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       platform_ptr:   %p\n", (void *)platform_ptr);
    fprintf(stderr, "dbg2       *platform_ptr:  %p\n", (void *)*platform_ptr);
  }

  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  int status = MB_SUCCESS;

  /* if needed allocate a new platform structure */
  if (*platform_ptr == NULL) {
    status = mb_platform_init(verbose, (void **)platform_ptr, error);
  }

  if (*platform_ptr != NULL && store->iip.install_txt[0] != '\0') {
    struct mb_platform_struct *platform = (struct mb_platform_struct *)(*platform_ptr);

    const char *value_start;
    const char *value_end;

    /* look for multibeam sensor, add it if necessary */
    int sensor_multibeam = -1;
    for (int isensor = 0; isensor < platform->num_sensors && sensor_multibeam < 0; isensor++) {
      if (platform->sensors[isensor].type == MB_SENSOR_TYPE_SONAR_MULTIBEAM) {
        sensor_multibeam = isensor;
      }
    }
    if (sensor_multibeam < 0) {
      mb_longname multibeam_model;
      strcpy(multibeam_model, "Unknown");
      if (mbsys_kmbes_iip_segment(store, "SYSTEM:", &value_start, &value_end)) {
        size_t len = (size_t)(value_end - value_start);
        if (len >= sizeof(multibeam_model))
          len = sizeof(multibeam_model) - 1;
        memcpy(multibeam_model, value_start, len);
        multibeam_model[len] = '\0';
      }
      const int capability1 = MB_SENSOR_CAPABILITY1_NONE;
      const int capability2 = MB_SENSOR_CAPABILITY2_TOPOGRAPHY_MULTIBEAM + MB_SENSOR_CAPABILITY2_BACKSCATTER_MULTIBEAM;
      const int num_offsets = 2;
      const int num_time_latency = 0;
      status = mb_platform_add_sensor(verbose, (void *)platform, MB_SENSOR_TYPE_SONAR_MULTIBEAM, multibeam_model, "Kongsberg",
                                      NULL, capability1, capability2, num_offsets, num_time_latency, error);
      if (status == MB_SUCCESS) {
        sensor_multibeam = platform->num_sensors - 1;
      }
    }
    if (sensor_multibeam >= 0 && status == MB_SUCCESS) {
      platform->source_bathymetry = sensor_multibeam;
      platform->source_backscatter = sensor_multibeam;

      if (platform->sensors[sensor_multibeam].num_offsets > 0 &&
          mbsys_kmbes_iip_segment(store, "TRAI_TX1:", &value_start, &value_end)) {
        double x = 0.0, y = 0.0, z = 0.0, r = 0.0, p = 0.0, h = 0.0;
        mbsys_kmbes_iip_double(value_start, value_end, "X", &x);
        mbsys_kmbes_iip_double(value_start, value_end, "Y", &y);
        mbsys_kmbes_iip_double(value_start, value_end, "Z", &z);
        mbsys_kmbes_iip_double(value_start, value_end, "R", &r);
        mbsys_kmbes_iip_double(value_start, value_end, "P", &p);
        mbsys_kmbes_iip_double(value_start, value_end, "H", &h);
        status = mb_platform_set_sensor_offset(verbose, (void *)platform, sensor_multibeam, 0, y, x, -z, h, r, p, error);
      }
      if (status == MB_SUCCESS && platform->sensors[sensor_multibeam].num_offsets > 1 &&
          mbsys_kmbes_iip_segment(store, "TRAI_RX1:", &value_start, &value_end)) {
        double x = 0.0, y = 0.0, z = 0.0, r = 0.0, p = 0.0, h = 0.0;
        mbsys_kmbes_iip_double(value_start, value_end, "X", &x);
        mbsys_kmbes_iip_double(value_start, value_end, "Y", &y);
        mbsys_kmbes_iip_double(value_start, value_end, "Z", &z);
        mbsys_kmbes_iip_double(value_start, value_end, "R", &r);
        mbsys_kmbes_iip_double(value_start, value_end, "P", &p);
        mbsys_kmbes_iip_double(value_start, value_end, "H", &h);
        status = mb_platform_set_sensor_offset(verbose, (void *)platform, sensor_multibeam, 1, y, x, -z, h, r, p, error);
      }
    }

    /* position sensors POSI_1/POSI_2/POSI_3 -> source_position1/2/3 */
    const char *const posi_prefix[3] = {"POSI_1:", "POSI_2:", "POSI_3:"};
    int *const source_position_n[3] = {&platform->source_position1, &platform->source_position2,
                                        &platform->source_position3};
    for (int i = 0; i < 3 && status == MB_SUCCESS; i++) {
      if (!mbsys_kmbes_iip_segment(store, posi_prefix[i], &value_start, &value_end))
        continue;
      if (*source_position_n[i] < 0) {
        const int capability1 = MB_SENSOR_CAPABILITY1_POSITION;
        const int capability2 = MB_SENSOR_CAPABILITY2_NONE;
        status = mb_platform_add_sensor(verbose, (void *)platform, MB_SENSOR_TYPE_POSITION, NULL, NULL, NULL, capability1,
                                        capability2, 1, 0, error);
        if (status == MB_SUCCESS)
          *source_position_n[i] = platform->num_sensors - 1;
      }
      if (status == MB_SUCCESS && *source_position_n[i] >= 0 &&
          platform->sensors[*source_position_n[i]].num_offsets == 1) {
        double x = 0.0, y = 0.0, z = 0.0;
        mbsys_kmbes_iip_double(value_start, value_end, "X", &x);
        mbsys_kmbes_iip_double(value_start, value_end, "Y", &y);
        mbsys_kmbes_iip_double(value_start, value_end, "Z", &z);
        status = mb_platform_set_sensor_offset(verbose, (void *)platform, *source_position_n[i], 0, y, x, -z, 0.0, 0.0, 0.0,
                                               error);
      }
      if (status == MB_SUCCESS && mbsys_kmbes_iip_active(value_start, value_end)) {
        platform->source_position = *source_position_n[i];
      }
    }

    /* motion/attitude sensors ATTI_1/ATTI_2 -> source_rollpitch1/2 */
    const char *const atti_prefix[2] = {"ATTI_1:", "ATTI_2:"};
    int *const source_rollpitch_n[2] = {&platform->source_rollpitch1, &platform->source_rollpitch2};
    for (int i = 0; i < 2 && status == MB_SUCCESS; i++) {
      if (!mbsys_kmbes_iip_segment(store, atti_prefix[i], &value_start, &value_end))
        continue;
      if (*source_rollpitch_n[i] < 0) {
        const int capability1 = MB_SENSOR_CAPABILITY1_ROLLPITCH + MB_SENSOR_CAPABILITY1_HEADING + MB_SENSOR_CAPABILITY1_HEAVE;
        const int capability2 = MB_SENSOR_CAPABILITY2_NONE;
        status = mb_platform_add_sensor(verbose, (void *)platform, MB_SENSOR_TYPE_VRU, NULL, NULL, NULL, capability1,
                                        capability2, 1, 0, error);
        if (status == MB_SUCCESS)
          *source_rollpitch_n[i] = platform->num_sensors - 1;
      }
      if (status == MB_SUCCESS && *source_rollpitch_n[i] >= 0 &&
          platform->sensors[*source_rollpitch_n[i]].num_offsets == 1) {
        double x = 0.0, y = 0.0, z = 0.0, r = 0.0, p = 0.0, h = 0.0;
        mbsys_kmbes_iip_double(value_start, value_end, "X", &x);
        mbsys_kmbes_iip_double(value_start, value_end, "Y", &y);
        mbsys_kmbes_iip_double(value_start, value_end, "Z", &z);
        mbsys_kmbes_iip_double(value_start, value_end, "R", &r);
        mbsys_kmbes_iip_double(value_start, value_end, "P", &p);
        mbsys_kmbes_iip_double(value_start, value_end, "H", &h);
        /* The R, H and P of an ATTI_n line are corrections that Kongsberg adds to the angles the
            sensor measures to get vessel angles (checked against #SKM data and GSF roll, pitch
            and heading). The platform model instead gives the orientation of the sensor
            relative to the platform, which is subtracted, so the angles are negated here. */
        status = mb_platform_set_sensor_offset(verbose, (void *)platform, *source_rollpitch_n[i], 0, y, x, -z, -h, -r, -p, error);
      }
      if (status == MB_SUCCESS && mbsys_kmbes_iip_active(value_start, value_end)) {
        platform->source_rollpitch = *source_rollpitch_n[i];
        platform->source_heading = *source_rollpitch_n[i];
        platform->source_heave = *source_rollpitch_n[i];
      }
    }

    /* depth sensor DPHI (pressure sensor of an underwater vehicle) -> source_depth1, used if active.
        It is the last one, so that the numbers of the other sensors are the same with and without
        it. The depths in the #SDE datagrams are taken as those at the place of this sensor. All
        data seen so far have X=0;Y=0;Z=0 here, so whether they are, or have been corrected for
        X, Y and Z, is not known. */
    if (status == MB_SUCCESS && mbsys_kmbes_iip_segment(store, "DPHI:", &value_start, &value_end) &&
        mbsys_kmbes_iip_active(value_start, value_end)) {
      if (platform->source_depth1 < 0) {
        const int capability1 = MB_SENSOR_CAPABILITY1_DEPTH;
        const int capability2 = MB_SENSOR_CAPABILITY2_NONE;
        status = mb_platform_add_sensor(verbose, (void *)platform, MB_SENSOR_TYPE_PRESSURE, NULL, NULL, NULL, capability1,
                                        capability2, 1, 0, error);
        if (status == MB_SUCCESS)
          platform->source_depth1 = platform->num_sensors - 1;
      }
      if (status == MB_SUCCESS && platform->source_depth1 >= 0 &&
          platform->sensors[platform->source_depth1].num_offsets == 1) {
        double x = 0.0, y = 0.0, z = 0.0;
        mbsys_kmbes_iip_double(value_start, value_end, "X", &x);
        mbsys_kmbes_iip_double(value_start, value_end, "Y", &y);
        mbsys_kmbes_iip_double(value_start, value_end, "Z", &z);
        status = mb_platform_set_sensor_offset(verbose, (void *)platform, platform->source_depth1, 0, y, x, -z, 0.0, 0.0, 0.0,
                                               error);
      }
      if (status == MB_SUCCESS)
        platform->source_depth = platform->source_depth1;
    }

    /* print platform */
    if (verbose >= 2) {
      status = mb_platform_print(verbose, (void *)platform, error);
    }
  }
  else if (*platform_ptr == NULL) {
    *error = MB_ERROR_OPEN_FAIL;
    status = MB_FAILURE;
    fprintf(stderr, "\nUnable to initialize platform offset structure\n");
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:           %d\n", *kind);
    fprintf(stderr, "dbg2       platform_ptr:   %p\n", (void *)platform_ptr);
    fprintf(stderr, "dbg2       *platform_ptr:  %p\n", (void *)*platform_ptr);
    fprintf(stderr, "dbg2       error:          %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:         %d\n", status);
  }

  return (status);
}

/*--------------------------------------------------------------------*/
int mbsys_kmbes_dimensions(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int *nbath, int *namp, int *nss,
                           int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  /* get data kind */
  *kind = store->kind;

  /* extract data from structure */
  if (*kind == MB_DATA_DATA) {
    /* get beam and pixel numbers */
    *nbath = store->num_soundings;
    *namp = store->num_soundings;
    *nss = store->num_pixels;
  }
  else {
    /* get beam and pixel numbers */
    *nbath = 0;
    *namp = 0;
    *nss = 0;
  }

  const int status = MB_SUCCESS;

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:       %d\n", *kind);
    fprintf(stderr, "dbg2       nbath:      %d\n", *nbath);
    fprintf(stderr, "dbg2       namp:       %d\n", *namp);
    fprintf(stderr, "dbg2       nss:        %d\n", *nss);
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_pingnumber(int verbose, void *mbio_ptr, unsigned int *pingnumber, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
  }

  /* get mbio descriptor */
  struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)mb_io_ptr->store_data;

  /* extract data from structure */
  if (store->kind == MB_DATA_DATA) {
    *pingnumber = store->mrz[0].cmnPart.pingCnt;
  }
  else if (store->kind == MB_DATA_WATER_COLUMN) {
    *pingnumber = store->mwc_pingCnt;
  }

  const int status = MB_SUCCESS;

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       pingnumber: %d\n", *pingnumber);
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_sonartype(int verbose, void *mbio_ptr, void *store_ptr, int *sonartype, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  // struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  /* get sonar type */
  *sonartype = MB_TOPOGRAPHY_TYPE_ECHOSOUNDER;  // TODO: review this setting

  const int status = MB_SUCCESS;

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       sonartype:  %d\n", *sonartype);
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_sidescantype(int verbose, void *mbio_ptr, void *store_ptr, int *ss_type, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  // struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  /* get sidescan type */
  *ss_type = MB_SIDESCAN_LOGARITHMIC;

  const int status = MB_SUCCESS;

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       ss_type:    %d\n", *ss_type);
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
/* Convert a heading, roll and pitch measured by the platform's heading and
    attitude sensors into the platform (vessel) frame using the platform model.
    The roll and pitch are always converted. The heading is only converted if
    convert_heading is true, since a heading taken from the MRZ datagram is already
    the vessel heading. If platform is NULL, or the conversion fails, the values
    are returned unchanged. */
static void mbsys_kmbes_platform_orientation(int verbose, struct mb_platform_struct *platform, bool convert_heading,
                                              double heading, double roll, double pitch, double *platform_heading,
                                              double *platform_roll, double *platform_pitch) {
  *platform_heading = heading;
  *platform_roll = roll;
  *platform_pitch = pitch;
  if (platform != NULL) {
    double h;
    double r;
    double p;
    int orientation_error = MB_ERROR_NO_ERROR;
    if (mb_platform_orientation(verbose, (void *)platform, heading, roll, pitch, &h, &r, &p, &orientation_error)
        == MB_SUCCESS) {
      *platform_roll = r;
      *platform_pitch = p;
      if (convert_heading)
        *platform_heading = h;
    }
  }
}

/*--------------------------------------------------------------------*/
/* Return true if values interpolated from the n samples at sample_time_d can be
    used at time_d: not before the first or after the last sample, and not between
    two samples more than gap_max seconds apart (0 = no limit: always true). The
    index jsample is that returned by the mb_linear_interp functions for time_d. */
static bool mbsys_kmbes_samples_usable(const double *sample_time_d, int n, int jsample, double time_d, double gap_max) {
  if (gap_max <= 0.0)
    return true;
  if (n < 2 || time_d < sample_time_d[0] || time_d > sample_time_d[n - 1])
    return false;
  const int after = jsample < n ? jsample : n - 1;
  return sample_time_d[after] - sample_time_d[after - 1] <= gap_max;
}

/*--------------------------------------------------------------------*/
/* Return true if the installation text has an active depth sensor (DPHI), as on an
    underwater vehicle: the depth of this sensor gives the water level and the depth of the sonar. */
static bool mbsys_kmbes_depth_sensor_active(void *store_ptr) {
  const char *start;
  const char *end;
  return mbsys_kmbes_iip_segment(store_ptr, "DPHI:", &start, &end) && mbsys_kmbes_iip_active(start, end);
}

/*--------------------------------------------------------------------*/
/* Get the heave (m, positive down) that the sonar used for a swath, which is part of the
    transducer depth logged in the MRZ. The MRZ has the height of the water level relative to
    the vessel reference point at the time of the swath, which is the static one of the
    installation (SWLZ) minus this heave. Return false if the heave is not known: without
    installation text, with a damaged height of the water level, or with a depth sensor (DPHI), whose
    depth changes the water level. */
static bool mbsys_kmbes_sonar_heave(void *store_ptr, const struct mbsys_kmbes_mrz *mrz, double *heave) {
  if (mbsys_kmbes_depth_sensor_active(store_ptr))
    return false;
  const char *start;
  const char *end;
  double water_level;
  if (!mbsys_kmbes_iip_segment(store_ptr, "EMXI:", &start, &end) || !mbsys_kmbes_iip_double(start, end, "SWLZ", &water_level))
    return false;
  *heave = water_level - mrz->pingInfo.z_waterLevelReRefPoint_m;
  return isfinite(*heave);
}

/*--------------------------------------------------------------------*/
/* Get the height (m, positive down) of the transmit array relative to the vessel reference point
    at the given roll and pitch of the vessel (degrees), from its place in the installation text.
    The text of an EM2040 also has the place of the middle sector relative to the array (ICX,
    ICY, ICZ), in the axes of the array, which can be mounted backwards (H = 180). With
    middle_sector the height is that of this sector: the transducer depth logged in the MRZ is this
    height minus that of the water level. Return false if the text has no transmit array or, for
    the middle sector, a second one. */
static bool mbsys_kmbes_transmitter_height(void *store_ptr, bool middle_sector, double roll, double pitch,
                                           double *height) {
  const char *start;
  const char *end;
  double x;
  double y;
  double z;
  if ((middle_sector && mbsys_kmbes_iip_segment(store_ptr, "TRAI_TX2:", &start, &end))
      || !mbsys_kmbes_iip_segment(store_ptr, "TRAI_TX1:", &start, &end) || !mbsys_kmbes_iip_double(start, end, "X", &x)
      || !mbsys_kmbes_iip_double(start, end, "Y", &y) || !mbsys_kmbes_iip_double(start, end, "Z", &z))
    return false;
  if (middle_sector) {
    double heading = 0.0;
    double sector_x = 0.0;
    double sector_y = 0.0;
    double sector_z = 0.0;
    mbsys_kmbes_iip_double(start, end, "H", &heading);
    mbsys_kmbes_iip_double(start, end, "ICX", &sector_x);
    mbsys_kmbes_iip_double(start, end, "ICY", &sector_y);
    mbsys_kmbes_iip_double(start, end, "ICZ", &sector_z);
    x += sector_x * cos(DTR * heading) - sector_y * sin(DTR * heading);
    y += sector_x * sin(DTR * heading) + sector_y * cos(DTR * heading);
    z += sector_z;
  }
  *height = -x * sin(DTR * pitch) + (y * sin(DTR * roll) + z * cos(DTR * roll)) * cos(DTR * pitch);
  return true;
}

/*--------------------------------------------------------------------*/
/* Get the depth (m) of the transmit array that a sonar with a depth sensor used for the soundings
    of a swath logged at time_d: the height of the array on the vehicle minus that of the water
    level, to which the soundings are relative. The transducer depth logged in the MRZ is not this
    one, but as if taken 0.2 to 0.3 s after the ping. Like the sonar, use the installation text and
    the motion samples in the file, which the reader keeps, and not the platform model and the
    attitude, which the user can change (roll and pitch of the vessel, only used if the motion
    samples that the reader keeps do not reach this time: at the start of a file, or if the clock of
    the sonar was wrong). Return false without depth sensor. */
static bool mbsys_kmbes_sonar_depth(int verbose, void *mbio_ptr, void *store_ptr, const struct mbsys_kmbes_mrz *mrz,
                                    double time_d, double roll, double pitch, double *depth) {
  if (!mbsys_kmbes_depth_sensor_active(store_ptr))
    return false;
  const struct mb_io_struct *mb_io_ptr = (const struct mb_io_struct *)mbio_ptr;
  const int n = mb_io_ptr->nattitude;
  double sonar_heave;
  double sonar_roll;
  double sonar_pitch;
  int interp_error = MB_ERROR_NO_ERROR;
  if (n > 1 && time_d >= mb_io_ptr->attitude_time_d[0]
      && time_d <= mb_io_ptr->attitude_time_d[n - 1] + MBSYS_KMBES_TIME_LATENCY_MAX
      && mb_attint_interp(verbose, mbio_ptr, time_d, &sonar_heave, &sonar_roll, &sonar_pitch, &interp_error) == MB_SUCCESS) {
    const char *start;
    const char *end;
    double offset;
    const bool second = mbsys_kmbes_active_attitude_system(store_ptr) == MB_DATA_NAV2;
    const bool found = mbsys_kmbes_iip_segment(store_ptr, second ? "ATTI_2:" : "ATTI_1:", &start, &end);
    roll = sonar_roll + (found && mbsys_kmbes_iip_double(start, end, "R", &offset) ? offset : 0.0);
    pitch = sonar_pitch + (found && mbsys_kmbes_iip_double(start, end, "P", &offset) ? offset : 0.0);
  }
  double height;
  if (!mbsys_kmbes_transmitter_height(store_ptr, false, roll, pitch, &height))
    return false;
  *depth = height - mrz->pingInfo.z_waterLevelReRefPoint_m;
  return true;
}

/*--------------------------------------------------------------------*/
/* Get the depth (m) that the depth sensor (DPHI) of a vehicle had at the time of a swath: its height
    (positive down) relative to the vessel reference point, from its place in the installation text and
    the roll and pitch of the vehicle (degrees), minus that of the water level in the MRZ, which the
    sonar calculated from this depth. Return false without depth sensor. */
static bool mbsys_kmbes_depth_sensor_depth(void *store_ptr, const struct mbsys_kmbes_mrz *mrz, double roll, double pitch,
                                           double *depth) {
  const char *start;
  const char *end;
  double x;
  double y;
  double z;
  if (!mbsys_kmbes_depth_sensor_active(store_ptr) || !mbsys_kmbes_iip_segment(store_ptr, "DPHI:", &start, &end)
      || !mbsys_kmbes_iip_double(start, end, "X", &x) || !mbsys_kmbes_iip_double(start, end, "Y", &y)
      || !mbsys_kmbes_iip_double(start, end, "Z", &z))
    return false;
  *depth = -x * sin(DTR * pitch) + (y * sin(DTR * roll) + z * cos(DTR * roll)) * cos(DTR * pitch)
           - mrz->pingInfo.z_waterLevelReRefPoint_m;
  return true;
}

/*--------------------------------------------------------------------*/
/* Return true if the samples of the sensordepth array cannot show how the depth changes with
    the heave at time_d, during a ping: they are too far apart, as those of an fnv file with
    one for each ping, or time_d is before the first or after the last one. */
static bool mbsys_kmbes_sensordepth_coarse(int verbose, const struct mb_preprocess_struct *pars, double time_d) {
  const double gap_max = 0.25; /* s */
  double sensordepth;
  int jsensordepth = 0;
  int interp_error = MB_ERROR_NO_ERROR;
  mb_linear_interp(verbose, pars->sensordepth_time_d - 1, pars->sensordepth_sensordepth - 1, pars->n_sensordepth, time_d,
                   &sensordepth, &jsensordepth, &interp_error);
  return !mbsys_kmbes_samples_usable(pars->sensordepth_time_d, pars->n_sensordepth, jsensordepth, time_d, gap_max);
}

/*--------------------------------------------------------------------*/
/* Interpolate the heading array at time_d. Return false, with the heading left
    unchanged, if there is no heading array or if its samples cannot be used at
    time_d (see above). */
static bool mbsys_kmbes_interp_heading(int verbose, const struct mb_preprocess_struct *pars, double time_d,
                                       double gap_max, double *heading) {
  if (pars->n_heading <= 0)
    return false;
  double array_heading;
  int jheading = 0;
  int interp_error = MB_ERROR_NO_ERROR;
  mb_linear_interp_heading(verbose, pars->heading_time_d - 1, pars->heading_heading - 1, pars->n_heading, time_d,
                           &array_heading, &jheading, &interp_error);
  if (!mbsys_kmbes_samples_usable(pars->heading_time_d, pars->n_heading, jheading, time_d, gap_max))
    return false;
  *heading = array_heading;
  return true;
}

/*--------------------------------------------------------------------*/
/* Get the orientation of the platform at time_d, when a sector fires or an echo arrives. The
    values interpolated from the attitude and heading arrays are those of the sensors, which are
    converted to the platform frame if a platform model is defined. Without attitude array, and
    where the samples of the heading array cannot be used (see above), take the sensor values at
    the ping time. Return false if the samples of the attitude array cannot be used at time_d. */
static bool mbsys_kmbes_beam_orientation(int verbose, const struct mb_preprocess_struct *pars,
                                         struct mb_platform_struct *platform, const mb_3D_orientation *ping_sensors,
                                         double heading_gap_max, double time_d, mb_3D_orientation *orientation) {
  double heading = ping_sensors->heading;
  double roll = ping_sensors->roll;
  double pitch = ping_sensors->pitch;
  int jattitude = 0;
  int interp_error = MB_ERROR_NO_ERROR;
  if (pars->n_attitude > 0) {
    mb_linear_interp(verbose, pars->attitude_time_d - 1, pars->attitude_roll - 1, pars->n_attitude, time_d, &roll,
                     &jattitude, &interp_error);
    mb_linear_interp(verbose, pars->attitude_time_d - 1, pars->attitude_pitch - 1, pars->n_attitude, time_d, &pitch,
                     &jattitude, &interp_error);
  }
  const bool heading_from_array = mbsys_kmbes_interp_heading(verbose, pars, time_d, heading_gap_max, &heading);
  mbsys_kmbes_platform_orientation(verbose, platform, heading_from_array, heading, roll, pitch, &orientation->heading,
                                   &orientation->roll, &orientation->pitch);
  return mbsys_kmbes_samples_usable(pars->attitude_time_d, pars->n_attitude, jattitude, time_d, pars->attitude_gap_max);
}

/*--------------------------------------------------------------------*/
/* Get the horizontal displacement (m) of the sonar reference point from the vessel
    reference point (the platform origin), in the heading-aligned surface coordinate
    system. The alongtrack position of a sounding is set by the transmit array and the
    acrosstrack position by the receive array, so the sonar reference point is taken to be
    at the alongtrack position of the transmit array (the first offset of the sensor) and
    the acrosstrack position of the receive array (the second one). */
static void mbsys_kmbes_sonar_lever(int verbose, struct mb_platform_struct *platform, int sensor, double roll,
                                    double pitch, double *acrosstrack, double *alongtrack) {
  const int rx_array = platform->sensors[sensor].num_offsets > 1 ? 1 : 0;
  double lever_x;
  double lever_y;
  double lever_z;
  int error = MB_ERROR_NO_ERROR;
  mb_platform_lever_origin(verbose, (void *)platform, sensor, 0, 0.0, roll, pitch, &lever_x, &lever_y, &lever_z, &error);
  *alongtrack = lever_y;
  mb_platform_lever_origin(verbose, (void *)platform, sensor, rx_array, 0.0, roll, pitch, &lever_x, &lever_y, &lever_z,
                           &error);
  *acrosstrack = lever_x;
}

/*--------------------------------------------------------------------*/
/* Get the angular offsets of a transducer array of the sonar in the form that mb_beaudoin()
    needs. If the array is mounted backwards, with a heading of about 180 degrees, these are
    the offsets without the 180 degrees in the heading, so that the roll and pitch offsets
    apply to axes that point the other way, and the sign of the steering angles changes (-1). */
static mb_3D_orientation mbsys_kmbes_array_align(const struct mb_sensor_struct *sensor, int array, int *sign) {
  mb_3D_orientation align;
  align.heading = sensor->offsets[array].attitude_offset_heading;
  align.roll = sensor->offsets[array].attitude_offset_roll;
  align.pitch = sensor->offsets[array].attitude_offset_pitch;
  *sign = 1;

  /* map headings to [-180, 180] so that a forward mount such as 359.83 degrees is not
      mistaken for a reverse mount */
  if (align.heading > 180.0)
    align.heading -= 360.0;
  else if (align.heading < -180.0)
    align.heading += 360.0;

  if (align.heading > 100.0 || align.heading < -100.0) {
    align.heading -= 180.0;
    if (align.heading < 0.0)
      align.heading += 360.0;
    align.roll = -align.roll;
    align.pitch = -align.pitch;
    *sign = -1;
  }
  return align;
}

/*--------------------------------------------------------------------*/
/* Move a position from the navigation sensor and a depth from the depth sensor to the
    vessel reference point (the platform origin), given the orientation of the platform. If
    the navigation sensor is the sonar, the position is that of the sonar reference point,
    as MB-System reports it. If the platform has no depth sensor, the depth is that of the
    sonar (the transmit array). */
static void mbsys_kmbes_position_to_origin(int verbose, const struct mb_preprocess_struct *pars,
                                           struct mb_platform_struct *platform, const mb_3D_orientation *orientation,
                                           double *lon, double *lat, double *depth) {
  const double navlon = *lon;
  const double navlat = *lat;
  int error = MB_ERROR_NO_ERROR;
  if (mb_platform_position_platform(verbose, (void *)platform, -1, 0, navlon, navlat, *depth, orientation->heading,
                                    orientation->roll, orientation->pitch, lon, lat, depth, &error) == MB_SUCCESS
      && platform->source_position == pars->target_sensor) {
    double acrosstrack;
    double alongtrack;
    double dlon;
    double dlat;
    mbsys_kmbes_sonar_lever(verbose, platform, pars->target_sensor, orientation->roll, orientation->pitch, &acrosstrack,
                            &alongtrack);
    mb_platform_displacement_to_lonlat(navlat, orientation->heading, -acrosstrack, -alongtrack, &dlon, &dlat);
    *lon = navlon + dlon;
    *lat = navlat + dlat;
  }
  if (platform->source_depth < 0) {
    double lever_east;
    double lever_north;
    double lever_up;
    mb_platform_lever_origin(verbose, (void *)platform, pars->target_sensor, 0, orientation->heading, orientation->roll,
                             orientation->pitch, &lever_east, &lever_north, &lever_up, &error);
    *depth += lever_up;
  }
}

/*--------------------------------------------------------------------*/
/* Interpolate the navigation and sensordepth arrays at time_d and move the values from
    the sensors to the vessel reference point (the platform origin), given the heading,
    roll and pitch of the platform at that time. The depth is 0.0 without sensordepth
    array. Return false if the navigation array does not cover time_d or its samples
    cannot be used at time_d (see above). */
static bool mbsys_kmbes_interp_origin(int verbose, const struct mb_preprocess_struct *pars,
                                      struct mb_platform_struct *platform, double time_d,
                                      const mb_3D_orientation *orientation, double *lon, double *lat, double *depth) {
  *lon = 0.0;
  *lat = 0.0;
  *depth = 0.0;
  int jnav = 0;
  int jsensordepth = 0;
  int interp_error = MB_ERROR_NO_ERROR;
  if (pars->n_sensordepth > 0)
    mb_linear_interp(verbose, pars->sensordepth_time_d - 1, pars->sensordepth_sensordepth - 1, pars->n_sensordepth,
                     time_d, depth, &jsensordepth, &interp_error);
  bool usable = pars->n_nav > 1 && time_d >= pars->nav_time_d[0] && time_d <= pars->nav_time_d[pars->n_nav - 1];
  if (usable) {
    mb_linear_interp_longitude(verbose, pars->nav_time_d - 1, pars->nav_lon - 1, pars->n_nav, time_d, lon, &jnav,
                               &interp_error);
    mb_linear_interp_latitude(verbose, pars->nav_time_d - 1, pars->nav_lat - 1, pars->n_nav, time_d, lat, &jnav,
                              &interp_error);
    usable = mbsys_kmbes_samples_usable(pars->nav_time_d, pars->n_nav, jnav, time_d, pars->nav_gap_max);
  }
  if (platform != NULL)
    mbsys_kmbes_position_to_origin(verbose, pars, platform, orientation, lon, lat, depth);
  if (pars->n_sensordepth <= 0)
    *depth = 0.0; /* without the lever arm of a depth sensor that measured nothing */
  return usable;
}

/*--------------------------------------------------------------------*/
/* State of the vessel at the time of a ping: the reference for the positions of the
    transducer arrays from mbsys_kmbes_array_position() */
struct mbsys_kmbes_ping_state {
  double time_d;
  mb_3D_orientation orientation; /* of the platform */
  double speed;                  /* m/s, used where the navigation array cannot be */
  double heave;
  bool position_usable;          /* longitude and latitude come from the navigation array */
  double longitude;              /* of the vessel reference point */
  double latitude;
  double depth;                  /* of the vessel reference point, from the sensordepth array */
};

/*--------------------------------------------------------------------*/
/* Get the position of a transducer array at time_d, when the platform has the given
    orientation, relative to the position of the vessel reference point at the ping time
    (m; x north, y east, z down). It is made of the way of the vessel since the ping
    time, the lever arm of the array (zero without a platform model) and the change of
    the sensordepth or, without sensordepth array or if its samples are too far apart, of
    the heave. */
static mb_3D_vector mbsys_kmbes_array_position(int verbose, const struct mb_preprocess_struct *pars,
                                               struct mb_platform_struct *platform, int array,
                                               const struct mbsys_kmbes_ping_state *ping, double time_d,
                                               const mb_3D_orientation *orientation) {
  mb_3D_vector position;
  double longitude;
  double latitude;
  double depth;
  int error = MB_ERROR_NO_ERROR;

  if (mbsys_kmbes_interp_origin(verbose, pars, platform, time_d, orientation, &longitude, &latitude, &depth)
      && ping->position_usable) {
    double mtodeglon;
    double mtodeglat;
    mb_coor_scale(verbose, ping->latitude, &mtodeglon, &mtodeglat);
    position.x = (latitude - ping->latitude) / mtodeglat;
    position.y = remainder(longitude - ping->longitude, 360.0) / mtodeglon;
  }
  else {
    position.x = ping->speed * (time_d - ping->time_d) * cos(DTR * ping->orientation.heading);
    position.y = ping->speed * (time_d - ping->time_d) * sin(DTR * ping->orientation.heading);
  }

  double heave = ping->heave;
  int jattitude = 0;
  if (pars->n_attitude > 0)
    mb_linear_interp(verbose, pars->attitude_time_d - 1, pars->attitude_heave - 1, pars->n_attitude, time_d, &heave,
                     &jattitude, &error);
  position.z = heave - ping->heave;

  /* the sensordepth changes with the heave, so that the heave must not be added to it */
  const bool heave_measured = heave != 0.0 || ping->heave != 0.0;
  if (pars->n_sensordepth > 0 && (!heave_measured || !mbsys_kmbes_sensordepth_coarse(verbose, pars, time_d)))
    position.z = depth - ping->depth;

  double lever_east;
  double lever_north;
  double lever_up;
  if (platform != NULL
      && mb_platform_lever_origin(verbose, (void *)platform, pars->target_sensor, array, orientation->heading,
                                  orientation->roll, orientation->pitch, &lever_east, &lever_north, &lever_up, &error)
             == MB_SUCCESS) {
    position.x += lever_north;
    position.y += lever_east;
    position.z -= lever_up;
  }
  return position;
}

/*--------------------------------------------------------------------*/
static double mbsys_kmbes_dot(mb_3D_vector a, mb_3D_vector b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

/*--------------------------------------------------------------------*/
/* Most files start with a ping that is older than their first motion sample, and samples can also
    be missing later. But the sonar had the motion when it calculated the soundings that are stored
    in the MRZ. The ray from the sonar to such a sounding, together with the angles to which the
    TX and RX arrays were steered, gives the pitch of the vessel when the sector fired and its
    roll when the echo arrived. The following functions get them for the beams that the attitude
    array does not cover. This is what they need of a swath: all of it is as logged and as in the
    installation text, because this is what the sonar used. */
struct mbsys_kmbes_stored_swath {
  struct mb_platform_struct *platform; /* made from the installation text */
  mb_3D_orientation sensors;           /* sensor values at the ping time (degrees) */
  mb_3D_orientation orientation;       /* of this platform at the ping time (degrees) */
  mb_3D_orientation tx_align;          /* see mbsys_kmbes_array_align() */
  mb_3D_orientation rx_align;
  int tx_sign;
  int rx_sign;
  double lever_acrosstrack;            /* start of the rays relative to the vessel reference point (m) */
  double lever_alongtrack;
  double lever_down;
  double start_depth;                  /* where the rays start in the sound speed profile (m) */
  double soundspeed;                   /* at the sonar (m/s) */
  void *profile;                       /* sound speed profile for mb_rt() */
};

/*--------------------------------------------------------------------*/
/* Return true if this can be the sound speed of water (m/s). With other values, from damaged data,
    mb_rt() may never end. */
static bool mbsys_kmbes_soundspeed_possible(double soundspeed) { return soundspeed > 1000.0 && soundspeed < 2000.0; }

/*--------------------------------------------------------------------*/
/* Change the times of the water column datagrams of a ping by the same amount as those of its swaths (s):
    the reader puts the datagrams of a file in order by their times. */
static void mbsys_kmbes_change_wc_time(struct mbsys_kmbes_struct *store, double time_change) {
  for (int imwc = 0; imwc < MBSYS_KMBES_MAX_NUM_MWC_DGMS; imwc++) {
    struct mbsys_kmbes_mwc *mwc = &store->mwc[imwc];
    if (mwc->cmnPart.rxFansPerPing > 0 && mwc->cmnPart.pingCnt == store->mwc_pingCnt) {
      const double time_d = (double)mwc->header.time_sec + MBSYS_KMBES_NANO * mwc->header.time_nanosec + time_change;
      mwc->header.time_sec = (unsigned int)floor(time_d);
      mwc->header.time_nanosec = (unsigned int)((time_d - (double)mwc->header.time_sec) * 1.0e9);
    }
  }
}

/*--------------------------------------------------------------------*/
/* Get the sound speed at the sonar for a swath (m/s). If the value in the data is not possible, take
    that of the swath before or, in the first one, that of the sound speed profile at the depth of the
    sonar. */
static double mbsys_kmbes_sonar_soundspeed(struct mbsys_kmbes_struct *store,
                                           const struct mbsys_kmbes_mrz_ping_info *ping_info) {
  if (mbsys_kmbes_soundspeed_possible(ping_info->soundSpeedAtTxDepth_mPerSec)) {
    store->sonar_soundspeed = ping_info->soundSpeedAtTxDepth_mPerSec;
    return store->sonar_soundspeed;
  }
  if (store->sonar_soundspeed > 0.0)
    return store->sonar_soundspeed;
  double soundspeed = 1500.0;
  for (int i = 0; i < store->svp.numSamples && i < MBSYS_KMBES_MAX_SVP_POINTS; i++) {
    if (mbsys_kmbes_soundspeed_possible(store->svp.sensorData[i].soundVelocity_mPerSec)) {
      soundspeed = store->svp.sensorData[i].soundVelocity_mPerSec;
      if (store->svp.sensorData[i].depth_m >= ping_info->txTransducerDepth_m)
        break;
    }
  }
  return soundspeed;
}

/*--------------------------------------------------------------------*/
/* Get the sound speed profile of the file for mb_rt(). Like in mbprocess it goes from the surface
    to 12000 m, and points that are not deeper than the one before are left out. Return NULL if
    there is none. */
static void *mbsys_kmbes_stored_profile(int verbose, const struct mbsys_kmbes_svp *svp) {
  double depth[MBSYS_KMBES_MAX_SVP_POINTS + 2];
  double velocity[MBSYS_KMBES_MAX_SVP_POINTS + 2];
  int n = 0;
  for (int i = 0; i < svp->numSamples && i < MBSYS_KMBES_MAX_SVP_POINTS; i++) {
    if (mbsys_kmbes_soundspeed_possible(svp->sensorData[i].soundVelocity_mPerSec)) {
      if (n == 0) {
        depth[0] = 0.0;
        velocity[0] = svp->sensorData[i].soundVelocity_mPerSec;
        n = 1;
      }
      if (svp->sensorData[i].depth_m > depth[n - 1] && svp->sensorData[i].depth_m <= 12000.0) {
        depth[n] = svp->sensorData[i].depth_m;
        velocity[n] = svp->sensorData[i].soundVelocity_mPerSec;
        n++;
      }
    }
  }
  if (n < 2)
    return NULL;
  if (depth[n - 1] < 12000.0) {
    depth[n] = 12000.0;
    velocity[n] = velocity[n - 1];
    n++;
  }
  void *profile = NULL;
  int error = MB_ERROR_NO_ERROR;
  return mb_rt_init(verbose, n, depth, velocity, &profile, &error) == MB_SUCCESS ? profile : NULL;
}

/*--------------------------------------------------------------------*/
/* Get the transmit sector of a sounding, or NULL if the number of the sector is wrong: the ping has
    no such sector. These soundings are read as null beams. */
static const struct mbsys_kmbes_mrz_tx_sector_info *mbsys_kmbes_tx_sector(const struct mbsys_kmbes_mrz *mrz,
                                                                          const struct mbsys_kmbes_mrz_sounding *sounding) {
  if (sounding->txSectorNumb >= mrz->pingInfo.numTxSectors)
    return NULL;
  return &mrz->sectorInfo[sounding->txSectorNumb];
}

/*--------------------------------------------------------------------*/
/* Find the ray from the sonar to a stored sounding: its angle from the vertical at the sonar (degrees)
    and its two way travel time (s). Return false if there is none. */
static bool mbsys_kmbes_stored_ray(const struct mbsys_kmbes_stored_swath *stored,
                                   const struct mbsys_kmbes_mrz_sounding *sounding, double *angle, double *ttime) {
  const double acrosstrack = sounding->y_reRefPoint_m - stored->lever_acrosstrack;
  const double alongtrack = sounding->x_reRefPoint_m - stored->lever_alongtrack;
  const double distance = sqrt(acrosstrack * acrosstrack + alongtrack * alongtrack);
  const double down = sounding->z_reRefPoint_m - stored->lever_down;
  const double range = sqrt(distance * distance + down * down);
  if (!(down > 0.0 && range < 1.0e5))
    return false;

  /* start with a straight line, and correct its direction and length until the ray ends at the
      sounding: refraction changes only little from one step to the next. As in mbprocess the
      angle belongs to the sound speed at the sonar, not to that of the profile. */
  const double direction = RTD * atan2(distance, down);
  double takeoff = direction;
  double time = range / stored->soundspeed;
  for (int step = 0; step < 20; step++) {
    double x;
    double z;
    double ray_time;
    int ray_status;
    int error = MB_ERROR_NO_ERROR;
    if (mb_rt(0, stored->profile, stored->start_depth, takeoff, time, MBP_ANGLES_SNELL, stored->soundspeed, 0.0, 0, NULL,
              NULL, NULL, NULL, &x, &z, &ray_time, &ray_status, &error) != MB_SUCCESS)
      return false;
    z -= stored->start_depth;
    if (fabs(x - distance) + fabs(z - down) < 1.0e-7 * range) {
      *angle = takeoff;
      *ttime = 2.0 * time;
      return true;
    }
    takeoff += direction - RTD * atan2(x, z);
    time *= range / sqrt(x * x + z * z);
  }
  return false;
}

/*--------------------------------------------------------------------*/
/* Get the start of the rays relative to the vessel reference point at the ping time. Its height is
    logged, but with a depth sensor the logged depth of the transducer is not the one used for the
    soundings, see mbsys_kmbes_sonar_depth(). */
static void mbsys_kmbes_stored_lever(int verbose, void *store_ptr, struct mbsys_kmbes_stored_swath *stored) {
  mbsys_kmbes_sonar_lever(verbose, stored->platform, stored->platform->source_bathymetry, stored->orientation.roll,
                          stored->orientation.pitch, &stored->lever_acrosstrack, &stored->lever_alongtrack);
  if (mbsys_kmbes_depth_sensor_active(store_ptr))
    mbsys_kmbes_transmitter_height(store_ptr, false, stored->orientation.roll, stored->orientation.pitch,
                                   &stored->lever_down);
}

/*--------------------------------------------------------------------*/
/* Change one angle of an orientation (its roll or its pitch, degrees) such that a beam has the given
    sine of its angle to the plane across the long axis of an array. The axis is given in the array
    itself. There are two solutions: take the one closest to the given angle. */
static void mbsys_kmbes_fit_angle(int verbose, mb_3D_vector axis, mb_3D_orientation align, mb_3D_vector beam,
                                  double sine, mb_3D_orientation *orientation, double *angle) {
  int error = MB_ERROR_NO_ERROR;
  mb_beaudoin_unrotate(verbose, axis, align, &axis, &error);

  /* the sine is constant + a cos(angle) + b sin(angle): get these from the angles 0, 90 and 180 */
  const double given = *angle;
  double sines[3];
  for (int i = 0; i < 3; i++) {
    mb_3D_vector turned;
    *angle = 90.0 * i;
    mb_beaudoin_unrotate(verbose, axis, *orientation, &turned, &error);
    sines[i] = mbsys_kmbes_dot(turned, beam);
  }
  *angle = given;
  const double constant = 0.5 * (sines[0] + sines[2]);
  const double a = sines[0] - constant;
  const double b = sines[1] - constant;
  const double amplitude = sqrt(a * a + b * b);
  if (amplitude > 0.0) {
    const double middle = RTD * atan2(b, a);
    const double half = RTD * acos(MAX(-1.0, MIN(1.0, (sine - constant) / amplitude)));
    const double change = remainder(middle + half - given, 360.0);
    const double other_change = remainder(middle - half - given, 360.0);
    *angle += fabs(change) < fabs(other_change) ? change : other_change;
  }
}

/*--------------------------------------------------------------------*/
/* Get by how much (degrees) the pitch at transmission and the roll at reception of a stored sounding
    differ from those of the given orientations of the platform of the installation text, and the
    two way travel time (s) of the ray from the sonar to the sounding. This time replaces the
    recorded one, because the way of the vessel between transmission and reception is already
    part of the stored sounding. Return false if there is no such ray, or with damaged angles. */
static bool mbsys_kmbes_stored_attitude(int verbose, const struct mbsys_kmbes_stored_swath *stored,
                                        const struct mbsys_kmbes_mrz *mrz, const struct mbsys_kmbes_mrz_sounding *sounding,
                                        mb_3D_orientation tx_orientation, mb_3D_orientation rx_orientation,
                                        double *pitch_change, double *roll_change, double *ttime) {
  double angle;
  const struct mbsys_kmbes_mrz_tx_sector_info *sector = mbsys_kmbes_tx_sector(mrz, sounding);
  if (sector == NULL || !mbsys_kmbes_stored_ray(stored, sounding, &angle, ttime))
    return false;
  const double azimuth = stored->orientation.heading
                         + RTD * atan2(sounding->y_reRefPoint_m - stored->lever_acrosstrack,
                                       sounding->x_reRefPoint_m - stored->lever_alongtrack);
  mb_3D_vector beam;
  beam.x = sin(DTR * angle) * cos(DTR * azimuth);
  beam.y = sin(DTR * angle) * sin(DTR * azimuth);
  beam.z = cos(DTR * angle);

  /* the same angles and signs as for mb_beaudoin(), see mbsys_kmbes_preprocess() */
  const mb_3D_vector tx_axis = {1.0, 0.0, 0.0};
  const mb_3D_vector rx_axis = {0.0, 1.0, 0.0};
  const double tx_steer = stored->tx_sign * sector->tiltAngleReTx_deg;
  const double rx_steer = stored->rx_sign * (sounding->beamAngleReRx_deg - sounding->beamAngleCorrection_deg);
  const double pitch = tx_orientation.pitch;
  const double roll = rx_orientation.roll;
  mbsys_kmbes_fit_angle(verbose, tx_axis, stored->tx_align, beam, sin(DTR * tx_steer), &tx_orientation,
                        &tx_orientation.pitch);
  mbsys_kmbes_fit_angle(verbose, rx_axis, stored->rx_align, beam, -sin(DTR * rx_steer), &rx_orientation,
                        &rx_orientation.roll);
  *pitch_change = tx_orientation.pitch - pitch;
  *roll_change = rx_orientation.roll - roll;
  return isfinite(*pitch_change) && isfinite(*roll_change);
}

/*--------------------------------------------------------------------*/
/* Get by how much (degrees) the roll and pitch of the vessel at the ping time differ from those in the
    given values of the swath, and correct these. The soundings have the pitch when their sectors
    fired and the roll when their echoes arrived: take the first of each. In deep water this roll is
    not that of the ping time, which is not known, but for the beams of the ping only their own roll
    counts. The start of the rays depends on roll and pitch: repeat until they stay the same. */
static void mbsys_kmbes_stored_ping(int verbose, void *store_ptr, const struct mbsys_kmbes_mrz *mrz,
                                    struct mbsys_kmbes_stored_swath *stored, double *roll_change, double *pitch_change) {
  const double roll_given = stored->orientation.roll;
  const double pitch_given = stored->orientation.pitch;
  for (int pass = 0; pass < 10; pass++) {
    double first_pulse = HUGE_VAL;
    double first_echo = HUGE_VAL;
    double roll_step = 0.0;
    double pitch_step = 0.0;
    for (int i = 0; i < mrz->rxInfo.numSoundingsMaxMain + mrz->rxInfo.numExtraDetections; i++) {
      const struct mbsys_kmbes_mrz_sounding *sounding = &mrz->sounding[i];
      const struct mbsys_kmbes_mrz_tx_sector_info *sector = mbsys_kmbes_tx_sector(mrz, sounding);
      if (sector == NULL)
        continue;
      const double pulse = sector->sectorTransmitDelay_sec;
      const double echo = pulse + sounding->twoWayTravelTime_sec;
      double pitch;
      double roll;
      double ttime;
      if ((pulse < first_pulse || echo < first_echo)
          && mbsys_kmbes_stored_attitude(verbose, stored, mrz, sounding, stored->orientation, stored->orientation, &pitch,
                                         &roll, &ttime)) {
        if (pulse < first_pulse) {
          first_pulse = pulse;
          pitch_step = pitch;
        }
        if (echo < first_echo) {
          first_echo = echo;
          roll_step = roll;
        }
      }
    }
    stored->orientation.roll += roll_step;
    stored->orientation.pitch += pitch_step;
    mbsys_kmbes_stored_lever(verbose, store_ptr, stored);
    if (fabs(roll_step) + fabs(pitch_step) < 0.001)
      break;
  }
  *roll_change = stored->orientation.roll - roll_given;
  *pitch_change = stored->orientation.pitch - pitch_given;
}

/*--------------------------------------------------------------------*/
/* Get what is needed of a swath, given its ping info as logged and the sensor values at the ping
    time. Return false if this is not possible: without installation text or sound speed profile.
    In both cases mbsys_kmbes_stored_close() has to be called at the end. */
static bool mbsys_kmbes_stored_open(int verbose, void *mbio_ptr, void *store_ptr, const struct mbsys_kmbes_mrz *mrz,
                                    const struct mbsys_kmbes_mrz_ping_info *logged,
                                    const struct mb_platform_struct *platform, bool heading_from_array,
                                    const mb_3D_orientation *ping_sensors, struct mbsys_kmbes_stored_swath *stored) {
  int kind = MB_DATA_DATA;
  int error = MB_ERROR_NO_ERROR;
  memset(stored, 0, sizeof(struct mbsys_kmbes_stored_swath));
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;
  stored->soundspeed = mbsys_kmbes_sonar_soundspeed(store, logged);
  stored->profile = mbsys_kmbes_stored_profile(verbose, &store->svp);
  mbsys_kmbes_extract_platform(verbose, mbio_ptr, store_ptr, &kind, (void **)&stored->platform, &error);
  struct mb_platform_struct *installed = stored->platform;
  if (stored->profile == NULL || installed == NULL || installed->source_bathymetry < 0)
    return false;
  const struct mb_sensor_struct *sonar = &installed->sensors[installed->source_bathymetry];
  stored->tx_align = mbsys_kmbes_array_align(sonar, 0, &stored->tx_sign);
  stored->rx_align = mbsys_kmbes_array_align(sonar, sonar->num_offsets > 1 ? 1 : 0, &stored->rx_sign);

  /* the attitude and heading arrays can be those of sensors that the sonar did not use */
  if (platform != NULL) {
    const int rollpitch = platform->source_rollpitch;
    const int heading = platform->source_heading;
    if (rollpitch >= 0 && rollpitch < installed->num_sensors
        && installed->sensors[rollpitch].type == platform->sensors[rollpitch].type)
      installed->source_rollpitch = rollpitch;
    if (heading >= 0 && heading < installed->num_sensors
        && installed->sensors[heading].type == platform->sensors[heading].type)
      installed->source_heading = heading;
  }

  stored->sensors = *ping_sensors;
  mbsys_kmbes_platform_orientation(verbose, installed, heading_from_array, ping_sensors->heading, ping_sensors->roll,
                                   ping_sensors->pitch, &stored->orientation.heading, &stored->orientation.roll,
                                   &stored->orientation.pitch);
  stored->lever_down = logged->txTransducerDepth_m + logged->z_waterLevelReRefPoint_m;
  mbsys_kmbes_stored_lever(verbose, store_ptr, stored);
  stored->start_depth = MAX(0.0, stored->lever_down - logged->z_waterLevelReRefPoint_m);

  /* The sonars of all underwater vehicles seen so far start their rays at the top of the sound speed
      profile and not at the depth of the vehicle: take what fits the recorded travel times, each
      with the roll and pitch that belong to it. */
  if (mbsys_kmbes_depth_sensor_active(store_ptr)) {
    struct mbsys_kmbes_stored_swath from_depth = *stored;
    struct mbsys_kmbes_stored_swath from_top = *stored;
    from_top.start_depth = 0.0;
    double roll_change;
    double pitch_change;
    mbsys_kmbes_stored_ping(verbose, store_ptr, mrz, &from_depth, &roll_change, &pitch_change);
    mbsys_kmbes_stored_ping(verbose, store_ptr, mrz, &from_top, &roll_change, &pitch_change);
    double misfit = 0.0;
    for (int i = 0; i < mrz->rxInfo.numSoundingsMaxMain + mrz->rxInfo.numExtraDetections; i += 10) {
      const double recorded = mrz->sounding[i].twoWayTravelTime_sec;
      double angle;
      double ttime_depth;
      double ttime_top;
      if (isfinite(recorded) && mbsys_kmbes_stored_ray(&from_depth, &mrz->sounding[i], &angle, &ttime_depth)
          && mbsys_kmbes_stored_ray(&from_top, &mrz->sounding[i], &angle, &ttime_top))
        misfit += fabs(ttime_depth - recorded) - fabs(ttime_top - recorded);
    }
    if (misfit > 0.0)
      stored->start_depth = 0.0;
  }
  return true;
}

static void mbsys_kmbes_stored_close(int verbose, struct mbsys_kmbes_stored_swath *stored) {
  int error = MB_ERROR_NO_ERROR;
  if (stored->profile != NULL)
    mb_rt_deall(verbose, &stored->profile, &error);
  if (stored->platform != NULL)
    mb_platform_deall(verbose, (void **)&stored->platform, &error);
}

/*--------------------------------------------------------------------*/
/* The logged heading and position of a ping are those of the vessel. The sonar calculated them from
    the values of its sensors with the offsets in the installation text: if the platform model has
    other offsets, change them like these offsets change the values of the heading and navigation
    arrays. The orientation is that of the vessel at the ping time. Data written by mbpreprocess
    already have these changes (done): get back the heading that the sonar used for the soundings. */
static void mbsys_kmbes_stored_navigation(int verbose, const struct mb_preprocess_struct *pars,
                                          struct mb_platform_struct *platform, struct mbsys_kmbes_stored_swath *stored,
                                          bool heading_from_array, bool done, mb_3D_orientation *orientation,
                                          double *longitude, double *latitude) {
  if (platform == NULL)
    return;
  if (!heading_from_array) {
    const mb_3D_orientation *sensors = &stored->sensors;
    mb_3D_orientation given;
    mb_3D_orientation installed;
    mbsys_kmbes_platform_orientation(verbose, platform, true, sensors->heading, sensors->roll, sensors->pitch,
                                     &given.heading, &given.roll, &given.pitch);
    mbsys_kmbes_platform_orientation(verbose, stored->platform, true, sensors->heading, sensors->roll, sensors->pitch,
                                     &installed.heading, &installed.roll, &installed.pitch);
    const double change = remainder(given.heading - installed.heading, 360.0);
    if (done) {
      stored->sensors.heading -= change;
      stored->orientation.heading -= change;
    }
    else
      orientation->heading += change;
    if (orientation->heading < 0.0)
      orientation->heading += 360.0;
    else if (orientation->heading >= 360.0)
      orientation->heading -= 360.0;
  }
  if (!done && platform->source_position == stored->platform->source_position) {
    double given_lon = *longitude;
    double given_lat = *latitude;
    double installed_lon = *longitude;
    double installed_lat = *latitude;
    double depth = 0.0;
    mbsys_kmbes_position_to_origin(verbose, pars, platform, orientation, &given_lon, &given_lat, &depth);
    mbsys_kmbes_position_to_origin(verbose, pars, stored->platform, &stored->orientation, &installed_lon, &installed_lat,
                                   &depth);
    *longitude += given_lon - installed_lon;
    *latitude += given_lat - installed_lat;
  }
}

/*--------------------------------------------------------------------*/
int mbsys_kmbes_preprocess(int verbose, void *mbio_ptr, void *store_ptr,
                             void *platform_ptr, void *preprocess_pars_ptr,
                             int *error) {

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:                    %d\n", verbose);
    fprintf(stderr, "dbg2       mbio_ptr:                   %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:                  %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       platform_ptr:               %p\n", (void *)platform_ptr);
    fprintf(stderr, "dbg2       preprocess_pars_ptr:        %p\n", (void *)preprocess_pars_ptr);
  }

  *error = MB_ERROR_NO_ERROR;

  /* check for non-null data */
  assert(mbio_ptr != NULL);
  assert(preprocess_pars_ptr != NULL);

  /* get mbio descriptor */
  struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get preprocessing parameters */
  struct mb_preprocess_struct *pars = (struct mb_preprocess_struct *)preprocess_pars_ptr;

  /* This function calculates MB-System extensions to the original data including
  		beam angles and travel times set for raytracing and pseudosidescan. The bathymetry
  		(seafloor depths, acrosstrack and alongtrack distances) are not recalculated.
  		Function mbr_rt_kemkmall() calls this function automatically on the first read of
      any not-yet-preprocessed ping (e.g. including XMT and XMS datagrams), passing 
      &mb_io_ptr->preprocess_pars - a struct it fills in from its own per-file-handle 
      nav/attitude buffer, which only holds whatever asynchronous data this same read 
      pass has encountered so far in the current file. That is necessarily incomplete for 
      the first several pings of a file (and, when a program such as mbpreprocess reads 
      the same raw file more than once - once per its own pass, once per file in a 
      multi-file datalist - transiently incomplete every time), even though a later, 
      explicitly-driven call (e.g. from mbpreprocess's own second pass, using its own 
      file-spanning tables) may have complete data and will overwrite this preliminary 
      result before anything is written out. Silently missing attitude here is expected 
      and, for that automatic call, non-final, so the "no attitude data" warning below is 
      limited to calls using a caller-supplied preprocess_pars struct, where a lack of 
      data is not superseded by any later call and so is worth reporting. */
  const bool pars_is_mbio_internal = (pars == &mb_io_ptr->preprocess_pars);

  /* data structure pointers */
  struct mb_platform_struct *platform = (struct mb_platform_struct *)platform_ptr;
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;
  // struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[0];
  // struct mbsys_kmbes_xmt *xmt = (struct mbsys_kmbes_xmt *)&store->xmt[0];
  struct mbsys_kmbes_spo *spo = (struct mbsys_kmbes_spo *)&store->spo;
  struct mbsys_kmbes_skm *skm = (struct mbsys_kmbes_skm *)&store->skm;
  struct mbsys_kmbes_cpo *cpo = (struct mbsys_kmbes_cpo *)&store->cpo;
  // struct mbsys_kmbes_xmc *xmc = (struct mbsys_kmbes_xmc *)&store->xmc;
  struct mbsys_kmbes_xms *xms = (struct mbsys_kmbes_xms *)&store->xms;

  /* kluge parameters */
  // int kluge_beampatternsnell = false;
  // double kluge_beampatternsnellfactor = 1.0;
  bool kluge_soundspeedsnell = false;
  double kluge_soundspeedsnellfactor = 1.0;
  int kluge_auvsentrysensordepth = false;

  /* get saved values */
  // double *pixel_size = (double *)&mb_io_ptr->saved1;
  // double *swath_width = (double *)&mb_io_ptr->saved2;
  int *kluge_auvsentrysensordepth_set = (int *)&mb_io_ptr->save10;
  if (*kluge_auvsentrysensordepth_set) {
    kluge_auvsentrysensordepth = true; // this allows mbtrnpp to enable Sentry sensordepth kluge
  }

  /* get kluges */
  for (int i = 0; i < pars->n_kluge; i++) {
    if (pars->kluge_id[i] == MB_PR_KLUGE_BEAMTWEAK) {
      // kluge_beampatternsnell = true;
      // kluge_beampatternsnellfactor = *((double *)&pars->kluge_pars[i * MB_PR_KLUGE_PAR_SIZE]);
    }
    else if (pars->kluge_id[i] == MB_PR_KLUGE_SOUNDSPEEDTWEAK) {
      kluge_soundspeedsnell = true;
      kluge_soundspeedsnellfactor = *((double *)&pars->kluge_pars[i * MB_PR_KLUGE_PAR_SIZE]);
    }
    if (pars->kluge_id[i] == MB_PR_KLUGE_AUVSENTRYSENSORDEPTH) {
      kluge_auvsentrysensordepth = true;
    }
  }

  if (verbose >= 2) {
    fprintf(stderr, "dbg2       target_sensor:                 %d\n", pars->target_sensor);
    fprintf(stderr, "dbg2       timestamp_changed:             %d\n", pars->timestamp_changed);
    fprintf(stderr, "dbg2       time_d:                        %f\n", pars->time_d);
    fprintf(stderr, "dbg2       n_nav:                         %d\n", pars->n_nav);
    fprintf(stderr, "dbg2       nav_time_d:                    %p\n", pars->nav_time_d);
    fprintf(stderr, "dbg2       nav_lon:                       %p\n", pars->nav_lon);
    fprintf(stderr, "dbg2       nav_lat:                       %p\n", pars->nav_lat);
    fprintf(stderr, "dbg2       nav_speed:                     %p\n", pars->nav_speed);
    fprintf(stderr, "dbg2       n_sensordepth:                 %d\n", pars->n_sensordepth);
    fprintf(stderr, "dbg2       sensordepth_time_d:            %p\n", pars->sensordepth_time_d);
    fprintf(stderr, "dbg2       sensordepth_sensordepth:       %p\n", pars->sensordepth_sensordepth);
    fprintf(stderr, "dbg2       n_heading:                     %d\n", pars->n_heading);
    fprintf(stderr, "dbg2       heading_time_d:                %p\n", pars->heading_time_d);
    fprintf(stderr, "dbg2       heading_heading:               %p\n", pars->heading_heading);
    fprintf(stderr, "dbg2       n_altitude:                    %d\n", pars->n_altitude);
    fprintf(stderr, "dbg2       altitude_time_d:               %p\n", pars->altitude_time_d);
    fprintf(stderr, "dbg2       altitude_altitude:             %p\n", pars->altitude_altitude);
    fprintf(stderr, "dbg2       n_attitude:                    %d\n", pars->n_attitude);
    fprintf(stderr, "dbg2       attitude_time_d:               %p\n", pars->attitude_time_d);
    fprintf(stderr, "dbg2       attitude_roll:                 %p\n", pars->attitude_roll);
    fprintf(stderr, "dbg2       attitude_pitch:                %p\n", pars->attitude_pitch);
    fprintf(stderr, "dbg2       attitude_heave:                %p\n", pars->attitude_heave);
    fprintf(stderr, "dbg2       no_change_survey:              %d\n", pars->no_change_survey);
    fprintf(stderr, "dbg2       multibeam_sidescan_source:     %d\n", pars->multibeam_sidescan_source);
    fprintf(stderr, "dbg2       modify_soundspeed:             %d\n", pars->modify_soundspeed);
    fprintf(stderr, "dbg2       recalculate_bathymetry:        %d\n", pars->recalculate_bathymetry);
    fprintf(stderr, "dbg2       sounding_amplitude_filter:     %d\n", pars->sounding_amplitude_filter);
    fprintf(stderr, "dbg2       sounding_amplitude_threshold:  %f\n", pars->sounding_amplitude_threshold);
    fprintf(stderr, "dbg2       ignore_water_column:           %d\n", pars->ignore_water_column);
    fprintf(stderr, "dbg2       nav_gap_max:                   %f\n", pars->nav_gap_max);
    fprintf(stderr, "dbg2       heading_gap_max:               %f\n", pars->heading_gap_max);
    fprintf(stderr, "dbg2       sensordepth_gap_max:           %f\n", pars->sensordepth_gap_max);
    fprintf(stderr, "dbg2       attitude_gap_max:              %f\n", pars->attitude_gap_max);
    fprintf(stderr, "dbg2       move_soundings:                %d\n", pars->move_soundings);
    fprintf(stderr, "dbg2       heave_gap_max:                 %f\n", pars->heave_gap_max);
    fprintf(stderr, "dbg2       heave_missing:                 %d\n", pars->heave_missing);
    for (int i = 0; i < pars->n_kluge; i++) {
      fprintf(stderr, "dbg2       kluge_id[%d]:                    %d\n", i, pars->kluge_id[i]);
      if (pars->kluge_id[i] == MB_PR_KLUGE_AUVSENTRYSENSORDEPTH) {
        fprintf(stderr, "dbg2       kluge_auvsentrysensordepth:        %d\n", kluge_auvsentrysensordepth);
      }
    }
  }
  if (verbose >= 5) {
    int time_i[7];
    fprintf(stderr, "dbg5       n_nav:                         %d\n", pars->n_nav);
    for (int i = 0; i < pars->n_nav; i++) {
      mb_get_date(0, pars->nav_time_d[i], time_i);
      fprintf(stderr, "dbg5         %d %4.4d/%2.2d/%2.2d-%2.2d:%2.2d:%2.2d.%6.6d %15.6f %14.10f %14.10f %6.3f\n",
    				i, time_i[0], time_i[1], time_i[2], time_i[3], time_i[4], time_i[5], time_i[6],
    				pars->nav_time_d[i], pars->nav_lon[i], pars->nav_lat[i], pars->nav_speed != NULL ? pars->nav_speed[i] : 0.0);
    }
    fprintf(stderr, "dbg2       n_sensordepth:                 %d\n", pars->n_sensordepth);
    for (int i = 0; i < pars->n_sensordepth; i++) {
      mb_get_date(0, pars->sensordepth_time_d[i], time_i);
      fprintf(stderr, "dbg5         %d %4.4d/%2.2d/%2.2d-%2.2d:%2.2d:%2.2d.%6.6d %15.6f %8.3f\n", 
    				i, time_i[0], time_i[1], time_i[2], time_i[3], time_i[4], time_i[5], time_i[6],
    				pars->sensordepth_time_d[i], pars->sensordepth_sensordepth[i]);
    }
    fprintf(stderr, "dbg2       n_heading:                     %d\n", pars->n_heading);
    for (int i = 0; i < pars->n_heading; i++) {
      mb_get_date(0, pars->heading_time_d[i], time_i);
      fprintf(stderr, "dbg5         %d %4.4d/%2.2d/%2.2d-%2.2d:%2.2d:%2.2d.%6.6d %15.6f %6.3f\n", 
    				i, time_i[0], time_i[1], time_i[2], time_i[3], time_i[4], time_i[5], time_i[6],
    				pars->heading_time_d[i], pars->heading_heading[i]);
    }
    fprintf(stderr, "dbg2       n_altitude:                    %d\n", pars->n_altitude);
    for (int i = 0; i < pars->n_altitude; i++) {
      mb_get_date(0, pars->altitude_time_d[i], time_i);
      fprintf(stderr, "dbg5         %d %4.4d/%2.2d/%2.2d-%2.2d:%2.2d:%2.2d.%6.6d %15.6f %6.3f\n", 
    				i, time_i[0], time_i[1], time_i[2], time_i[3], time_i[4], time_i[5], time_i[6],
    				pars->altitude_time_d[i], pars->altitude_altitude[i]);
    }
    fprintf(stderr, "dbg2       n_attitude:                    %d\n", pars->n_attitude);
    for (int i = 0; i < pars->n_attitude; i++) {
      mb_get_date(0, pars->attitude_time_d[i], time_i);
      fprintf(stderr, "dbg5         %d %4.4d/%2.2d/%2.2d-%2.2d:%2.2d:%2.2d.%6.6d %15.6f %6.3f %6.3f %6.3f\n", 
    				i, time_i[0], time_i[1], time_i[2], time_i[3], time_i[4], time_i[5], time_i[6],
    				pars->attitude_time_d[i], pars->attitude_roll[i], pars->attitude_pitch[i], pars->attitude_heave[i]);
    }
  }

  pars->attitude_unknown = false;

  int status = MB_SUCCESS;

  int time_i[7];
  double time_d;
  double navlon;
  double navlat;
  double sensordepth;
  double heading;
  // double altitude;
  double speed;
  double roll;
  double pitch;
  double heave;
  double soundspeed;
  double soundspeednew;

  /* if requested ignore water column data (will not be included in any output file) */
  if (store_ptr != NULL && pars->ignore_water_column)
    store->n_mwc_read = 0;

  /* if called with store_ptr == NULL then called after mb_read_init() but before
      any data are read - for some formats this allows kluge options to set special
      reading conditions/behaviors */
  if (store_ptr == NULL) {

  }

  /* deal with a survey record */
  else if (store->kind == MB_DATA_DATA) {

    /*--------------------------------------------------------------*/
    /* change timestamp if indicated */
    /*--------------------------------------------------------------*/
    /* the swaths of a ping have different times, which all change by the same amount */
    const double time_change = pars->timestamp_changed ? pars->time_d - store->time_d : 0.0;
    if (pars->timestamp_changed) {
      /* set time */
      double time_d_old = store->time_d;
      int time_i_old[7];
      mb_get_date(verbose, time_d_old, time_i_old);
      mb_get_date(verbose, pars->time_d, time_i);
      for (int i = 0; i < 7; i++)
        store->time_i[i] = time_i[i];
      store->time_d = pars->time_d;
      fprintf(stderr,
              "Timestamp changed in function %s: "
              "from %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d "
              "to %4.4d/%2.2d/%2.2d %2.2d:%2.2d:%2.2d.%6.6d "
              "| ping_number:%d\n",
              __func__,
              time_i_old[0], time_i_old[1], time_i_old[2], time_i_old[3], time_i_old[4], time_i_old[5], time_i_old[6],
              time_i[0], time_i[1], time_i[2], time_i[3], time_i[4], time_i[5], time_i[6],
              store->mrz[0].cmnPart.pingCnt);
      if (store->n_mwc_read > 0)
        mbsys_kmbes_change_wc_time(store, time_change);
    }

    /*--------------------------------------------------------------*/
    /* interpolate ancillary values  */
    /*--------------------------------------------------------------*/

    /* loop over all sub-pings */
    // int numSoundings = 0;
    // int interp_status = MB_SUCCESS;
    int interp_error = MB_ERROR_NO_ERROR;
    int jnav = 0;
    int jsensordepth = 0;
    int jattitude = 0;
    int jsoundspeed = 0;
    double sensordepth_change = 0.0;

    for(int imrz = 0; imrz < store->n_mrz_read; imrz++) {
      struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[imrz];
      struct mbsys_kmbes_xmt *xmt = (struct mbsys_kmbes_xmt *)&store->xmt[imrz];

      // get time
      time_d = ((double)mrz->header.time_sec) + MBSYS_KMBES_NANO * mrz->header.time_nanosec;
      if (pars->timestamp_changed) {
        time_d += time_change;
        mrz->header.time_sec = (unsigned int)floor(time_d);
        mrz->header.time_nanosec = (unsigned int)((time_d - (double)mrz->header.time_sec) * 1.0e9);
        /* the #XMS datagram of a ping has the time of its first swath: the reader puts the
            datagrams of a file in order by their times */
        if (imrz == 0) {
          store->xms.header.time_sec = mrz->header.time_sec;
          store->xms.header.time_nanosec = mrz->header.time_nanosec;
        }
      }

      /* the values below change in the following */
      const struct mbsys_kmbes_mrz_ping_info logged = mrz->pingInfo;

      // construct xmt basics
      xmt->header = mrz->header;
      memcpy(xmt->header.dgmType, "#XMT", 4);
      xmt->partition = mrz->partition;
      xmt->cmnPart = mrz->cmnPart;
      xmt->xmtPingInfo.numBytesInfoData = MBSYS_KMBES_XMT_PINGINFO_DATALENGTH;
      xmt->xmtPingInfo.numBytesPerSounding = MBSYS_KMBES_XMT_SOUNDING_DATALENGTH;
      xmt->xmtPingInfo.numSoundings = mrz->rxInfo.numSoundingsMaxMain + mrz->rxInfo.numExtraDetections;
      xmt->header.numBytesDgm = MBSYS_KMBES_HEADER_SIZE
                                + MBSYS_KMBES_PARITION_SIZE
                                + MBSYS_KMBES_XMT_PINGINFO_DATALENGTH
                                + xmt->xmtPingInfo.numSoundings
                                  * MBSYS_KMBES_XMT_SOUNDING_DATALENGTH
                                  + MBSYS_KMBES_END_SIZE;

      xmt->xmtPingInfo.longitude = mrz->pingInfo.longitude_deg;
      xmt->xmtPingInfo.latitude = mrz->pingInfo.latitude_deg;
      xmt->xmtPingInfo.heading = mrz->pingInfo.headingVessel_deg;

      /* Establish baseline navigation and heading for this ping from the ping's own
          logged values, so that navlon/navlat/heading are always defined even before
          any external navigation/heading data has been received (e.g. for the first
          ping(s) of a file whose timestamps can precede the first asynchronous
          navigation/heading datagram). These baselines are overridden below by the
          file-wide interpolated values whenever those are available. */
      navlon = mrz->pingInfo.longitude_deg;
      navlat = mrz->pingInfo.latitude_deg;
      heading = mrz->pingInfo.headingVessel_deg;

      xmt->xmtPingInfo.lever_acrosstrack = 0.0;
      xmt->xmtPingInfo.lever_alongtrack = 0.0;
      xmt->xmtPingInfo.speed = mbsys_kmbes_logged_speed(spo->sensorData.speedOverGround_mPerSec);
      if (xmt->xmtPingInfo.speed == 0.0)
        xmt->xmtPingInfo.speed = mbsys_kmbes_logged_speed(cpo->sensorData.speedOverGround_mPerSec);

      xmt->xmtPingInfo.sensordepth = mrz->pingInfo.txTransducerDepth_m;

      /* Establish a baseline roll/pitch/heave for this ping from the ping's own embedded
          attitude sample, so that these are always defined even before any external
          navigation/attitude data has been received (e.g. for the first ping(s) of a file
          whose timestamps can precede the first asynchronous navigation/attitude datagram).
          This baseline is overridden below by the file-wide interpolated attitude whenever
          that is available. */
      if (skm->infoPart.numSamplesArray > 0) {
        roll = skm->sample[skm->infoPart.numSamplesArray-1].KMdefault.roll_deg;
        pitch = skm->sample[skm->infoPart.numSamplesArray-1].KMdefault.pitch_deg;
        heave = kluge_auvsentrysensordepth ? 0.0 : skm->sample[skm->infoPart.numSamplesArray-1].KMdefault.heave_m;
      }
      else {
        roll = 0.0;
        pitch = 0.0;
        heave = 0.0;
      }
      xmt->xmtPingInfo.roll = roll;
      xmt->xmtPingInfo.pitch = pitch;
      xmt->xmtPingInfo.heave = heave;

      /* Interpolate heading. The heading logged in the MRZ is only replaced when
          a heading array is defined and its samples can be used at the ping time. */
      const bool heading_from_array =
          mbsys_kmbes_interp_heading(verbose, pars, time_d, pars->heading_gap_max, &heading);

      /* interpolate altitude */
      //if (pars->n_altitude > 0) {
      //  interp_status = mb_linear_interp(verbose, pars->altitude_time_d - 1, pars->altitude_altitude - 1, pars->n_altitude,
      //                                    time_d, &altitude, &jaltitude, &interp_error);
      //}

      /* interpolate attitude - the MRZ has no roll, pitch or heave, so these always
          come from the attitude arrays when they are defined */
      if (pars->n_attitude > 0) {
        /* interp_status = */ mb_linear_interp(verbose, pars->attitude_time_d - 1, pars->attitude_roll - 1, pars->n_attitude,
                                         time_d, &roll, &jattitude, &interp_error);
        /* interp_status = */ mb_linear_interp(verbose, pars->attitude_time_d - 1, pars->attitude_pitch - 1, pars->n_attitude,
                                         time_d, &pitch, &jattitude, &interp_error);
        /* interp_status = */ mb_linear_interp(verbose, pars->attitude_time_d - 1, pars->attitude_heave - 1, pars->n_attitude,
                                         time_d, &heave, &jattitude, &interp_error);
      }
      else if (skm->infoPart.numSamplesArray == 0 && !pars_is_mbio_internal && verbose >= 1) {
        fprintf(stderr, "Warning: mbsys_kmbes_preprocess: no attitude data (external or embedded "
                "in this ping) available for ping at time %.6f - roll/pitch/heave set to 0.0 unless the "
                "stored soundings and transducer depth give them.\n",
                time_d);
      }
      const bool attitude_usable = mbsys_kmbes_samples_usable(pars->attitude_time_d, pars->n_attitude, jattitude, time_d,
                                                              pars->attitude_gap_max);

      /* Heading, roll and pitch interpolated from sensor arrays are in the frame of
          the sensors that measured them. Keep those values for the per-sounding
          interpolation below, and convert the ping values to the platform frame
          when a platform model is defined. A heading taken from the MRZ is already
          the vessel heading and is not converted. */
      mb_3D_orientation ping_sensors;
      ping_sensors.roll = roll;
      ping_sensors.pitch = pitch;
      ping_sensors.heading = heading;
      mbsys_kmbes_platform_orientation(verbose, platform, heading_from_array, ping_sensors.heading, ping_sensors.roll,
                                       ping_sensors.pitch, &heading, &roll, &pitch);

      /* Where the attitude array does not cover the ping, the values of the nearest samples can be
          wrong by many degrees: get the differences from the soundings that the sonar stored. They
          are differences from the same sensor values in the platform model of the installation text,
          so that other offsets given by the user change this ping like all others. The heave that
          the sonar used is part of the logged depth. */
      struct mbsys_kmbes_stored_swath stored;
      bool stored_opened = false;
      bool stored_usable = false;
      if (!attitude_usable) {
        stored_usable = mbsys_kmbes_stored_open(verbose, mbio_ptr, store_ptr, mrz, &logged, platform, heading_from_array,
                                                &ping_sensors, &stored);
        stored_opened = true;
        if (stored_usable) {
          double roll_change;
          double pitch_change;
          mb_3D_orientation orientation;
          mbsys_kmbes_stored_ping(verbose, store_ptr, mrz, &stored, &roll_change, &pitch_change);
          roll += roll_change;
          pitch += pitch_change;
          orientation.roll = roll;
          orientation.pitch = pitch;
          orientation.heading = heading;
          mbsys_kmbes_stored_navigation(verbose, pars, platform, &stored, heading_from_array,
                                        store->xmb.mbsystem_extensions != 0, &orientation, &mrz->pingInfo.longitude_deg,
                                        &mrz->pingInfo.latitude_deg);
          xmt->xmtPingInfo.longitude = mrz->pingInfo.longitude_deg;
          xmt->xmtPingInfo.latitude = mrz->pingInfo.latitude_deg;
          heading = orientation.heading;
          if (!heading_from_array)
            ping_sensors.heading = heading;
        }
        else
          pars->attitude_unknown = true;
        double sonar_heave;
        if (pars->heave_gap_max >= 0.0 && mbsys_kmbes_sonar_heave(store_ptr, mrz, &sonar_heave))
          heave = sonar_heave;
      }
      mrz->pingInfo.headingVessel_deg = heading;
      xmt->xmtPingInfo.heading = heading;
      xmt->xmtPingInfo.roll = roll;
      xmt->xmtPingInfo.pitch = pitch;
      xmt->xmtPingInfo.heave = kluge_auvsentrysensordepth ? 0.0 : heave;

      /* interpolate nav */
      if (pars->n_nav > 0) {
        int interp_status = mb_linear_interp_longitude(verbose, pars->nav_time_d - 1,
                                                    pars->nav_lon - 1, pars->n_nav,
                                                    time_d, &navlon, &jnav, &interp_error);
        interp_status &= mb_linear_interp_latitude(verbose, pars->nav_time_d - 1,
                                                    pars->nav_lat - 1, pars->n_nav,
                                                    time_d, &navlat, &jnav, &interp_error);

        /* The MRZ navigation is the position of the vessel reference point, which is
            the origin of the platform model. The interpolated navigation is the position
            of the navigation sensor, so move it to the vessel reference point when a
            platform model is defined. The navigation arrays that mbr_rt_kemkmall()
            passes (pars_is_mbio_internal) are only used for the ping speed, and leave the
            logged MRZ navigation unchanged. So do arrays whose samples cannot be used at
            the ping time, unless the logged position is marked as unavailable. */
        if (!pars_is_mbio_internal
            && (mbsys_kmbes_samples_usable(pars->nav_time_d, pars->n_nav, jnav, time_d, pars->nav_gap_max)
                || logged.latitude_deg == MBSYS_KMBES_UNAVAILABLE_LATITUDE
                || logged.longitude_deg == MBSYS_KMBES_UNAVAILABLE_LONGITUDE)) {
          double origin_lon = navlon;
          double origin_lat = navlat;
          double origin_depth = 0.0;
          if (platform != NULL) {
            mb_3D_orientation orientation;
            orientation.roll = roll;
            orientation.pitch = pitch;
            orientation.heading = heading;
            mbsys_kmbes_position_to_origin(verbose, pars, platform, &orientation, &origin_lon, &origin_lat, &origin_depth);
          }
          mrz->pingInfo.longitude_deg = origin_lon;
          mrz->pingInfo.latitude_deg = origin_lat;
          xmt->xmtPingInfo.longitude = origin_lon;
          xmt->xmtPingInfo.latitude = origin_lat;
        }

        /* calculate speed from position */
        double mtodeglon, mtodeglat;
        double dx, dy, dt;
        mb_coor_scale(verbose, navlat, &mtodeglon, &mtodeglat);
        speed = 0.0;
        if (interp_status == MB_SUCCESS && jnav > 0 && pars->n_nav > 1) {
          int j1;
          int j2;
          if (jnav > 1) {
            j1 = jnav - 2;
            j2 = jnav - 1;
          }
          else /* if (jnav == 1) */ {
            j1 = jnav - 1;
            j2 = jnav;
          }

          /* the samples of a motion sensor can be only 0.01 s apart, which is too short for a speed:
              use positions at least 1 s apart */
          while (pars->nav_time_d[j2] - pars->nav_time_d[j1] < 1.0 && (j1 > 0 || j2 < pars->n_nav - 1)) {
            if (j1 > 0)
              j1--;
            if (j2 < pars->n_nav - 1)
              j2++;
          }
          dx = remainder(pars->nav_lon[j2] - pars->nav_lon[j1], 360.0) / mtodeglon;
          dy = (pars->nav_lat[j2] - pars->nav_lat[j1]) / mtodeglat;
          dt = (pars->nav_time_d[j2] - pars->nav_time_d[j1]);
          if (dt > 0.0) {
            speed = sqrt(dx * dx + dy * dy) / dt;
            /* the user's navigation replaces the logged speed also if the ship stands still there */
            if (speed > 0.0 || !pars_is_mbio_internal)
              xmt->xmtPingInfo.speed = speed;
          }
        }
      }
      if (pars->nav_speed != NULL && pars->n_nav > 0) {
        /* interp_status = */ mb_linear_interp(verbose, pars->nav_time_d - 1,
                                                  pars->nav_speed - 1, pars->n_nav,
                                                  time_d, &speed, &jnav, &interp_error);
        /* the speed of the navigation arrays is in km/hr, that of the #XMT datagram in m/s,
            it is 0.0 where no speed is logged: then the speed from the positions is used */
        const int after = jnav < pars->n_nav ? jnav : pars->n_nav - 1;
        if (pars->nav_speed[jnav - 1] > 0.0 && pars->nav_speed[after] > 0.0)
          xmt->xmtPingInfo.speed = speed / 3.6;
      }

      /* Interpolate sensordepth. The sensordepth array takes precedence over the
          Sentry kluge, which takes precedence over the transducer depth logged in
          the MRZ. A sensordepth taken from an array is the depth at the depth sensor,
          so move it to the transducer when a platform model is defined. */
      if (pars->n_sensordepth > 0) {
        /* interp_status = */ mb_linear_interp(verbose, pars->sensordepth_time_d - 1, pars->sensordepth_sensordepth - 1,
                                        pars->n_sensordepth, time_d, &sensordepth, &jsensordepth, &interp_error);
        /* the first pings of a file are often older than its first depth sample */
        double sonar_sensordepth;
        if (!mbsys_kmbes_samples_usable(pars->sensordepth_time_d, pars->n_sensordepth, jsensordepth, time_d,
                                        pars->sensordepth_gap_max)
            && mbsys_kmbes_depth_sensor_depth(store_ptr, mrz, roll, pitch, &sonar_sensordepth))
          sensordepth = sonar_sensordepth;
        if (platform != NULL) {
          double target_lon;
          double target_lat;
          double target_depth;
          int lever_error = MB_ERROR_NO_ERROR;
          if (mb_platform_position_platform(verbose, (void *)platform, pars->target_sensor, 0,
                                            mrz->pingInfo.longitude_deg, mrz->pingInfo.latitude_deg, sensordepth,
                                            heading, roll, pitch, &target_lon, &target_lat, &target_depth,
                                            &lever_error) == MB_SUCCESS) {
            sensordepth = target_depth;
          }
        }
        /* if the samples are too far apart for the change by the heave from one swath of a ping
            to the next, keep that which the sonar logged */
        if (imrz > 0 && heave != 0.0 && mbsys_kmbes_sensordepth_coarse(verbose, pars, time_d))
          sensordepth = mrz->pingInfo.txTransducerDepth_m + sensordepth_change;
        sensordepth_change = sensordepth - mrz->pingInfo.txTransducerDepth_m;

        /* the depth of a sounding is relative to the water level, which the MRZ gives like the
            sounding itself relative to the vessel reference point: it moves with the transducer.
            With a depth sensor the logged depth of the transducer is not that of the ping time,
            and not the one that the sonar used for the soundings */
        if (pars->move_soundings && !pars->no_change_survey) {
          /* the sonar used the motion at the logged time, or at the right time if the change of
              the time is too large for a latency: then it corrects the clock of the sonar */
          const double time_d_motion = fabs(time_change) > MBSYS_KMBES_TIME_LATENCY_MAX ? time_d : time_d - time_change;
          double sonar_depth;
          if (!attitude_usable && stored_usable)
            sonar_depth = stored.lever_down - mrz->pingInfo.z_waterLevelReRefPoint_m;
          else if (!mbsys_kmbes_sonar_depth(verbose, mbio_ptr, store_ptr, mrz, time_d_motion, roll, pitch, &sonar_depth))
            sonar_depth = mrz->pingInfo.txTransducerDepth_m;
          mrz->pingInfo.z_waterLevelReRefPoint_m -= sensordepth - sonar_depth;
        }
        mrz->pingInfo.txTransducerDepth_m = sensordepth;
        xmt->xmtPingInfo.sensordepth = sensordepth;
      }
      else if (kluge_auvsentrysensordepth) {
        sensordepth = -mrz->pingInfo.ellipsoidHeightReRefPoint_m;
        mrz->pingInfo.txTransducerDepth_m = sensordepth;
        xmt->xmtPingInfo.sensordepth = sensordepth;
      }
      else {
        /* the logged depth contains the heave, roll and pitch that the sonar used: replace them if
            the user has given or changed these values and there are samples of them for this
            swath. The soundings move with the transducer, see above. */
        double sonar_heave;
        if (pars->heave_gap_max != 0.0 && mbsys_kmbes_sonar_heave(store_ptr, mrz, &sonar_heave)) {
          const bool usable = pars->n_attitude > 0
                              && mbsys_kmbes_samples_usable(pars->attitude_time_d, pars->n_attitude, jattitude, time_d,
                                                            fabs(pars->heave_gap_max));
          double change = 0.0;
          double height;
          if ((usable && !pars->heave_missing) || pars->heave_gap_max < 0.0)
            change = heave - sonar_heave;
          else
            xmt->xmtPingInfo.heave = sonar_heave;
          if (usable && mbsys_kmbes_transmitter_height(store_ptr, true, roll, pitch, &height))
            change += height - (mrz->pingInfo.txTransducerDepth_m + mrz->pingInfo.z_waterLevelReRefPoint_m);
          mrz->pingInfo.txTransducerDepth_m += change;
          mrz->pingInfo.z_waterLevelReRefPoint_m -= change;
        }
        sensordepth = mrz->pingInfo.txTransducerDepth_m;
        xmt->xmtPingInfo.sensordepth = sensordepth;
      }

      /* interpolate soundspeed */
      double soundspeedsnellfactor = 1.0;
      soundspeed = mbsys_kmbes_sonar_soundspeed(store, &mrz->pingInfo);
      if (pars->modify_soundspeed) {
        /* interp_status = */ mb_linear_interp(verbose, pars->soundspeed_time_d - 1, pars->soundspeed_soundspeed - 1, pars->n_soundspeed,
                                       time_d, &soundspeednew, &jsoundspeed, &interp_error);
        soundspeedsnellfactor = soundspeednew / soundspeed;
        soundspeed = soundspeednew;
        mrz->pingInfo.soundSpeedAtTxDepth_mPerSec = soundspeednew;
      }

      /* Get the transducer array mounting angles. The orientation of the platform is
          known at this point, so these are the mounting offsets of the target sensor
          relative to the platform, with the TX array first and the RX array second. */
      mb_3D_orientation tx_align = {0.0, 0.0, 0.0};
      double tx_steer;
      mb_3D_orientation rx_align = {0.0, 0.0, 0.0};
      double rx_steer;
      int tx_sign = 1;
      int rx_sign = 1;
      int rx_array = 0;
      if (platform != NULL && pars->target_sensor >= 0 && pars->target_sensor < platform->num_sensors
          && platform->sensors[pars->target_sensor].num_offsets > 0) {
        const struct mb_sensor_struct *sensor_target = &platform->sensors[pars->target_sensor];
        tx_align = mbsys_kmbes_array_align(sensor_target, 0, &tx_sign);
        rx_array = (sensor_target->num_offsets > 1) ? 1 : 0;
        rx_align = mbsys_kmbes_array_align(sensor_target, rx_array, &rx_sign);

        /* The MRZ navigation and the soundings x/y_reRefPoint_m are relative to the vessel
            reference point (the platform origin), but the navigation reported by MB-System is
            that of the sonar, and so are bathymetry raytraced from the XMT travel times and
            angles. Save the horizontal displacement of the sonar reference point from the vessel
            reference point as the lever arm. */
        double lever_acrosstrack;
        double lever_alongtrack;
        mbsys_kmbes_sonar_lever(verbose, platform, pars->target_sensor, roll, pitch, &lever_acrosstrack,
                                &lever_alongtrack);
        xmt->xmtPingInfo.lever_acrosstrack = lever_acrosstrack;
        xmt->xmtPingInfo.lever_alongtrack = lever_alongtrack;

        /* The #XMT navigation is the position of the sonar reference point, which is what
            MB-System reports as the navigation: the vessel reference point position of the
            #MRZ datagram displaced by the lever arm */
        double dlon;
        double dlat;
        mb_platform_displacement_to_lonlat(mrz->pingInfo.latitude_deg, heading, xmt->xmtPingInfo.lever_acrosstrack,
                                           xmt->xmtPingInfo.lever_alongtrack, &dlon, &dlat);
        xmt->xmtPingInfo.longitude = mrz->pingInfo.longitude_deg + dlon;
        xmt->xmtPingInfo.latitude = mrz->pingInfo.latitude_deg + dlat;
      }

      /* if requested apply kluge scaling of sound speed - which means
          changing beam angles by Snell's law and changing the sound
          speed used to calculate Bathymetry */
      if (kluge_soundspeedsnell) {
        /*
         * sound speed
         */
        soundspeedsnellfactor *= kluge_soundspeedsnellfactor;
        soundspeed *= kluge_soundspeedsnellfactor;
        mrz->pingInfo.soundSpeedAtTxDepth_mPerSec = soundspeed;
      }

      /* State of the vessel at the ping time, and the position of the sonar reference point
          at the ping time relative to the vessel reference point (x north, y east, z down):
          alongtrack and vertical that of the TX array, acrosstrack that of the RX array */
      struct mbsys_kmbes_ping_state ping_state;
      ping_state.time_d = time_d;
      ping_state.orientation.roll = roll;
      ping_state.orientation.pitch = pitch;
      ping_state.orientation.heading = heading;
      ping_state.speed = xmt->xmtPingInfo.speed;
      ping_state.heave = heave;
      ping_state.position_usable =
          mbsys_kmbes_interp_origin(verbose, pars, platform, time_d, &ping_state.orientation, &ping_state.longitude,
                                    &ping_state.latitude, &ping_state.depth);
      const double headingx = sin(DTR * heading);
      const double headingy = cos(DTR * heading);
      mb_3D_vector sonar_position =
          mbsys_kmbes_array_position(verbose, pars, platform, 0, &ping_state, time_d, &ping_state.orientation);
      sonar_position.x =
          xmt->xmtPingInfo.lever_alongtrack * headingy - xmt->xmtPingInfo.lever_acrosstrack * headingx;
      sonar_position.y =
          xmt->xmtPingInfo.lever_alongtrack * headingx + xmt->xmtPingInfo.lever_acrosstrack * headingy;

      // loop over all soundings
      for (int i = 0; i < xmt->xmtPingInfo.numSoundings; i++) {
        /* variables for beam angle calculation */
        double reference_heading;
        double beamAzimuth;
        double beamDepression;
        // double theta, phi;
        // double mtodeglon, mtodeglat;
        // double headingx, headingy;

        /* The sonar has already applied twoWayTravelTimeCorrection_sec to
            twoWayTravelTime_sec (the KMALL format description calls it the
            "Applied two way travel time correction"), just as the applied
            beamAngleCorrection_deg is already contained in beamAngleReRx_deg,
            so the travel time is used as recorded: adding the correction
            again would count it twice. */
        double ttime = mrz->sounding[i].twoWayTravelTime_sec;

        /* Each sounding's transmit sector fires at its own time relative to the ping
            header time (sectorTransmitDelay_sec), and its bottom return arrives
            ttime later still. Both the transmit and receive orientations used
            below must be interpolated at these sounding-specific times, not at
            the ping header time time_d, so that multi-sector (including dual
            swath) pings get the correct attitude per sector/beam. */
        const struct mbsys_kmbes_mrz_tx_sector_info *sector = mbsys_kmbes_tx_sector(mrz, &mrz->sounding[i]);
        const double sector_transmit_delay = sector != NULL ? sector->sectorTransmitDelay_sec : 0.0;
        const double transmit_time_d = time_d + sector_transmit_delay;
        const double receive_time_delay = sector_transmit_delay + ttime;
        const double receive_time_d = time_d + receive_time_delay;

        /* Get the roll, pitch and heading at the time this sounding's sector actually
            transmitted and at the time its bottom return was received. The interpolated
            sensor values are converted to the platform frame when a platform model is
            defined; the mounting offsets of the transducer arrays are then applied by
            mb_beaudoin() as tx_align and rx_align. In a swath that keeps the heading
            logged in the MRZ, the heading array is used only at times when its samples
            can be used. */
        const double s_heading_gap_max = heading_from_array ? 0.0 : pars->heading_gap_max;
        mb_3D_orientation tx_orientation;
        mb_3D_orientation rx_orientation;
        const bool tx_usable = mbsys_kmbes_beam_orientation(verbose, pars, platform, &ping_sensors, s_heading_gap_max,
                                                            transmit_time_d, &tx_orientation);
        const bool rx_usable = mbsys_kmbes_beam_orientation(verbose, pars, platform, &ping_sensors, s_heading_gap_max,
                                                            receive_time_d, &rx_orientation);

        /* Where the attitude array does not cover the ping or the beam, get the differences of the
            pitch at transmission and of the roll at reception from its stored sounding, like above
            for the ping. A sound speed given by the user also changes these beams like all others. */
        bool from_stored = false;
        if (!attitude_usable || !tx_usable || !rx_usable) {
          if (!stored_opened) {
            stored_usable = mbsys_kmbes_stored_open(verbose, mbio_ptr, store_ptr, mrz, &logged, platform,
                                                    heading_from_array, &ping_sensors, &stored);
            stored_opened = true;
          }
          if (stored_usable) {
            mb_3D_orientation stored_tx;
            mb_3D_orientation stored_rx;
            double pitch_change;
            double roll_change;
            mbsys_kmbes_beam_orientation(verbose, pars, stored.platform, &stored.sensors, s_heading_gap_max, transmit_time_d,
                                         &stored_tx);
            mbsys_kmbes_beam_orientation(verbose, pars, stored.platform, &stored.sensors, s_heading_gap_max, receive_time_d,
                                         &stored_rx);
            from_stored = mbsys_kmbes_stored_attitude(verbose, &stored, mrz, &mrz->sounding[i], stored_tx, stored_rx,
                                                      &pitch_change, &roll_change, &ttime);
            if (from_stored) {
              tx_orientation.pitch += pitch_change;
              rx_orientation.roll += roll_change;
            }
          }
        }

        /* change the sound speed recorded for the current ping and
         * then use it to alter the beam angles and recalculate the Bathymetry */
        if (pars->modify_soundspeed || kluge_soundspeedsnell) {
          mrz->sounding[i].beamAngleReRx_deg =
                RTD * asin(MAX(-1.0, MIN(1.0, soundspeedsnellfactor
                         * sin(DTR * mrz->sounding[i].beamAngleReRx_deg))));
        }

        /* calculate beam angles for raytracing using Jon Beaudoin's code based on:
            Beaudoin, J., Hughes Clarke, J., and Bartlett, J. Application of
            Surface Sound Speed Measurements in Post-Processing for Multi-Sector
            Multibeam Echosounders : International Hydrographic Review, v.5, no.3,
            p.26-31.
            (http://www.omg.unb.ca/omg/papers/beaudoin_IHR_nov2004.pdf).
           note complexity if transducer arrays are reverse mounted, as determined
           by a mount heading angle of about 180 degrees rather than about 0 degrees.
           If a receive array or a transmit array are reverse mounted then:
            1) subtract 180 from the heading mount angle of the array
            2) flip the sign of the pitch and roll mount offsets of the array
            3) flip the sign of the beam steering angle from that array
                (reverse TX means flip sign of TX steer, reverse RX
                means flip sign of RX steer) */
        tx_steer = sector != NULL ? tx_sign * sector->tiltAngleReTx_deg : 0.0;
        rx_steer = rx_sign * (mrz->sounding[i].beamAngleReRx_deg - mrz->sounding[i].beamAngleCorrection_deg);
        /* The beam azimuth has to be relative to the heading at the ping time, because the soundings
            are placed with that heading. The vessel may have turned until a late sector fires. */
        reference_heading = heading;
//fprintf(stderr, "%s:%d:%s: beam %d: beamAngleReRx_deg:%f beamAngleCorrection_deg:%f roll:%f %f rx_steer:%f  tx_steer:%f tx att: %f %f %f\n",
//__FILE__, __LINE__, __func__, i, mrz->sounding[i].beamAngleReRx_deg, mrz->sounding[i].beamAngleCorrection_deg,
//roll, beamroll, rx_steer, tx_steer, roll, pitch, heading);

        status = mb_beaudoin(verbose, tx_align, tx_orientation, tx_steer, rx_align, rx_orientation, rx_steer,
                             reference_heading, &beamAzimuth, &beamDepression, error);
        double theta = 90.0 - beamDepression;
        double phi = 90.0 - beamAzimuth;
        if (phi < 0.0)
          phi += 360.0;

        /* The TX array has moved since the ping time when the sector of this sounding fires,
            and the RX array has moved on when the echo arrives. Get both positions relative to
            the sonar reference point at the ping time, and from these the offset of the sounding
            from the one that is raytraced from there with the travel time and angles. */
        mb_3D_vector tx_position = mbsys_kmbes_array_position(verbose, pars, platform, 0, &ping_state, transmit_time_d,
                                                              &tx_orientation);
        mb_3D_vector rx_position = mbsys_kmbes_array_position(verbose, pars, platform, rx_array, &ping_state,
                                                              receive_time_d, &rx_orientation);
        tx_position.x -= sonar_position.x;
        tx_position.y -= sonar_position.y;
        tx_position.z -= sonar_position.z;
        rx_position.x -= sonar_position.x;
        rx_position.y -= sonar_position.y;
        rx_position.z -= sonar_position.z;
        mb_3D_vector tx_axis = {1.0, 0.0, 0.0};
        mb_3D_vector rx_axis = {0.0, 1.0, 0.0};
        mb_beaudoin_unrotate(verbose, tx_axis, tx_align, &tx_axis, error);
        mb_beaudoin_unrotate(verbose, tx_axis, tx_orientation, &tx_axis, error);
        mb_beaudoin_unrotate(verbose, rx_axis, rx_align, &rx_axis, error);
        mb_beaudoin_unrotate(verbose, rx_axis, rx_orientation, &rx_axis, error);
        mb_3D_vector beam;
        beam.x = sin(DTR * theta) * cos(DTR * (beamAzimuth + reference_heading));
        beam.y = sin(DTR * theta) * sin(DTR * (beamAzimuth + reference_heading));
        beam.z = cos(DTR * theta);
        mb_3D_vector offset = {0.0, 0.0, 0.0};
        if (!from_stored)
          mb_beam_bistatic_offset(verbose, tx_position, rx_position, tx_axis, rx_axis, beam, 0.5 * soundspeed * ttime,
                                  &offset, error);
        const double alongtrack_offset = offset.x * headingy + offset.y * headingx;
        const double acrosstrack_offset = offset.y * headingy - offset.x * headingx;

        /* There is no value for an acrosstrack offset, and a vertical one (beam_heave) would also
            move the start of the ray, which Kongsberg has at the transducer depth of the ping. So
            change the beam to end that much farther to starboard and down. */
        mb_beam_shift(verbose, soundspeed, acrosstrack_offset, 0.0, offset.z, &ttime, &theta, &phi, error);

        xmt->xmtSounding[i].soundingIndex = mrz->sounding[i].soundingIndex;
        xmt->xmtSounding[i].padding0 = 0;
        xmt->xmtSounding[i].twtt = ttime;
        xmt->xmtSounding[i].angle_vertical = theta;
        xmt->xmtSounding[i].angle_azimuthal = phi;
        xmt->xmtSounding[i].beam_heave = 0.0;
        xmt->xmtSounding[i].alongtrack_offset = alongtrack_offset;
//fprintf(stderr, "receive_time_delay:%f xmt->xmtPingInfo.speed:%f\n", receive_time_delay, xmt->xmtPingInfo.speed);
//fprintf(stderr, "preprocess: imrz:%d beam %d %d: tt:%f  angle_xtrk:%f  angle_ltrk:%f  angle_null:%f  depth_off:%f  ltrk_off:%f\n",
//imrz, i, xmt->xmtSounding[i].soundingIndex, xmt->xmtSounding[i].twtt, xmt->xmtSounding[i].angle_vertical, xmt->xmtSounding[i].angle_azimuthal, 
//0.0, xmt->xmtSounding[i].beam_heave, xmt->xmtSounding[i].alongtrack_offset);

        if (kluge_auvsentrysensordepth) {
          mrz->pingInfo.z_waterLevelReRefPoint_m = -sensordepth;
        }
      }
      if (stored_opened)
        mbsys_kmbes_stored_close(verbose, &stored);
    }

    // generate pseudosidescan unless this ping has one
    struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[0];
    if (xms->header.numBytesDgm == 0 || xms->pingCnt != mrz->cmnPart.pingCnt) {
      double *pixel_size = (double *)&mb_io_ptr->saved1;
      double *swath_width = (double *)&mb_io_ptr->saved2;
      status = mbsys_kmbes_makess(verbose, mbio_ptr, store_ptr, false,
                                  pixel_size, false, swath_width, 0, error);
    }
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       error:         %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:        %d\n", status);
  }

  return (status);

}
/*--------------------------------------------------------------------*/
/* Kongsberg's per-sounding x_reRefPoint_m/y_reRefPoint_m (ship-frame along/across-track
    offsets) are relative to the navigation and heading logged for that sounding's own
    MRZ sub-ping (pingInfo.longitude_deg/latitude_deg/headingVessel_deg), which in
    dual-swath (or any other multi-sub-ping-per-cycle) kmall data can differ measurably
    from the single reference sub-ping (imrz==0) whose navigation/heading is the only
    one reported for the whole merged MB-System ping. This reprojects a beam's
    along/across-track offsets from the frame of its own sub-ping's navigation/heading
    into the equivalent offsets in the reference sub-ping's frame - via absolute lon/lat
    - using the same rotation and meters-to-degrees convention as mb_extract_lonlat()
    and mb_read() (src/mbio/mb_access.c, src/mbio/mb_read.c) - so that every beam ends
    up correctly georeferenced once the caller applies the single reported reference
    navigation/heading to bathacrosstrack/bathalongtrack. */
static void mbsys_kmbes_reproject_beam_to_reference(double navlon_sounding, double navlat_sounding, double heading_sounding,
                                                     double navlon_ref, double navlat_ref, double heading_ref,
                                                     double acrosstrack_sounding, double alongtrack_sounding,
                                                     double *acrosstrack_ref, double *alongtrack_ref) {
  double mtodeglon_sounding, mtodeglat_sounding;
  mb_coor_scale(0, navlat_sounding, &mtodeglon_sounding, &mtodeglat_sounding);
  const double headingx_sounding = sin(DTR * heading_sounding);
  const double headingy_sounding = cos(DTR * heading_sounding);
  const double lon = navlon_sounding + headingy_sounding * mtodeglon_sounding * acrosstrack_sounding
                                      + headingx_sounding * mtodeglon_sounding * alongtrack_sounding;
  const double lat = navlat_sounding - headingx_sounding * mtodeglat_sounding * acrosstrack_sounding
                                      + headingy_sounding * mtodeglat_sounding * alongtrack_sounding;

  double mtodeglon_ref, mtodeglat_ref;
  mb_coor_scale(0, navlat_ref, &mtodeglon_ref, &mtodeglat_ref);
  const double dE = remainder(lon - navlon_ref, 360.0) / mtodeglon_ref;
  const double dN = (lat - navlat_ref) / mtodeglat_ref;
  const double headingx_ref = sin(DTR * heading_ref);
  const double headingy_ref = cos(DTR * heading_ref);
  *acrosstrack_ref = headingy_ref * dE - headingx_ref * dN;
  *alongtrack_ref = headingx_ref * dE + headingy_ref * dN;
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_extract(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int time_i[7], double *time_d,
                                 double *navlon, double *navlat, double *speed, double *heading, int *nbath, int *namp, int *nss,
                                 char *beamflag, double *bath, double *amp, double *bathacrosstrack, double *bathalongtrack,
                                 double *ss, double *ssacrosstrack, double *ssalongtrack, char *comment, int *error) {

if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
  }

  /* get mbio descriptor */
  struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;
  // struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[0];
  struct mbsys_kmbes_spo *spo = (struct mbsys_kmbes_spo *)&store->spo;
  struct mbsys_kmbes_skm *skm = (struct mbsys_kmbes_skm *)&store->skm;
  // struct mbsys_kmbes_sde *sde = (struct mbsys_kmbes_sde *)&store->sde;
  // struct mbsys_kmbes_shi *shi = (struct mbsys_kmbes_shi *)&store->shi;
  struct mbsys_kmbes_sha *sha = (struct mbsys_kmbes_sha *)&store->sha;
  struct mbsys_kmbes_cpo *cpo = (struct mbsys_kmbes_cpo *)&store->cpo;
  struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[0];
  struct mbsys_kmbes_xmc *xmc = (struct mbsys_kmbes_xmc *)&store->xmc;
  struct mbsys_kmbes_xmt *xmt = (struct mbsys_kmbes_xmt *)&store->xmt[0];
  struct mbsys_kmbes_xms *xms = (struct mbsys_kmbes_xms *)&store->xms;

  /* get data kind */
  *kind = store->kind;

  /* extract data from structure */
  if (*kind == MB_DATA_DATA) {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    /* get navigation */
    *navlon = xmt->xmtPingInfo.longitude;
    *navlat = xmt->xmtPingInfo.latitude;

    /* get speed */
    *speed = 3.6 * xmt->xmtPingInfo.speed;

    /* get heading */
    *heading = xmt->xmtPingInfo.heading;

    /* set beamwidths in mb_io structure */
    mb_io_ptr->beamwidth_xtrack = mrz->pingInfo.receiveArraySizeUsed_deg;
    mb_io_ptr->beamwidth_ltrack = mrz->pingInfo.transmitArraySizeUsed_deg;

    /* read distance and depth values from all sub-pings into storage arrays */
    *nbath = 0;
    *namp = 0;
    *nss = 0;
    int numSoundings = 0;
    for (int imrz = 0; imrz < store->n_mrz_read; imrz++) {
      mrz = (struct mbsys_kmbes_mrz *)&store->mrz[imrz];

      /* Beams from any sub-ping other than the reference (imrz==0) were logged with
          their own navigation/heading (dual-swath sub-pings can be a fraction of a
          second, and a measurable vessel motion, apart) - reproject them into the
          reference sub-ping's frame so they end up correctly positioned once *navlon,
          *navlat, *heading (always the reference sub-ping's values) are applied. */
      /* The soundings of each sub-ping are relative to the vessel reference point, whereas the
          navigation reported is that of the sonar reference point, which is displaced from it by
          the sub-ping's lever arm. Remove the lever arm to make the soundings relative to the
          sub-ping's sonar reference point, which is the sub-ping's #XMT navigation. */
      const struct mbsys_kmbes_xmt *xmt_i = (struct mbsys_kmbes_xmt *)&store->xmt[imrz];
      const double lever_across = xmt_i->xmtPingInfo.lever_acrosstrack;
      const double lever_along = xmt_i->xmtPingInfo.lever_alongtrack;
      const bool reproject_beams = (imrz != 0)
              && (xmt_i->xmtPingInfo.longitude != *navlon || xmt_i->xmtPingInfo.latitude != *navlat
                  || mrz->pingInfo.headingVessel_deg != *heading);

      for (int i = 0;
            i < (mrz->rxInfo.numSoundingsMaxMain + mrz->rxInfo.numExtraDetections);
            i++) {
        beamflag[numSoundings] = mrz->sounding[i].beamflag;
        if (!mb_beam_check_flag_null(mrz->sounding[i].beamflag) && mrz->sounding[i].twoWayTravelTime_sec > 0.0) {
          bath[numSoundings] = mrz->sounding[i].z_reRefPoint_m
                                - mrz->pingInfo.z_waterLevelReRefPoint_m;
          const double across_sonar = mrz->sounding[i].y_reRefPoint_m - lever_across;
          const double along_sonar = mrz->sounding[i].x_reRefPoint_m - lever_along;
          if (reproject_beams) {
            mbsys_kmbes_reproject_beam_to_reference(xmt_i->xmtPingInfo.longitude, xmt_i->xmtPingInfo.latitude,
                                                     mrz->pingInfo.headingVessel_deg, *navlon, *navlat, *heading,
                                                     across_sonar, along_sonar,
                                                     &bathacrosstrack[numSoundings], &bathalongtrack[numSoundings]);
          } else {
            bathacrosstrack[numSoundings] = across_sonar;
            bathalongtrack[numSoundings] = along_sonar;
          }
          amp[numSoundings] = mrz->sounding[i].reflectivity1_dB;
        } else {
          bath[numSoundings] = 0.0;
          bathacrosstrack[numSoundings] = 0.0;
          bathalongtrack[numSoundings] = 0.0;
          amp[numSoundings] = 0.0;
        }
//fprintf(stderr,"\n%s:%d:%s: %4.4d/%2.2d/%2.2d-%2.2d:%2.2d:%2.2d.%6.6d txd:%f wlr:%f ehr:%f zreref:%f bath:%f flag:%d %d amp:%f\n",
//__FILE__, __LINE__, __func__,
//time_i[0], time_i[1], time_i[2], time_i[3], time_i[4], time_i[5], time_i[6],
//mrz->pingInfo.txTransducerDepth_m, mrz->pingInfo.z_waterLevelReRefPoint_m,
//mrz->pingInfo.ellipsoidHeightReRefPoint_m,
//mrz->sounding[i].z_reRefPoint_m, bath[numSoundings],
//mrz->sounding[i].beamflag_enabled, mrz->sounding[i].beamflag, mrz->sounding[i].reflectivity1_dB);
        numSoundings++;
      }
    }
    *nbath = numSoundings;
    *namp = numSoundings;
		*nss = MIN(xms->pixels_ss, MBSYS_KMBES_MAX_PIXELS);
		store->num_pixels = *nss;
		double pixel_size = xms->pixel_size;
		int pixels_per_swath = MBSYS_KMBES_MAX_PIXELS / xms->num_swaths;

		for (int iswath = 0; iswath < xms->num_swaths; iswath++) {
				int pixel_offset = iswath * pixels_per_swath;
				int center_pixel = pixel_offset + pixels_per_swath / 2;

				/* the pseudosidescan pixel positions are relative to the vessel reference point, so
				    make them relative to the sonar reference point by removing the lever arm */
				const struct mbsys_kmbes_xmt *xmt_swath =
						(struct mbsys_kmbes_xmt *)&store->xmt[MIN(iswath, MAX(store->n_mrz_read - 1, 0))];
				const double ss_lever_across = xmt_swath->xmtPingInfo.lever_acrosstrack;
				const double ss_lever_along = xmt_swath->xmtPingInfo.lever_alongtrack;
				for (int i = pixel_offset; i < pixel_offset + pixels_per_swath; i++) {
						ssacrosstrack[i] = pixel_size * (i - center_pixel) - ss_lever_across;
						if (xms->ss[i] == MBSYS_KMBES_INVALID_SS
								|| (xms->ss[i] == MBSYS_KMBES_INVALID_AMP && xms->ss_alongtrack[i] == 0.0)) {
								ss[i] = MB_SIDESCAN_NULL;
								ssalongtrack[i] = 0.0;
						} else {
								ss[i] = xms->ss[i];
								ssalongtrack[i] = xms->ss_alongtrack[i] - ss_lever_along;
						}
				}
		}
    if (verbose >= 2) {
      fprintf(stderr, "\ndbg4  Data extracted by MBIO function <%s>\n", __func__);
      fprintf(stderr, "dbg4  Extracted values:\n");
      fprintf(stderr, "dbg4       kind:       %d\n", *kind);
      fprintf(stderr, "dbg4       error:      %d\n", *error);
      fprintf(stderr, "dbg4       time_i[0]:  %d\n", time_i[0]);
      fprintf(stderr, "dbg4       time_i[1]:  %d\n", time_i[1]);
      fprintf(stderr, "dbg4       time_i[2]:  %d\n", time_i[2]);
      fprintf(stderr, "dbg4       time_i[3]:  %d\n", time_i[3]);
      fprintf(stderr, "dbg4       time_i[4]:  %d\n", time_i[4]);
      fprintf(stderr, "dbg4       time_i[5]:  %d\n", time_i[5]);
      fprintf(stderr, "dbg4       time_i[6]:  %d\n", time_i[6]);
      fprintf(stderr, "dbg4       time_d:     %f\n", *time_d);
      fprintf(stderr, "dbg4       longitude:  %f\n", *navlon);
      fprintf(stderr, "dbg4       latitude:   %f\n", *navlat);
      fprintf(stderr, "dbg4       speed:      %f\n", *speed);
      fprintf(stderr, "dbg4       heading:    %f\n", *heading);
      fprintf(stderr, "dbg4       nbath:      %d\n", *nbath);
      for (int i = 0; i < *nbath; i++)
        fprintf(stderr, "dbg4       beam:%d  flag:%3d  bath:%f  acrosstrack:%f  alongtrack:%f\n", i, beamflag[i], bath[i],
                bathacrosstrack[i], bathalongtrack[i]);
      fprintf(stderr, "dbg4        namp:     %d\n", *namp);
      for (int i = 0; i < *namp; i++)
        fprintf(stderr, "dbg4        beam:%d   amp:%f  acrosstrack:%f  alongtrack:%f\n", i, amp[i], bathacrosstrack[i],
                bathalongtrack[i]);
      fprintf(stderr, "dbg4        nss:      %d\n", *nss);
      for (int i = 0; i < *nss; i++)
        fprintf(stderr, "dbg4        pixel:%d   ss:%f  acrosstrack:%f  alongtrack:%f\n", i, ss[i], ssacrosstrack[i],
                ssalongtrack[i]);
    }

    /* done translating values */
  }

  /* extract data from structure */
  else if (*kind == MB_DATA_NAV) {
    /* get time */
    mbsys_kmbes_active_position(store_ptr, time_d);
    mb_get_date(verbose, *time_d, time_i);

    /* get navigation */
    *navlon = spo->sensorData.correctedLong_deg;
    *navlat = spo->sensorData.correctedLat_deg;

    /* get speed */
    *speed = 3.6 * mbsys_kmbes_logged_speed(spo->sensorData.speedOverGround_mPerSec);

    /* get heading */
    *heading = spo->sensorData.courseOverGround_deg;

    /* set beam and pixel numbers */
    *nbath = 0;
    *namp = 0;
    *nss = 0;

    if (verbose >= 5) {
      fprintf(stderr, "\ndbg4  Data extracted by MBIO function <%s>\n", __func__);
      fprintf(stderr, "dbg4  Extracted values:\n");
      fprintf(stderr, "dbg4       kind:       %d\n", *kind);
      fprintf(stderr, "dbg4       error:      %d\n", *error);
      fprintf(stderr, "dbg4       time_i[0]:  %d\n", time_i[0]);
      fprintf(stderr, "dbg4       time_i[1]:  %d\n", time_i[1]);
      fprintf(stderr, "dbg4       time_i[2]:  %d\n", time_i[2]);
      fprintf(stderr, "dbg4       time_i[3]:  %d\n", time_i[3]);
      fprintf(stderr, "dbg4       time_i[4]:  %d\n", time_i[4]);
      fprintf(stderr, "dbg4       time_i[5]:  %d\n", time_i[5]);
      fprintf(stderr, "dbg4       time_i[6]:  %d\n", time_i[6]);
      fprintf(stderr, "dbg4       time_d:     %f\n", *time_d);
      fprintf(stderr, "dbg4       longitude:  %f\n", *navlon);
      fprintf(stderr, "dbg4       latitude:   %f\n", *navlat);
      fprintf(stderr, "dbg4       speed:      %f\n", *speed);
      fprintf(stderr, "dbg4       heading:    %f\n", *heading);
    }

    /* done translating values */
  }

  /* extract data from structure */
  else if (*kind == MB_DATA_NAV1) {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    /* get navigation */
    *navlon = skm->sample[0].KMdefault.longitude_deg;
    *navlat = skm->sample[0].KMdefault.latitude_deg;

    /* get speed */
    *speed = 3.6 * sqrt(skm->sample[0].KMdefault.velNorth
                          * skm->sample[0].KMdefault.velNorth
                        + skm->sample[0].KMdefault.velEast
                          * skm->sample[0].KMdefault.velEast);

    /* get heading */
    *heading = skm->sample[0].KMdefault.heading_deg;

    /* set beam and pixel numbers */
    *nbath = 0;
    *namp = 0;
    *nss = 0;

    if (verbose >= 5) {
      fprintf(stderr, "\ndbg4  Data extracted by MBIO function <%s>\n", __func__);
      fprintf(stderr, "dbg4  Extracted values:\n");
      fprintf(stderr, "dbg4       kind:       %d\n", *kind);
      fprintf(stderr, "dbg4       error:      %d\n", *error);
      fprintf(stderr, "dbg4       time_i[0]:  %d\n", time_i[0]);
      fprintf(stderr, "dbg4       time_i[1]:  %d\n", time_i[1]);
      fprintf(stderr, "dbg4       time_i[2]:  %d\n", time_i[2]);
      fprintf(stderr, "dbg4       time_i[3]:  %d\n", time_i[3]);
      fprintf(stderr, "dbg4       time_i[4]:  %d\n", time_i[4]);
      fprintf(stderr, "dbg4       time_i[5]:  %d\n", time_i[5]);
      fprintf(stderr, "dbg4       time_i[6]:  %d\n", time_i[6]);
      fprintf(stderr, "dbg4       time_d:     %f\n", *time_d);
      fprintf(stderr, "dbg4       longitude:  %f\n", *navlon);
      fprintf(stderr, "dbg4       latitude:   %f\n", *navlat);
      fprintf(stderr, "dbg4       speed:      %f\n", *speed);
      fprintf(stderr, "dbg4       heading:    %f\n", *heading);
    }

    /* done translating values */
  }

  /* extract data from structure */
  else if (*kind == MB_DATA_NAV2) {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    /* get navigation */
    *navlon = skm->sample[0].KMdefault.longitude_deg;
    *navlat = skm->sample[0].KMdefault.latitude_deg;

    /* get speed */
    *speed = 3.6 * sqrt(skm->sample[0].KMdefault.velNorth
                          * skm->sample[0].KMdefault.velNorth
                        + skm->sample[0].KMdefault.velEast
                          * skm->sample[0].KMdefault.velEast);

    /* get heading */
    *heading = skm->sample[0].KMdefault.heading_deg;

    /* set beam and pixel numbers */
    *nbath = 0;
    *namp = 0;
    *nss = 0;

    if (verbose >= 5) {
      fprintf(stderr, "\ndbg4  Data extracted by MBIO function <%s>\n", __func__);
      fprintf(stderr, "dbg4  Extracted values:\n");
      fprintf(stderr, "dbg4       kind:       %d\n", *kind);
      fprintf(stderr, "dbg4       error:      %d\n", *error);
      fprintf(stderr, "dbg4       time_i[0]:  %d\n", time_i[0]);
      fprintf(stderr, "dbg4       time_i[1]:  %d\n", time_i[1]);
      fprintf(stderr, "dbg4       time_i[2]:  %d\n", time_i[2]);
      fprintf(stderr, "dbg4       time_i[3]:  %d\n", time_i[3]);
      fprintf(stderr, "dbg4       time_i[4]:  %d\n", time_i[4]);
      fprintf(stderr, "dbg4       time_i[5]:  %d\n", time_i[5]);
      fprintf(stderr, "dbg4       time_i[6]:  %d\n", time_i[6]);
      fprintf(stderr, "dbg4       time_d:     %f\n", *time_d);
      fprintf(stderr, "dbg4       longitude:  %f\n", *navlon);
      fprintf(stderr, "dbg4       latitude:   %f\n", *navlat);
      fprintf(stderr, "dbg4       speed:      %f\n", *speed);
      fprintf(stderr, "dbg4       heading:    %f\n", *heading);
    }

    /* done translating values */
  }

  /* extract data from structure */
  else if (*kind == MB_DATA_NAV3) {
    /* get time */
    mbsys_kmbes_active_position(store_ptr, time_d);
    mb_get_date(verbose, *time_d, time_i);

    /* get navigation */
    *navlon = cpo->sensorData.correctedLong_deg;
    *navlat = cpo->sensorData.correctedLat_deg;

    /* get speed */
    *speed = 3.6 * mbsys_kmbes_logged_speed(cpo->sensorData.speedOverGround_mPerSec);

    /* get heading */
    *heading = cpo->sensorData.courseOverGround_deg;

    /* set beam and pixel numbers */
    *nbath = 0;
    *namp = 0;
    *nss = 0;

    if (verbose >= 5) {
      fprintf(stderr, "\ndbg4  Data extracted by MBIO function <%s>\n", __func__);
      fprintf(stderr, "dbg4  Extracted values:\n");
      fprintf(stderr, "dbg4       kind:       %d\n", *kind);
      fprintf(stderr, "dbg4       error:      %d\n", *error);
      fprintf(stderr, "dbg4       time_i[0]:  %d\n", time_i[0]);
      fprintf(stderr, "dbg4       time_i[1]:  %d\n", time_i[1]);
      fprintf(stderr, "dbg4       time_i[2]:  %d\n", time_i[2]);
      fprintf(stderr, "dbg4       time_i[3]:  %d\n", time_i[3]);
      fprintf(stderr, "dbg4       time_i[4]:  %d\n", time_i[4]);
      fprintf(stderr, "dbg4       time_i[5]:  %d\n", time_i[5]);
      fprintf(stderr, "dbg4       time_i[6]:  %d\n", time_i[6]);
      fprintf(stderr, "dbg4       time_d:     %f\n", *time_d);
      fprintf(stderr, "dbg4       longitude:  %f\n", *navlon);
      fprintf(stderr, "dbg4       latitude:   %f\n", *navlat);
      fprintf(stderr, "dbg4       speed:      %f\n", *speed);
      fprintf(stderr, "dbg4       heading:    %f\n", *heading);
    }

    /* done translating values */
  }

  /* extract data from structure */
  else if (*kind == MB_DATA_SENSORDEPTH) {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    /* get navigation */
    *navlon = xmt->xmtPingInfo.longitude;
    *navlat = xmt->xmtPingInfo.latitude;

    /* get speed */
    *speed = 3.6 * xmt->xmtPingInfo.speed;

    /* get heading */
    *heading = xmt->xmtPingInfo.heading;

    /* set beam and pixel numbers */
    *nbath = 0;
    *namp = 0;
    *nss = 0;

    if (verbose >= 5) {
      fprintf(stderr, "\ndbg4  Data extracted by MBIO function <%s>\n", __func__);
      fprintf(stderr, "dbg4  Extracted values:\n");
      fprintf(stderr, "dbg4       kind:       %d\n", *kind);
      fprintf(stderr, "dbg4       error:      %d\n", *error);
      fprintf(stderr, "dbg4       time_i[0]:  %d\n", time_i[0]);
      fprintf(stderr, "dbg4       time_i[1]:  %d\n", time_i[1]);
      fprintf(stderr, "dbg4       time_i[2]:  %d\n", time_i[2]);
      fprintf(stderr, "dbg4       time_i[3]:  %d\n", time_i[3]);
      fprintf(stderr, "dbg4       time_i[4]:  %d\n", time_i[4]);
      fprintf(stderr, "dbg4       time_i[5]:  %d\n", time_i[5]);
      fprintf(stderr, "dbg4       time_i[6]:  %d\n", time_i[6]);
      fprintf(stderr, "dbg4       time_d:     %f\n", *time_d);
      fprintf(stderr, "dbg4       longitude:  %f\n", *navlon);
      fprintf(stderr, "dbg4       latitude:   %f\n", *navlat);
      fprintf(stderr, "dbg4       speed:      %f\n", *speed);
      fprintf(stderr, "dbg4       heading:    %f\n", *heading);
    }

    /* done translating values */
  }

  /* extract data from structure */
  else if (*kind == MB_DATA_HEADING) {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    /* get navigation */
    *navlon = xmt->xmtPingInfo.longitude;
    *navlat = xmt->xmtPingInfo.latitude;

    /* get speed */
    *speed = 3.6 * xmt->xmtPingInfo.speed;

    /* get heading */
    *heading = sha->sensorData[0].headingCorrected_deg;

    /* set beam and pixel numbers */
    *nbath = 0;
    *namp = 0;
    *nss = 0;

    if (verbose >= 5) {
      fprintf(stderr, "\ndbg4  Data extracted by MBIO function <%s>\n", __func__);
      fprintf(stderr, "dbg4  Extracted values:\n");
      fprintf(stderr, "dbg4       kind:       %d\n", *kind);
      fprintf(stderr, "dbg4       error:      %d\n", *error);
      fprintf(stderr, "dbg4       time_i[0]:  %d\n", time_i[0]);
      fprintf(stderr, "dbg4       time_i[1]:  %d\n", time_i[1]);
      fprintf(stderr, "dbg4       time_i[2]:  %d\n", time_i[2]);
      fprintf(stderr, "dbg4       time_i[3]:  %d\n", time_i[3]);
      fprintf(stderr, "dbg4       time_i[4]:  %d\n", time_i[4]);
      fprintf(stderr, "dbg4       time_i[5]:  %d\n", time_i[5]);
      fprintf(stderr, "dbg4       time_i[6]:  %d\n", time_i[6]);
      fprintf(stderr, "dbg4       time_d:     %f\n", *time_d);
      fprintf(stderr, "dbg4       longitude:  %f\n", *navlon);
      fprintf(stderr, "dbg4       latitude:   %f\n", *navlat);
      fprintf(stderr, "dbg4       speed:      %f\n", *speed);
      fprintf(stderr, "dbg4       heading:    %f\n", *heading);
    }

    /* done translating values */
  }

  /* extract comment from structure */
  else if (*kind == MB_DATA_COMMENT) {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    /* copy comment */
    if (strlen(xmc->comment) > 0) {
      memset((void *)comment, 0, MB_COMMENT_MAXLINE);
		  strncpy(comment, xmc->comment, MB_COMMENT_MAXLINE - 1);
    }
    else
      comment[0] = '\0';

    if (verbose >= 4) {
      fprintf(stderr, "\ndbg4  Comment extracted by MBIO function <%s>\n", __func__);
      fprintf(stderr, "dbg4  New ping values:\n");
      fprintf(stderr, "dbg4       kind:       %d\n", *kind);
      fprintf(stderr, "dbg4       error:      %d\n", *error);
      fprintf(stderr, "dbg4       time_i[0]:  %d\n", time_i[0]);
      fprintf(stderr, "dbg4       time_i[1]:  %d\n", time_i[1]);
      fprintf(stderr, "dbg4       time_i[2]:  %d\n", time_i[2]);
      fprintf(stderr, "dbg4       time_i[3]:  %d\n", time_i[3]);
      fprintf(stderr, "dbg4       time_i[4]:  %d\n", time_i[4]);
      fprintf(stderr, "dbg4       time_i[5]:  %d\n", time_i[5]);
      fprintf(stderr, "dbg4       time_i[6]:  %d\n", time_i[6]);
      fprintf(stderr, "dbg4       time_d:     %f\n", *time_d);
      fprintf(stderr, "dbg4       comment:    %s\n", comment);
    }
  }

  /* set time for other data records */
  else {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    if (verbose >= 4) {
      fprintf(stderr, "\ndbg4  Data extracted by MBIO function <%s>\n", __func__);
      fprintf(stderr, "dbg4  Extracted values:\n");
      fprintf(stderr, "dbg4       kind:       %d\n", *kind);
      fprintf(stderr, "dbg4       error:      %d\n", *error);
      fprintf(stderr, "dbg4       time_i[0]:  %d\n", time_i[0]);
      fprintf(stderr, "dbg4       time_i[1]:  %d\n", time_i[1]);
      fprintf(stderr, "dbg4       time_i[2]:  %d\n", time_i[2]);
      fprintf(stderr, "dbg4       time_i[3]:  %d\n", time_i[3]);
      fprintf(stderr, "dbg4       time_i[4]:  %d\n", time_i[4]);
      fprintf(stderr, "dbg4       time_i[5]:  %d\n", time_i[5]);
      fprintf(stderr, "dbg4       time_i[6]:  %d\n", time_i[6]);
      fprintf(stderr, "dbg4       time_d:     %f\n", *time_d);
      fprintf(stderr, "dbg4       comment:    %s\n", comment);
    }
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:       %d\n", *kind);
  }
  if (verbose >= 2 && *error <= MB_ERROR_NO_ERROR && *kind == MB_DATA_COMMENT) {
    fprintf(stderr, "dbg2       comment:     \ndbg2       %s\n", comment);
  }
  else if (verbose >= 2 && *error <= MB_ERROR_NO_ERROR && *kind != MB_DATA_COMMENT) {
    fprintf(stderr, "dbg2       time_i[0]:     %d\n", time_i[0]);
    fprintf(stderr, "dbg2       time_i[1]:     %d\n", time_i[1]);
    fprintf(stderr, "dbg2       time_i[2]:     %d\n", time_i[2]);
    fprintf(stderr, "dbg2       time_i[3]:     %d\n", time_i[3]);
    fprintf(stderr, "dbg2       time_i[4]:     %d\n", time_i[4]);
    fprintf(stderr, "dbg2       time_i[5]:     %d\n", time_i[5]);
    fprintf(stderr, "dbg2       time_i[6]:     %d\n", time_i[6]);
    fprintf(stderr, "dbg2       time_d:        %f\n", *time_d);
  }
  if (verbose >= 2 && (*kind == MB_DATA_DATA || *kind == MB_DATA_NAV 
  		|| *kind == MB_DATA_NAV1 || *kind == MB_DATA_NAV2 || *kind == MB_DATA_NAV3)) {
    fprintf(stderr, "dbg2       longitude:     %f\n", *navlon);
    fprintf(stderr, "dbg2       latitude:      %f\n", *navlat);
    fprintf(stderr, "dbg2       speed:         %f\n", *speed);
    fprintf(stderr, "dbg2       heading:       %f\n", *heading);
  }
  if (verbose >= 2 && *error <= MB_ERROR_NO_ERROR && *kind == MB_DATA_DATA) {
    fprintf(stderr, "dbg2       nbath:      %d\n", *nbath);
    for (int i = 0; i < *nbath; i++)
      fprintf(stderr, "dbg2       beam:%d  flag:%3d  bath:%f  acrosstrack:%f  alongtrack:%f\n", i, beamflag[i], bath[i],
              bathacrosstrack[i], bathalongtrack[i]);
    fprintf(stderr, "dbg2        namp:     %d\n", *namp);
    for (int i = 0; i < *namp; i++)
      fprintf(stderr, "dbg2       beam:%d   amp:%f  acrosstrack:%f  alongtrack:%f\n", i, amp[i], bathacrosstrack[i],
              bathalongtrack[i]);
    fprintf(stderr, "dbg2        nss:      %d\n", *nss);
    for (int i = 0; i < *nss; i++)
      fprintf(stderr, "dbg2        pixel:%d   ss:%f  acrosstrack:%f  alongtrack:%f\n", i, ss[i], ssacrosstrack[i],
              ssalongtrack[i]);
  }

  const int status = MB_SUCCESS;

  if (verbose >= 2) {
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_insert(int verbose, void *mbio_ptr, void *store_ptr, int kind, int time_i[7], double time_d,
                                double navlon, double navlat, double speed, double heading, int nbath, int namp, int nss,
                                char *beamflag, double *bath, double *amp, double *bathacrosstrack, double *bathalongtrack,
                                double *ss, double *ssacrosstrack, double *ssalongtrack, char *comment, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       kind:       %d\n", kind);
  }
  if (verbose >= 2 && kind == MB_DATA_COMMENT) {
    fprintf(stderr, "dbg2       comment:     \ndbg2       %s\n", comment);
  }
  if (verbose >= 2 && (kind != MB_DATA_COMMENT)) {
    fprintf(stderr, "dbg2       time_i[0]:  %d\n", time_i[0]);
    fprintf(stderr, "dbg2       time_i[1]:  %d\n", time_i[1]);
    fprintf(stderr, "dbg2       time_i[2]:  %d\n", time_i[2]);
    fprintf(stderr, "dbg2       time_i[3]:  %d\n", time_i[3]);
    fprintf(stderr, "dbg2       time_i[4]:  %d\n", time_i[4]);
    fprintf(stderr, "dbg2       time_i[5]:  %d\n", time_i[5]);
    fprintf(stderr, "dbg2       time_i[6]:  %d\n", time_i[6]);
    fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
  }
  if (verbose >= 2 && (kind == MB_DATA_DATA || kind == MB_DATA_NAV || kind == MB_DATA_NAV1 
  		|| kind == MB_DATA_NAV2 || kind == MB_DATA_NAV3)) {
    fprintf(stderr, "dbg2       navlon:     %f\n", navlon);
    fprintf(stderr, "dbg2       navlat:     %f\n", navlat);
    fprintf(stderr, "dbg2       speed:      %f\n", speed);
    fprintf(stderr, "dbg2       heading:    %f\n", heading);
  }
  if (verbose >= 2 && kind == MB_DATA_DATA) {
    fprintf(stderr, "dbg2       nbath:      %d\n", nbath);
    if (verbose >= 3)
      for (int i = 0; i < nbath; i++)
        fprintf(stderr, "dbg3       beam:%d  flag:%3d  bath:%f  acrosstrack:%f  alongtrack:%f\n", i, beamflag[i], bath[i],
                bathacrosstrack[i], bathalongtrack[i]);
    fprintf(stderr, "dbg2       namp:       %d\n", namp);
    if (verbose >= 3)
      for (int i = 0; i < namp; i++)
        fprintf(stderr, "dbg3        beam:%d   amp:%f  acrosstrack:%f  alongtrack:%f\n", i, amp[i], bathacrosstrack[i],
                bathalongtrack[i]);
    fprintf(stderr, "dbg2        nss:       %d\n", nss);
    if (verbose >= 3)
      for (int i = 0; i < nss; i++)
        fprintf(stderr, "dbg3        beam:%d   ss:%f  acrosstrack:%f  alongtrack:%f\n", i, ss[i], ssacrosstrack[i],
                ssalongtrack[i]);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  struct mbsys_kmbes_spo *spo = (struct mbsys_kmbes_spo *)&store->spo;
  struct mbsys_kmbes_skm *skm = (struct mbsys_kmbes_skm *)&store->skm;
  // struct mbsys_kmbes_sde *sde = (struct mbsys_kmbes_sde *)&store->sde;
  struct mbsys_kmbes_sha *sha = (struct mbsys_kmbes_sha *)&store->sha;
  struct mbsys_kmbes_cpo *cpo = (struct mbsys_kmbes_cpo *)&store->cpo;
  struct mbsys_kmbes_xmc *xmc = (struct mbsys_kmbes_xmc *)&store->xmc;
  struct mbsys_kmbes_xmt *xmt = (struct mbsys_kmbes_xmt *)&store->xmt[0];
  struct mbsys_kmbes_xms *xms = (struct mbsys_kmbes_xms *)&store->xms;

  /* set data kind */
  store->kind = kind;

  /* insert data in structure */
  if (store->kind == MB_DATA_DATA) {
    bool change_timestamp = false;
    unsigned int time_sec = (unsigned int)floor(time_d);
    unsigned int time_nanosec = (unsigned int)((time_d - (double)time_sec) * 1.0e9);
    if (store->time_d != time_d) {
      for (int i = 0; i < 7; i++)
        store->time_i[i] = time_i[i];
      store->time_d = time_d;
      change_timestamp = true;
      xmt->header.time_sec = time_sec;
      xmt->header.time_nanosec = time_nanosec;
      xms->header.time_sec = time_sec;
      xms->header.time_nanosec = time_nanosec;
    }

    /* loop over all sub-pings */
    /* read distance and depth values into storage arrays */
    int numSoundings = 0;
    for(int imrz = 0; imrz < store->n_mrz_read; imrz++) {
      struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[imrz];

      if (change_timestamp) {
        mrz->header.time_sec = time_sec;
        mrz->header.time_nanosec = time_nanosec;
      }

      /* The navigation passed in is that of the sonar reference point, and the distances are
          relative to it, as returned by mbsys_kmbes_extract(). The #MRZ navigation and soundings
          are relative to the vessel reference point, which is displaced from the sonar reference
          point by the lever arm held in the #XMT datagram. The #XMT datagram holds the sonar
          navigation. */
      const struct mbsys_kmbes_xmt *xmt_i = (struct mbsys_kmbes_xmt *)&store->xmt[imrz];
      const double lever_across = xmt_i->xmtPingInfo.lever_acrosstrack;
      const double lever_along = xmt_i->xmtPingInfo.lever_alongtrack;

      /* Only the reference sub-ping (imrz==0) is represented by the single
          navlon/navlat/heading passed into this function - other sub-pings
          (dual swath etc.) keep their own distinct logged navigation/heading,
          the same way mbsys_kmbes_extract() treats them (see
          mbsys_kmbes_reproject_beam_to_reference() above). So bathacrosstrack/
          bathalongtrack, which extract() reprojected out of each sub-ping's own
          frame into the reference frame, must be reprojected back into that
          sub-ping's own (preserved) frame here - the same function run with the
          reference and sub-ping frames swapped is its own exact inverse -
          rather than overwriting the sub-ping's pingInfo with the reference
          ping's values and losing the distinction entirely. Beams without a
          detection are not reprojected, as in extract(). */
      const bool reproject_beams = (imrz != 0)
              && (xmt_i->xmtPingInfo.longitude != navlon || xmt_i->xmtPingInfo.latitude != navlat
                  || mrz->pingInfo.headingVessel_deg != xmt->xmtPingInfo.heading);
      if (imrz == 0) {
        /* leave the vessel reference point navigation as logged if the navigation and heading
            are unchanged, so that data passed through unmodified are not altered at all - the
            heading is unchanged if it is that of the #MRZ datagram, as returned by
            mbsys_kmbes_extract_nav(), or that of the #XMT datagram, which has more digits, as
            returned by mbsys_kmbes_extract() */
        const bool change_heading = (heading != mrz->pingInfo.headingVessel_deg && heading != xmt->xmtPingInfo.heading);
        if (xmt->xmtPingInfo.longitude != navlon || xmt->xmtPingInfo.latitude != navlat || change_heading) {
          double dlon;
          double dlat;
          mb_platform_displacement_to_lonlat(navlat, heading, lever_across, lever_along, &dlon, &dlat);
          mrz->pingInfo.longitude_deg = navlon - dlon;
          mrz->pingInfo.latitude_deg = navlat - dlat;
        }
        if (change_heading) {
          mrz->pingInfo.headingVessel_deg = heading;
          xmt->xmtPingInfo.heading = heading;
        }
        xmt->xmtPingInfo.longitude = navlon;
        xmt->xmtPingInfo.latitude = navlat;
        xmt->xmtPingInfo.speed = speed /  3.6;
      }

      for (int i = 0;
            i < (mrz->rxInfo.numSoundingsMaxMain + mrz->rxInfo.numExtraDetections);
            i++) {
        /* mbsys_kmbes_extract() returns zeros for a sounding without a detection - leave the
            estimates that the sonar stored for it as they are */
        if (mb_beam_check_flag_null(beamflag[numSoundings]) && mb_beam_check_flag_null(mrz->sounding[i].beamflag)) {
          numSoundings++;
          continue;
        }

        mrz->sounding[i].z_reRefPoint_m = bath[numSoundings]
                                + mrz->pingInfo.z_waterLevelReRefPoint_m;
//        mrz->sounding[i].z_reRefPoint_m = bath[numSoundings]
//                                - mrz->pingInfo.txTransducerDepth_m;
        mrz->sounding[i].beamflag = beamflag[numSoundings];
        if (reproject_beams && !mb_beam_check_flag_null(beamflag[numSoundings])
            && mrz->sounding[i].twoWayTravelTime_sec > 0.0) {
          double acrosstrack_subping, alongtrack_subping;
          mbsys_kmbes_reproject_beam_to_reference(navlon, navlat, xmt->xmtPingInfo.heading,
                                                   xmt_i->xmtPingInfo.longitude, xmt_i->xmtPingInfo.latitude,
                                                   mrz->pingInfo.headingVessel_deg,
                                                   bathacrosstrack[numSoundings], bathalongtrack[numSoundings],
                                                   &acrosstrack_subping, &alongtrack_subping);
          mrz->sounding[i].y_reRefPoint_m = acrosstrack_subping + lever_across;
          mrz->sounding[i].x_reRefPoint_m = alongtrack_subping + lever_along;
        } else {
          mrz->sounding[i].x_reRefPoint_m = bathalongtrack[numSoundings] + lever_along;
          mrz->sounding[i].y_reRefPoint_m = bathacrosstrack[numSoundings] + lever_across;
        }
        mrz->sounding[i].reflectivity1_dB = amp[numSoundings];

        numSoundings++;
      }
    }

    /* insert the sidescan */
    xms->pixels_ss = nss;
    const int pixels_per_swath = MBSYS_KMBES_MAX_PIXELS / MAX(xms->num_swaths, 1);
    for (int i = 0; i < MBSYS_KMBES_MAX_PIXELS; i++) {
      if (ss[i] == MB_SIDESCAN_NULL) {
        xms->ss[i] = MBSYS_KMBES_INVALID_SS;
        xms->ss_alongtrack[i] = 0.0;
      } else {
        /* the stored pseudosidescan alongtrack distances are relative to the vessel reference point */
        const struct mbsys_kmbes_xmt *xmt_swath =
            (struct mbsys_kmbes_xmt *)&store->xmt[MIN(i / pixels_per_swath, MAX(store->n_mrz_read - 1, 0))];
        xms->ss[i] = ss[i];
        xms->ss_alongtrack[i] = ssalongtrack[i] + xmt_swath->xmtPingInfo.lever_alongtrack;
      }
    }

  }

  /* insert data in nav structure */
  else if (store->kind == MB_DATA_NAV) {
    double position_time_d;
    mbsys_kmbes_active_position(store_ptr, &position_time_d);
    if (position_time_d != time_d) {
      spo->header.time_sec = (unsigned int)floor(time_d);
      spo->header.time_nanosec = (unsigned int)((time_d - (double)spo->header.time_sec) * 1.0e9);
      spo->sensorData.timeFromSensor_sec = spo->header.time_sec;
      spo->sensorData.timeFromSensor_nanosec = spo->header.time_nanosec;
    }
    for (int i = 0; i < 7; i++)
      store->time_i[i] = time_i[i];
    store->time_d = time_d;

    /* get navigation */
    spo->sensorData.correctedLong_deg = navlon;
    spo->sensorData.correctedLat_deg = navlat;

    /* get heading */
    spo->sensorData.courseOverGround_deg = heading;

    /* get speed  */
    spo->sensorData.speedOverGround_mPerSec = speed / 3.6;
  }

  /* insert data in nav structure */
  else if (store->kind == MB_DATA_NAV1) {
    if (store->time_d != time_d) {
      skm->header.time_sec = (unsigned int)floor(time_d);
      skm->header.time_nanosec = (unsigned int)((time_d - (double)skm->header.time_sec) * 1.0e9);
    }
    for (int i = 0; i < 7; i++)
      store->time_i[i] = time_i[i];
    store->time_d = time_d;

    /* get navigation */
    skm->sample[0].KMdefault.longitude_deg = navlon;
    skm->sample[0].KMdefault.latitude_deg = navlat;

    /* get heading */
    skm->sample[0].KMdefault.heading_deg = heading;

    /* get speed  */
  }

  /* insert data in nav structure */
  else if (store->kind == MB_DATA_NAV2) {
    if (store->time_d != time_d) {
      skm->header.time_sec = (unsigned int)floor(time_d);
      skm->header.time_nanosec = (unsigned int)((time_d - (double)skm->header.time_sec) * 1.0e9);
    }
    for (int i = 0; i < 7; i++)
      store->time_i[i] = time_i[i];
    store->time_d = time_d;

    /* get navigation */
    skm->sample[0].KMdefault.longitude_deg = navlon;
    skm->sample[0].KMdefault.latitude_deg = navlat;

    /* get heading */
    skm->sample[0].KMdefault.heading_deg = heading;

    /* get speed  */
  }

  /* insert data in nav structure */
  else if (store->kind == MB_DATA_NAV3) {
    double position_time_d;
    mbsys_kmbes_active_position(store_ptr, &position_time_d);
    if (position_time_d != time_d) {
      cpo->header.time_sec = (unsigned int)floor(time_d);
      cpo->header.time_nanosec = (unsigned int)((time_d - (double)cpo->header.time_sec) * 1.0e9);
      cpo->sensorData.timeFromSensor_sec = cpo->header.time_sec;
      cpo->sensorData.timeFromSensor_nanosec = cpo->header.time_nanosec;
    }
    for (int i = 0; i < 7; i++)
      store->time_i[i] = time_i[i];
    store->time_d = time_d;

    /* get navigation */
    cpo->sensorData.correctedLong_deg = navlon;
    cpo->sensorData.correctedLat_deg = navlat;

    /* get heading */
    cpo->sensorData.courseOverGround_deg = heading;

    /* get speed  */
    cpo->sensorData.speedOverGround_mPerSec = speed / 3.6;
  }

  /* insert data in nav structure */
  else if (store->kind == MB_DATA_SENSORDEPTH) {

  }

  /* insert data in nav structure */
  else if (store->kind == MB_DATA_HEADING) {
    if (store->time_d != time_d) {
      sha->header.time_sec = (unsigned int)floor(time_d);
      sha->header.time_nanosec = (unsigned int)((time_d - (double)sha->header.time_sec) * 1.0e9);
    }
    for (int i = 0; i < 7; i++)
      store->time_i[i] = time_i[i];
    store->time_d = time_d;

    /* get navigation */

    /* get heading */
    sha->sensorData[0].headingCorrected_deg = heading;

    /* get speed  */
  }

  /* insert comment in structure */
  else if (store->kind == MB_DATA_COMMENT) {
    /* copy comment */
    memset((void *)xmc->comment, 0, MB_COMMENT_MAXLINE);
    strncpy(xmc->comment, comment, MB_COMMENT_MAXLINE - 1);

    /* have to construct this record now */
    const int numBytesComment = strlen(xmc->comment) + (strlen(xmc->comment) % 2);
    xmc->header.numBytesDgm = MBSYS_KMBES_HEADER_SIZE + numBytesComment + 36;
    strncpy((char *)xmc->header.dgmType, "#XMC", 4);
    xmc->header.dgmVersion = 0;
    xmc->header.systemID = 0;
    xmc->header.echoSounderID = 0;

    /* insert current time as timestamp if needed (time_d close to zero) */
    if (fabs(time_d) < 1.0) {
      struct timespec right_now_nsec;
      clock_gettime(CLOCK_REALTIME, &right_now_nsec);
      time_d = right_now_nsec.tv_sec + 0.000000001 * right_now_nsec.tv_nsec;
      mb_get_date(verbose, time_d, time_i);
    }
    for (int i = 0; i < 7; i++)
      store->time_i[i] = time_i[i];
    store->time_d = time_d;
    xmc->header.time_sec = (int)time_d;
    xmc->header.time_nanosec = (time_d - floor(time_d)) * 1.0e9;
  }

  const int status = MB_SUCCESS;

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return value:\n");
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:  %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_ttimes(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int *nbeams, double *ttimes,
                                double *angles, double *angles_forward, double *angles_null, double *heave,
                                double *alongtrack_offset, double *draft, double *ssv, int *error) {

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       ttimes:     %p\n", (void *)ttimes);
    fprintf(stderr, "dbg2       angles_xtrk:%p\n", (void *)angles);
    fprintf(stderr, "dbg2       angles_ltrk:%p\n", (void *)angles_forward);
    fprintf(stderr, "dbg2       angles_null:%p\n", (void *)angles_null);
    fprintf(stderr, "dbg2       heave:      %p\n", (void *)heave);
    fprintf(stderr, "dbg2       ltrk_off:   %p\n", (void *)alongtrack_offset);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  /* get data kind */
  *kind = store->kind;

  int status = MB_SUCCESS;

  /* extract data from structure */
  if (*kind == MB_DATA_DATA) {
    struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[0];

    /* get depth offset (heave + sonar depth) */
    *ssv = mbsys_kmbes_sonar_soundspeed(store, &mrz->pingInfo);

    /* get draft */
    *draft = mrz->pingInfo.txTransducerDepth_m;

    /* read distance and depth values from all sub-pings into storage arrays */
    const struct mbsys_kmbes_xmt *xmt_ref = &store->xmt[0];
    int numSoundings = 0;
    for (int imrz = 0; imrz < store->n_mrz_read; imrz++) {

      mrz = (struct mbsys_kmbes_mrz *)&store->mrz[imrz];
      struct mbsys_kmbes_xmt *xmt = (struct mbsys_kmbes_xmt *)&store->xmt[imrz];

      /* The angles, travel times and offsets of a sub-ping are relative to its own sonar depth,
          position and heading, but the beams of all sub-pings are raytraced with those of the
          reference sub-ping (imrz==0). Pass the differences on as heave (depth), alongtrack
          offset and azimuthal angle (heading), and shift the beams by the acrosstrack part. */
      double swath_heave = 0.0;
      double swath_alongtrack = 0.0;
      double swath_acrosstrack = 0.0;
      double swath_azimuthal = 0.0;
      if (imrz > 0) {
        swath_heave = mrz->pingInfo.txTransducerDepth_m - *draft;
        swath_azimuthal = remainder(xmt_ref->xmtPingInfo.heading - xmt->xmtPingInfo.heading, 360.0);
        mbsys_kmbes_reproject_beam_to_reference(xmt->xmtPingInfo.longitude, xmt->xmtPingInfo.latitude,
                                                xmt->xmtPingInfo.heading, xmt_ref->xmtPingInfo.longitude,
                                                xmt_ref->xmtPingInfo.latitude, xmt_ref->xmtPingInfo.heading, 0.0, 0.0,
                                                &swath_acrosstrack, &swath_alongtrack);
      }

      for (int i = 0;
           i < (mrz->rxInfo.numSoundingsMaxMain + mrz->rxInfo.numExtraDetections);
           i++) {
        // struct mbsys_kmbes_mrz_sounding *sounding = &mrz->sounding[i];
        // struct mbsys_kmbes_mrz_tx_sector_info *sectorInfo = &mrz->sectorInfo[sounding->txSectorNumb];

        ttimes[numSoundings] = xmt->xmtSounding[i].twtt;
        angles[numSoundings] = xmt->xmtSounding[i].angle_vertical;
        angles_forward[numSoundings] = xmt->xmtSounding[i].angle_azimuthal;
        angles_null[numSoundings] = 0.0;
        heave[numSoundings] = xmt->xmtSounding[i].beam_heave;
        alongtrack_offset[numSoundings] = xmt->xmtSounding[i].alongtrack_offset;
        if (imrz > 0) {
          angles_forward[numSoundings] += swath_azimuthal;
          heave[numSoundings] += swath_heave;
          alongtrack_offset[numSoundings] += swath_alongtrack;
          mb_beam_shift(verbose, *ssv, swath_acrosstrack, 0.0, 0.0, &ttimes[numSoundings], &angles[numSoundings],
                        &angles_forward[numSoundings], error);
        }
        numSoundings++;
      }
      *nbeams = numSoundings;

      *error = MB_ERROR_NO_ERROR;
      status = MB_SUCCESS;

    /* done translating values */
    }
  }
  /* deal with comment */
  else if (*kind == MB_DATA_COMMENT) {
    /* set status */
    *error = MB_ERROR_COMMENT;
    status = MB_FAILURE;
  }

  /* deal with other record type */
  else {
    /* set status */
    *error = MB_ERROR_OTHER;
    status = MB_FAILURE;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:       %d\n", *kind);
  }
  if (verbose >= 2 && *error == MB_ERROR_NO_ERROR) {
    fprintf(stderr, "dbg2       draft:      %f\n", *draft);
    fprintf(stderr, "dbg2       ssv:        %f\n", *ssv);
    fprintf(stderr, "dbg2       nbeams:     %d\n", *nbeams);
    for (int i = 0; i < *nbeams; i++)
      fprintf(stderr, "dbg2       beam %d: tt:%f  angle_xtrk:%f  angle_ltrk:%f  angle_null:%f  depth_off:%f  ltrk_off:%f\n",
              i, ttimes[i], angles[i], angles_forward[i], angles_null[i], heave[i], alongtrack_offset[i]);
  }
  if (verbose >= 2) {
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_detects(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int *nbeams, int *detects, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       detects:    %p\n", (void *)detects);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  /* get data kind */
  *kind = store->kind;

  int status = MB_SUCCESS;

  /* extract data from structure */
  if (*kind == MB_DATA_DATA) {
    /* get detect type for each sounding - options include:
        MB_DETECT_UNKNOWN
        MB_DETECT_AMPLITUDE
        MB_DETECT_PHASE
        MB_DETECT_UNKNOWN */
    int numSoundings = 0;
    for (int imrz = 0; imrz < store->n_mrz_read; imrz++) {
      struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[imrz];

      for (int i = 0;
            i < (mrz->rxInfo.numSoundingsMaxMain + mrz->rxInfo.numExtraDetections);
            i++) {
        if (mrz->sounding[i].detectionMethod == 1) {
          detects[numSoundings] = MB_DETECT_AMPLITUDE;
        } else if (mrz->sounding[i].detectionMethod == 2) {
          detects[numSoundings] = MB_DETECT_PHASE;
        } else {
          detects[numSoundings] = MB_DETECT_UNKNOWN;
        }
        numSoundings++;
      }
    }
    *nbeams = numSoundings;

    /* set status */
    *error = MB_ERROR_NO_ERROR;
    status = MB_SUCCESS;

    /* done translating values */
  }

  /* deal with comment */
  else if (*kind == MB_DATA_COMMENT) {
    /* set status */
    *error = MB_ERROR_COMMENT;
    status = MB_FAILURE;
  }

  /* deal with other record type */
  else {
    /* set status */
    *error = MB_ERROR_OTHER;
    status = MB_FAILURE;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:       %d\n", *kind);
  }
  if (verbose >= 2 && *error == MB_ERROR_NO_ERROR) {
    fprintf(stderr, "dbg2       nbeams:     %d\n", *nbeams);
    for (int i = 0; i < *nbeams; i++)
      fprintf(stderr, "dbg2       beam %d: detects:%d\n", i, detects[i]);
  }
  if (verbose >= 2) {
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_pulses(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int *nbeams, int *pulses, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       pulses:     %p\n", (void *)pulses);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  /* get data kind */
  *kind = store->kind;

  int status = MB_SUCCESS;

  /* extract data from structure */
  if (*kind == MB_DATA_DATA) {
    /* get transmit pulse type for each sounding - options include:
          MB_PULSE_TYPE_NUM 5
          MB_PULSE_UNKNOWN 0
          MB_PULSE_CW 1
          MB_PULSE_UPCHIRP 2
          MB_PULSE_DOWNCHIRP 3
          MB_PULSE_LIDAR 4 */
    int numSoundings = 0;
    for (int imrz = 0; imrz < store->n_mrz_read; imrz++) {
      struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[imrz];

      for (int i = 0;
            i < (mrz->rxInfo.numSoundingsMaxMain + mrz->rxInfo.numExtraDetections);
            i++) {
        /* signalWaveForm: 0 = CW, 1 = FM upsweep, 2 = FM downsweep */
        const struct mbsys_kmbes_mrz_tx_sector_info *sector = mbsys_kmbes_tx_sector(mrz, &mrz->sounding[i]);
        const int signalWaveForm = sector != NULL ? sector->signalWaveForm : -1;
        if (signalWaveForm == 0) {
          pulses[numSoundings] = MB_PULSE_CW;
        } else if (signalWaveForm == 1) {
          pulses[numSoundings] = MB_PULSE_UPCHIRP;
        } else if (signalWaveForm == 2) {
          pulses[numSoundings] = MB_PULSE_DOWNCHIRP;
        } else {
          pulses[numSoundings] = MB_PULSE_UNKNOWN;
        }
        numSoundings++;
      }
    }
    *nbeams = numSoundings;

    /* set status */
    *error = MB_ERROR_NO_ERROR;
    status = MB_SUCCESS;

    /* done translating values */
  }

  /* deal with comment */
  else if (*kind == MB_DATA_COMMENT) {
    /* set status */
    *error = MB_ERROR_COMMENT;
    status = MB_FAILURE;
  }

  /* deal with other record type */
  else {
    /* set status */
    *error = MB_ERROR_OTHER;
    status = MB_FAILURE;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:       %d\n", *kind);
  }
  if (verbose >= 2 && *error == MB_ERROR_NO_ERROR) {
    fprintf(stderr, "dbg2       nbeams:     %d\n", *nbeams);
    for (int i = 0; i < *nbeams; i++)
      fprintf(stderr, "dbg2       beam %d: pulses: %d\n", i, pulses[i]);
  }
  if (verbose >= 2) {
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_gains(int verbose, void *mbio_ptr, void *store_ptr, int *kind, double *transmit_gain,
                               double *pulse_length, double *receive_gain, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  int status = MB_SUCCESS;

  /* get data kind */
  *kind = store->kind;

  /* extract data from structure */
  if (*kind == MB_DATA_DATA) {
    struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[0];

    /* get transmit_gain (dB) */
    *transmit_gain = mrz->pingInfo.transmitPower_dB;

    /* get pulse_length (sec) */
    *pulse_length = mrz->pingInfo.maxEffTxPulseLength_sec;

    /* get receive_gain (dB) */
    *receive_gain = 0.0;

    /* set status */
    *error = MB_ERROR_NO_ERROR;
    status = MB_SUCCESS;

    /* done translating values */
  }

  /* deal with comment */
  else if (*kind == MB_DATA_COMMENT) {
    /* set status */
    *error = MB_ERROR_COMMENT;
    status = MB_FAILURE;
  }

  /* deal with other record type */
  else {
    /* set status */
    *error = MB_ERROR_OTHER;
    status = MB_FAILURE;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:       %d\n", *kind);
  }
  if (verbose >= 2 && *error == MB_ERROR_NO_ERROR) {
    fprintf(stderr, "dbg2       transmit_gain: %f\n", *transmit_gain);
    fprintf(stderr, "dbg2       pulse_length:  %f\n", *pulse_length);
    fprintf(stderr, "dbg2       receive_gain:  %f\n", *receive_gain);
  }
  if (verbose >= 2) {
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_extract_altitude(int verbose, void *mbio_ptr, void *store_ptr, int *kind, double *transducer_depth,
                                          double *altitudev, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;
  struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[0];

  int status = MB_SUCCESS;

  /* get data kind */
  *kind = store->kind;

  /* extract data from structure */
  if (*kind == MB_DATA_DATA) {

    /* get transducer depth and altitude */
    *transducer_depth = mrz->pingInfo.txTransducerDepth_m;

    /* get altitude using valid depth closest to nadir - the sounding z_reRefPoint_m
        is measured down from the vessel reference point, so the altitude of the
        transducer above the seafloor is the depth below the waterline
        (z_reRefPoint_m - z_waterLevelReRefPoint_m) minus the transducer depth */
    *altitudev = 0.0;
    double xtrackmin = 999999.9;
    for (int imrz = 0; imrz < store->n_mrz_read; imrz++) {
      mrz = (struct mbsys_kmbes_mrz *)&store->mrz[imrz];

      for (int i = 0;
            i < (mrz->rxInfo.numSoundingsMaxMain + mrz->rxInfo.numExtraDetections);
            i++) {
        if (mb_beam_ok(mrz->sounding[i].beamflag)) {
          if (fabs(mrz->sounding[i].y_reRefPoint_m) < xtrackmin) {
            xtrackmin = fabs(mrz->sounding[i].y_reRefPoint_m);
            *altitudev = mrz->sounding[i].z_reRefPoint_m - mrz->pingInfo.z_waterLevelReRefPoint_m
                          - mrz->pingInfo.txTransducerDepth_m;
          }
        }
      }
    }

    /* set status */
    *error = MB_ERROR_NO_ERROR;
    status = MB_SUCCESS;

    /* done translating values */
  }

  /* water column records (e.g. from *.kmwcd files) carry no transducer depth or
     bottom detections - the transducer depth is in the survey ping of the *.kmall */
  else if (*kind == MB_DATA_WATER_COLUMN) {
    *transducer_depth = 0.0;
    *altitudev = 0.0;
    *error = MB_ERROR_NO_ERROR;
    status = MB_SUCCESS;
  }

  /* deal with comment */
  else if (*kind == MB_DATA_COMMENT) {
    /* set status */
    *error = MB_ERROR_COMMENT;
    status = MB_FAILURE;
  }

  /* deal with other record type */
  else {
    /* set status */
    *error = MB_ERROR_OTHER;
    status = MB_FAILURE;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:              %d\n", *kind);
    fprintf(stderr, "dbg2       transducer_depth:  %f\n", *transducer_depth);
    fprintf(stderr, "dbg2       altitude:          %f\n", *altitudev);
    fprintf(stderr, "dbg2       error:             %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:            %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_extract_nav(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int time_i[7], double *time_d,
                            double *navlon, double *navlat, double *speed, double *heading, double *draft, double *roll,
                            double *pitch, double *heave, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
  }

  /* get mbio descriptor */
  struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;
  struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[0];
  struct mbsys_kmbes_xmt *xmt = (struct mbsys_kmbes_xmt *)&store->xmt[0];
  // struct mbsys_kmbes_xmb *xmb = (struct mbsys_kmbes_xmb *)&store->xmb;
  struct mbsys_kmbes_spo *spo = (struct mbsys_kmbes_spo *)&store->spo;
  struct mbsys_kmbes_skm *skm = (struct mbsys_kmbes_skm *)&store->skm;
  struct mbsys_kmbes_sde *sde = (struct mbsys_kmbes_sde *)&store->sde;
  struct mbsys_kmbes_sha *sha = (struct mbsys_kmbes_sha *)&store->sha;
  struct mbsys_kmbes_cpo *cpo = (struct mbsys_kmbes_cpo *)&store->cpo;

  /* get data kind */
  *kind = store->kind;

  int status = MB_SUCCESS;

  /* extract data from survey record */
  if (*kind == MB_DATA_DATA) {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    /* get navigation */
    *navlon = xmt->xmtPingInfo.longitude;
    *navlat = xmt->xmtPingInfo.latitude;

    /* get speed */
    *speed = 3.6 * xmt->xmtPingInfo.speed;

    /* get heading */
    *heading = mrz->pingInfo.headingVessel_deg;

    /* get draft  */
    draft[0] = mrz->pingInfo.txTransducerDepth_m;

    /* get attitude  */
    *roll = xmt->xmtPingInfo.roll;
    *pitch = xmt->xmtPingInfo.pitch;
    *heave = xmt->xmtPingInfo.heave;

    /* done translating values */
  }

  /* extract data from SPO record */
  else if (*kind == MB_DATA_NAV) {
    /* get time */
    mbsys_kmbes_active_position(store_ptr, time_d);
    mb_get_date(verbose, *time_d, time_i);

    /* get navigation */
    *navlon = spo->sensorData.correctedLong_deg;
    *navlat = spo->sensorData.correctedLat_deg;

    /* get speed */
    *speed = 3.6 * mbsys_kmbes_logged_speed(spo->sensorData.speedOverGround_mPerSec);

    /* get heading */
    if (mb_io_ptr->nheading > 0)
      mb_hedint_interp(verbose, mbio_ptr, *time_d, heading, error);
    else
      *heading = spo->sensorData.courseOverGround_deg;
  
    /* get draft  */
    if (mb_io_ptr->nsensordepth > 0) {
      mb_depint_interp(verbose, mbio_ptr, *time_d, draft, error);
      *heave = 0.0;
    } else {
      *draft = mrz->pingInfo.txTransducerDepth_m;
    }

    /* get roll pitch and heave */
    if (mb_io_ptr->nattitude > 0) {
      mb_attint_interp(verbose, mbio_ptr, *time_d, heave, roll, pitch, error);
    } else {
      *roll = xmt->xmtPingInfo.roll;
      *pitch = xmt->xmtPingInfo.pitch;
      *heave = xmt->xmtPingInfo.heave;
    }

    /* done translating values */
}

  /* extract data from SKM record */
  else if (*kind == MB_DATA_NAV1) {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    /* get navigation */
    if ((skm->infoPart.sensorDataContents & 0x00000001) && skm->infoPart.numSamplesArray > 0) {
	  *navlon = skm->sample[0].KMdefault.longitude_deg;
	  *navlat = skm->sample[0].KMdefault.latitude_deg;
	  *speed = 3.6 * sqrt(skm->sample[0].KMdefault.velNorth
							* skm->sample[0].KMdefault.velNorth
						  + skm->sample[0].KMdefault.velEast
							* skm->sample[0].KMdefault.velEast);
    }
    else  if (mb_io_ptr->nfix > 0) {
      mb_navint_interp(verbose, mbio_ptr, store->time_d, *heading, *speed, navlon, navlat, speed, error);
    }
    else {
      *navlon = xmt->xmtPingInfo.longitude;
      *navlat = xmt->xmtPingInfo.latitude;
      *speed = 3.6 * xmt->xmtPingInfo.speed;
    }

    /* get heading */
    if ((skm->infoPart.sensorDataContents & 0x00000004) && skm->infoPart.numSamplesArray > 0) {
      *heading = skm->sample[0].KMdefault.heading_deg;
    }
    else  if (mb_io_ptr->nheading > 0) {
      mb_hedint_interp(verbose, mbio_ptr, store->time_d, heading, error);
    }
    else {
      *heading = xmt->xmtPingInfo.heading;
    }

    /* get draft  */
    if (mb_io_ptr->nsensordepth > 0) {
      mb_depint_interp(verbose, mbio_ptr, *time_d, draft, error);
      *heave = 0.0;
    } 
    else {
      *draft = xmt->xmtPingInfo.sensordepth;
    }

    /* get attitude  */
    if ((skm->infoPart.sensorDataContents & 0x00000002) && skm->infoPart.numSamplesArray > 0) {
      *roll = skm->sample[0].KMdefault.roll_deg;
      *pitch = skm->sample[0].KMdefault.pitch_deg;
      *heave = skm->sample[0].KMdefault.heave_m;
    }
    else if (mb_io_ptr->nattitude > 0) {
	  mb_attint_interp(verbose, mbio_ptr, store->time_d, heave, roll, pitch, error);
    }
    else {
      *roll = xmt->xmtPingInfo.roll;
      *pitch = xmt->xmtPingInfo.pitch;
      *heave = xmt->xmtPingInfo.heave;
    }

    /* done translating values */
  }

  /* extract data from SKM record */
  else if (*kind == MB_DATA_NAV2) {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    /* get navigation */
    if ((skm->infoPart.sensorDataContents & 0x00000001) && skm->infoPart.numSamplesArray > 0) {
	  *navlon = skm->sample[0].KMdefault.longitude_deg;
	  *navlat = skm->sample[0].KMdefault.latitude_deg;
	  *speed = 3.6 * sqrt(skm->sample[0].KMdefault.velNorth
							* skm->sample[0].KMdefault.velNorth
						  + skm->sample[0].KMdefault.velEast
							* skm->sample[0].KMdefault.velEast);
    }
    else  if (mb_io_ptr->nfix > 0) {
      mb_navint_interp(verbose, mbio_ptr, store->time_d, *heading, *speed, navlon, navlat, speed, error);
    }
    else {
      *navlon = xmt->xmtPingInfo.longitude;
      *navlat = xmt->xmtPingInfo.latitude;
      *speed = 3.6 * xmt->xmtPingInfo.speed;
    }

    /* get heading */
    if ((skm->infoPart.sensorDataContents & 0x00000004) && skm->infoPart.numSamplesArray > 0) {
      *heading = skm->sample[0].KMdefault.heading_deg;
    }
    else  if (mb_io_ptr->nheading > 0) {
      mb_hedint_interp(verbose, mbio_ptr, store->time_d, heading, error);
    }
    else {
      *heading = xmt->xmtPingInfo.heading;
    }

    /* get draft  */
    if (mb_io_ptr->nsensordepth > 0) {
      mb_depint_interp(verbose, mbio_ptr, *time_d, draft, error);
      *heave = 0.0;
    } 
    else {
      *draft = xmt->xmtPingInfo.sensordepth;
    }

    /* get attitude  */
    if ((skm->infoPart.sensorDataContents & 0x00000002) && skm->infoPart.numSamplesArray > 0) {
      *roll = skm->sample[0].KMdefault.roll_deg;
      *pitch = skm->sample[0].KMdefault.pitch_deg;
      *heave = skm->sample[0].KMdefault.heave_m;
    }
    else if (mb_io_ptr->nattitude > 0) {
	  mb_attint_interp(verbose, mbio_ptr, store->time_d, heave, roll, pitch, error);
    }
    else {
      *roll = xmt->xmtPingInfo.roll;
      *pitch = xmt->xmtPingInfo.pitch;
      *heave = xmt->xmtPingInfo.heave;
    }

    /* done translating values */
  }

  /* extract data from CPO record */
  else if (*kind == MB_DATA_NAV3) {
    /* get time */
    mbsys_kmbes_active_position(store_ptr, time_d);
    mb_get_date(verbose, *time_d, time_i);

    /* get navigation */
    *navlon = cpo->sensorData.correctedLong_deg;
    *navlat = cpo->sensorData.correctedLat_deg;

    /* get speed */
    *speed = 3.6 * mbsys_kmbes_logged_speed(cpo->sensorData.speedOverGround_mPerSec);
 
    /* get heading */
    if (mb_io_ptr->nheading > 0)
      mb_hedint_interp(verbose, mbio_ptr, *time_d, heading, error);
    else
      *heading = cpo->sensorData.courseOverGround_deg;

    /* get draft  */
    if (mb_io_ptr->nsensordepth > 0) {
      mb_depint_interp(verbose, mbio_ptr, *time_d, draft, error);
      *heave = 0.0;
    } else {
      *draft = mrz->pingInfo.txTransducerDepth_m;
    }

    /* get attitude  */
    if (mb_io_ptr->nattitude > 0) {
      mb_attint_interp(verbose, mbio_ptr, *time_d, heave, roll, pitch, error);
    }
    else {
      *roll = xmt->xmtPingInfo.roll;
      *pitch = xmt->xmtPingInfo.pitch;
      *heave = xmt->xmtPingInfo.heave;
    }

    /* done translating values */
  }

  /* extract data from SDE record */
  else if (*kind == MB_DATA_SENSORDEPTH) {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    /* get navigation */
    *speed = 3.6 * xmt->xmtPingInfo.speed;
    if (mb_io_ptr->nfix > 0)
      mb_navint_interp(verbose, mbio_ptr, store->time_d, *heading, *speed, navlon, navlat, speed, error);
    else {
      *navlon = xmt->xmtPingInfo.longitude;
      *navlat = xmt->xmtPingInfo.latitude;
    }

    /* get heading */
    if (mb_io_ptr->nheading > 0)
      mb_hedint_interp(verbose, mbio_ptr, *time_d, heading, error);
    else
      *heading = mrz->pingInfo.headingVessel_deg;

    /* get draft  */
    *draft = sde->sensorData.depthUsed_m;

    /* get attitude  */
    if (mb_io_ptr->nattitude > 0) {
      mb_attint_interp(verbose, mbio_ptr, *time_d, heave, roll, pitch, error);
    }
    else {
      *roll = xmt->xmtPingInfo.roll;
      *pitch = xmt->xmtPingInfo.pitch;
      *heave = xmt->xmtPingInfo.heave;
    }

    /* done translating values */
  }

  /* extract data from heading record */
  else if (*kind == MB_DATA_HEADING) {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    /* get navigation */
    *speed = 3.6 * xmt->xmtPingInfo.speed;
    if (mb_io_ptr->nfix > 0)
      mb_navint_interp(verbose, mbio_ptr, store->time_d, *heading, *speed, navlon, navlat, speed, error);
    else {
      *navlon = xmt->xmtPingInfo.longitude;
      *navlat = xmt->xmtPingInfo.latitude;
    }

    /* get heading */
    *heading = sha->sensorData[0].headingCorrected_deg;

    /* get draft  */
    if (mb_io_ptr->nsensordepth > 0) {
      mb_depint_interp(verbose, mbio_ptr, *time_d, draft, error);
      *heave = 0.0;
    } else {
      *draft = mrz->pingInfo.txTransducerDepth_m;
    }

    /* get attitude  */
    if (mb_io_ptr->nattitude > 0) {
      mb_attint_interp(verbose, mbio_ptr, *time_d, heave, roll, pitch, error);
    }
    else {
      *roll = xmt->xmtPingInfo.roll;
      *pitch = xmt->xmtPingInfo.pitch;
      *heave = xmt->xmtPingInfo.heave;
    }

    /* done translating values */
  }

  /* deal with comment */
  else if (*kind == MB_DATA_COMMENT) {
    /* set status */
    *error = MB_ERROR_COMMENT;
    status = MB_FAILURE;

    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;
  }

  /* deal with other record type */
  else {
    /* set status */
    *error = MB_ERROR_OTHER;
    status = MB_FAILURE;

    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:          %d\n", *kind);
    fprintf(stderr, "dbg2       time_i[0]:     %d\n", time_i[0]);
    fprintf(stderr, "dbg2       time_i[1]:     %d\n", time_i[1]);
    fprintf(stderr, "dbg2       time_i[2]:     %d\n", time_i[2]);
    fprintf(stderr, "dbg2       time_i[3]:     %d\n", time_i[3]);
    fprintf(stderr, "dbg2       time_i[4]:     %d\n", time_i[4]);
    fprintf(stderr, "dbg2       time_i[5]:     %d\n", time_i[5]);
    fprintf(stderr, "dbg2       time_i[6]:     %d\n", time_i[6]);
    fprintf(stderr, "dbg2       time_d:        %f\n", *time_d);
    fprintf(stderr, "dbg2       longitude:     %f\n", *navlon);
    fprintf(stderr, "dbg2       latitude:      %f\n", *navlat);
    fprintf(stderr, "dbg2       speed:         %f\n", *speed);
    fprintf(stderr, "dbg2       heading:       %f\n", *heading);
    fprintf(stderr, "dbg2       draft:         %f\n", *draft);
    fprintf(stderr, "dbg2       roll:          %f\n", *roll);
    fprintf(stderr, "dbg2       pitch:         %f\n", *pitch);
    fprintf(stderr, "dbg2       heave:         %f\n", *heave);
    fprintf(stderr, "dbg2       error:         %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:        %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_extract_nnav(int verbose, void *mbio_ptr, void *store_ptr, int nmax, int *kind, int *n, int *time_i,
                                      double *time_d, double *navlon, double *navlat, double *speed, double *heading,
                                      double *draft, double *roll, double *pitch, double *heave, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       nmax:       %d\n", nmax);
  }

  /* get mbio descriptor */
  struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;
  struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[0];
  struct mbsys_kmbes_spo *spo = (struct mbsys_kmbes_spo *)&store->spo;
  struct mbsys_kmbes_skm *skm = (struct mbsys_kmbes_skm *)&store->skm;
  struct mbsys_kmbes_sde *sde = (struct mbsys_kmbes_sde *)&store->sde;
  struct mbsys_kmbes_sha *sha = (struct mbsys_kmbes_sha *)&store->sha;
  struct mbsys_kmbes_cpo *cpo = (struct mbsys_kmbes_cpo *)&store->cpo;
  struct mbsys_kmbes_xmt *xmt = (struct mbsys_kmbes_xmt *)&store->xmt[0];

  /* get data kind */
  *kind = store->kind;

  int status = MB_SUCCESS;

  /* extract all nav and attitude data from record SKM (KM Binary) */
  if (*kind == MB_DATA_NAV1) {
    *n = MIN(skm->infoPart.numSamplesArray, MB_NAV_MAX);

    for (int i = 0; i < *n; i++) {
      /* get time */
      time_d[i] = skm->sample[i].KMdefault.time_sec + 0.000000001 * skm->sample[i].KMdefault.time_nanosec;
      mb_get_date(verbose, time_d[i], &time_i[7*i]);
  
	  /* get heading */
	  if ((skm->infoPart.sensorDataContents & 0x00000004) && skm->infoPart.numSamplesArray > 0) {
		heading[i] = skm->sample[i].KMdefault.heading_deg;
	  }
	  else  if (mb_io_ptr->nheading > 0) {
		mb_hedint_interp(verbose, mbio_ptr, time_d[i], &heading[i], error);
	  }
	  else {
		heading[i] = xmt->xmtPingInfo.heading;
	  }

	  /* get navigation */
	  if ((skm->infoPart.sensorDataContents & 0x00000001) && skm->infoPart.numSamplesArray > 0) {
		navlon[i] = skm->sample[i].KMdefault.longitude_deg;
		navlat[i] = skm->sample[i].KMdefault.latitude_deg;
		speed[i] = 3.6 * sqrt(skm->sample[i].KMdefault.velNorth
							  * skm->sample[i].KMdefault.velNorth
							+ skm->sample[i].KMdefault.velEast
							  * skm->sample[i].KMdefault.velEast);
	  }
	  else  if (mb_io_ptr->nfix > 0) {
		mb_navint_interp(verbose, mbio_ptr, time_d[i], heading[i], 0.0, &navlon[i], &navlat[i], &speed[i], error);
	  }
	  else {
		navlon[i] = xmt->xmtPingInfo.longitude;
		navlat[i] = xmt->xmtPingInfo.latitude;
		speed[i] = 3.6 * xmt->xmtPingInfo.speed;
	  }

	  /* get draft  */
	  if (mb_io_ptr->nsensordepth > 0) {
		mb_depint_interp(verbose, mbio_ptr, time_d[i], &draft[i], error);
		heave[i] = 0.0;
	  }
	  else {
		draft[i] = xmt->xmtPingInfo.sensordepth;
	  }

	  /* get attitude  */
	  if ((skm->infoPart.sensorDataContents & 0x00000002) && skm->infoPart.numSamplesArray > 0) {
		roll[i] = skm->sample[i].KMdefault.roll_deg;
		pitch[i] = skm->sample[i].KMdefault.pitch_deg;
		heave[i] = skm->sample[i].KMdefault.heave_m;
	  }
	  else if (mb_io_ptr->nattitude > 0) {
		mb_attint_interp(verbose, mbio_ptr, time_d[i], &heave[i], &roll[i], &pitch[i], error);
	  }
	  else {
		roll[i] = xmt->xmtPingInfo.roll;
		pitch[i] = xmt->xmtPingInfo.pitch;
		heave[i] = xmt->xmtPingInfo.heave;
	  }
    }

    /* done translating values */
  }

  else if (*kind == MB_DATA_NAV2) {
    *n = MIN(skm->infoPart.numSamplesArray, MB_NAV_MAX);

    for (int i = 0; i < *n; i++) {
      /* get time */
      time_d[i] = skm->sample[i].KMdefault.time_sec + 0.000000001 * skm->sample[i].KMdefault.time_nanosec;
      mb_get_date(verbose, time_d[i], &time_i[7*i]);
  
	  /* get heading */
	  if ((skm->infoPart.sensorDataContents & 0x00000004) && skm->infoPart.numSamplesArray > 0) {
		heading[i] = skm->sample[i].KMdefault.heading_deg;
	  }
	  else  if (mb_io_ptr->nheading > 0) {
		mb_hedint_interp(verbose, mbio_ptr, time_d[i], &heading[i], error);
	  }
	  else {
		heading[i] = xmt->xmtPingInfo.heading;
	  }

	  /* get navigation */
	  if ((skm->infoPart.sensorDataContents & 0x00000001) && skm->infoPart.numSamplesArray > 0) {
		navlon[i] = skm->sample[i].KMdefault.longitude_deg;
		navlat[i] = skm->sample[i].KMdefault.latitude_deg;
		speed[i] = 3.6 * sqrt(skm->sample[i].KMdefault.velNorth
							  * skm->sample[i].KMdefault.velNorth
							+ skm->sample[i].KMdefault.velEast
							  * skm->sample[i].KMdefault.velEast);
	  }
	  else  if (mb_io_ptr->nfix > 0) {
		mb_navint_interp(verbose, mbio_ptr, time_d[i], heading[i], 0.0, &navlon[i], &navlat[i], &speed[i], error);
	  }
	  else {
		navlon[i] = xmt->xmtPingInfo.longitude;
		navlat[i] = xmt->xmtPingInfo.latitude;
		speed[i] = 3.6 * xmt->xmtPingInfo.speed;
	  }

	  /* get draft  */
	  if (mb_io_ptr->nsensordepth > 0) {
		mb_depint_interp(verbose, mbio_ptr, time_d[i], &draft[i], error);
		heave[i] = 0.0;
	  }
	  else {
		draft[i] = xmt->xmtPingInfo.sensordepth;
	  }

	  /* get attitude  */
	  if ((skm->infoPart.sensorDataContents & 0x00000002) && skm->infoPart.numSamplesArray > 0) {
		roll[i] = skm->sample[i].KMdefault.roll_deg;
		pitch[i] = skm->sample[i].KMdefault.pitch_deg;
		heave[i] = skm->sample[i].KMdefault.heave_m;
	  }
	  else if (mb_io_ptr->nattitude > 0) {
		mb_attint_interp(verbose, mbio_ptr, time_d[i], &heave[i], &roll[i], &pitch[i], error);
	  }
	  else {
		roll[i] = xmt->xmtPingInfo.roll;
		pitch[i] = xmt->xmtPingInfo.pitch;
		heave[i] = xmt->xmtPingInfo.heave;
	  }
    }

    /* done translating values */
  }

  /* extract data from heading record */
  else if (*kind == MB_DATA_HEADING) {
    *n = sha->dataInfo.numSamplesArray;

    const double sha_time_d = sha->header.time_sec + 0.000000001 * sha->header.time_nanosec;
    for (int i=0; i<*n; i++) {

      /* get time */
      time_d[i] = sha_time_d + 0.000000001 * sha->sensorData[i].timeSinceRecStart_nanosec;
      mb_get_date(verbose, time_d[i], &time_i[7*i]);

      /* get speed */
      speed[i] = 3.6 * xmt->xmtPingInfo.speed;

      /* get heading */
      heading[i] = sha->sensorData[i].headingCorrected_deg;

     /* get navigation from buffered time series */
      mb_navint_interp(verbose, mbio_ptr, time_d[i], heading[i], speed[i],
                          &(navlon[i]), &(navlat[i]), &(speed[i]), error);

      // get draft from buffered time series
      if (mb_io_ptr->nsensordepth > 0)
        mb_depint_interp(verbose, mbio_ptr, time_d[i], &(draft[i]), error);
      else
        draft[i] = 0.0;

      /* get roll pitch and heave */
      if (mb_io_ptr->nattitude > 0) {
        mb_attint_interp(verbose, mbio_ptr, time_d[i], &(heave[i]), &(roll[i]), &(pitch[i]), error);
      }
    }

    /* done translating values */
  }

  // All other records have single values so set *n=1 and call the mbsys_kmbes_extract_nav() function
  else {
    *n = 1;
    status = mbsys_kmbes_extract_nav(verbose, mbio_ptr, store_ptr, kind, time_i, time_d,
                                  navlon, navlat, speed, heading, draft, roll,
                                  pitch, heave, error);

    /* leave out the positions of a system that is not in use */
    double position_time_d;
    if ((*kind == MB_DATA_NAV || *kind == MB_DATA_NAV3) && !mbsys_kmbes_active_position(store_ptr, &position_time_d))
      *n = 0;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:       %d\n", *kind);
    fprintf(stderr, "dbg2       n:          %d\n", *n);
    for (int inav = 0; inav < *n; inav++) {
      for (int i = 0; i < 7; i++)
        fprintf(stderr, "dbg2       %d time_i[%d]:     %d\n", inav, i, time_i[inav * 7 + i]);
      fprintf(stderr, "dbg2       %d time_d:        %f\n", inav, time_d[inav]);
      fprintf(stderr, "dbg2       %d longitude:     %f\n", inav, navlon[inav]);
      fprintf(stderr, "dbg2       %d latitude:      %f\n", inav, navlat[inav]);
      fprintf(stderr, "dbg2       %d speed:         %f\n", inav, speed[inav]);
      fprintf(stderr, "dbg2       %d heading:       %f\n", inav, heading[inav]);
      fprintf(stderr, "dbg2       %d draft:         %f\n", inav, draft[inav]);
      fprintf(stderr, "dbg2       %d roll:          %f\n", inav, roll[inav]);
      fprintf(stderr, "dbg2       %d pitch:         %f\n", inav, pitch[inav]);
      fprintf(stderr, "dbg2       %d heave:         %f\n", inav, heave[inav]);
    }
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_insert_nav(int verbose, void *mbio_ptr, void *store_ptr, int time_i[7], double time_d, double navlon,
                                    double navlat, double speed, double heading, double draft, double roll, double pitch,
                                    double heave, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       time_i[0]:  %d\n", time_i[0]);
    fprintf(stderr, "dbg2       time_i[1]:  %d\n", time_i[1]);
    fprintf(stderr, "dbg2       time_i[2]:  %d\n", time_i[2]);
    fprintf(stderr, "dbg2       time_i[3]:  %d\n", time_i[3]);
    fprintf(stderr, "dbg2       time_i[4]:  %d\n", time_i[4]);
    fprintf(stderr, "dbg2       time_i[5]:  %d\n", time_i[5]);
    fprintf(stderr, "dbg2       time_i[6]:  %d\n", time_i[6]);
    fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
    fprintf(stderr, "dbg2       navlon:     %f\n", navlon);
    fprintf(stderr, "dbg2       navlat:     %f\n", navlat);
    fprintf(stderr, "dbg2       speed:      %f\n", speed);
    fprintf(stderr, "dbg2       heading:    %f\n", heading);
    fprintf(stderr, "dbg2       draft:      %f\n", draft);
    fprintf(stderr, "dbg2       roll:       %f\n", roll);
    fprintf(stderr, "dbg2       pitch:      %f\n", pitch);
    fprintf(stderr, "dbg2       heave:      %f\n", heave);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;
  // struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[0];
  struct mbsys_kmbes_spo *spo = (struct mbsys_kmbes_spo *)&store->spo;
  struct mbsys_kmbes_skm *skm = (struct mbsys_kmbes_skm *)&store->skm;
  struct mbsys_kmbes_cpo *cpo = (struct mbsys_kmbes_cpo *)&store->cpo;
  // struct mbsys_kmbes_xmt *xmt = (struct mbsys_kmbes_xmt *)&store->xmt[0];
  struct mbsys_kmbes_xms *xms = (struct mbsys_kmbes_xms *)&store->xms;

  int status = MB_SUCCESS;

  /* insert data in structure */
  if (store->kind == MB_DATA_DATA) {
    /* The values passed in replace those of the reference sub-ping (imrz==0), which are the ones
        returned by mbsys_kmbes_extract_nav(). The other sub-pings (dual swath etc.) have their own
        distinct time, navigation, heading, speed, sonar depth and attitude, so each of these is
        changed by the same amount as that of the reference sub-ping. Values that are not changed
        are left as they are, so that data passed through unmodified are not altered at all. */
    const double time_d_ref = store->time_d;
    const double navlon_ref = store->xmt[0].xmtPingInfo.longitude;
    const double navlat_ref = store->xmt[0].xmtPingInfo.latitude;
    const double speed_ref = store->xmt[0].xmtPingInfo.speed;
    const double heading_ref = store->mrz[0].pingInfo.headingVessel_deg;
    const double draft_ref = store->mrz[0].pingInfo.txTransducerDepth_m;
    const double roll_ref = store->xmt[0].xmtPingInfo.roll;
    const double pitch_ref = store->xmt[0].xmtPingInfo.pitch;
    const double heave_ref = store->xmt[0].xmtPingInfo.heave;
    if (time_d != time_d_ref) {
      for (int i = 0; i < 7; i++)
        store->time_i[i] = time_i[i];
      store->time_d = time_d;
      xms->header.time_sec = (unsigned int)floor(time_d);
      xms->header.time_nanosec = (unsigned int)((time_d - (double)xms->header.time_sec) * 1.0e9);
      if (store->n_mwc_read > 0)
        mbsys_kmbes_change_wc_time(store, time_d - time_d_ref);
    }

    /* loop over all sub-pings */
    for(int imrz = 0; imrz < store->n_mrz_read; imrz++) {
      struct mbsys_kmbes_mrz *mrz = (struct mbsys_kmbes_mrz *)&store->mrz[imrz];
      struct mbsys_kmbes_xmt *xmt = (struct mbsys_kmbes_xmt *)&store->xmt[imrz];

      if (time_d != time_d_ref) {
        const double mrz_time_d = time_d + (((double)mrz->header.time_sec)
                                            + MBSYS_KMBES_NANO * mrz->header.time_nanosec - time_d_ref);
        mrz->header.time_sec = (unsigned int)floor(mrz_time_d);
        mrz->header.time_nanosec = (unsigned int)((mrz_time_d - (double)mrz->header.time_sec) * 1.0e9);
        xmt->header.time_sec = mrz->header.time_sec;
        xmt->header.time_nanosec = mrz->header.time_nanosec;
      }

      /* The navigation passed in is that of the sonar reference point, so the vessel reference
          point navigation of the #MRZ datagram is displaced from it by the lever arm. The differences
          in longitude and heading between the sub-pings are taken the short way round. */
      if (navlon != navlon_ref || navlat != navlat_ref || heading != heading_ref) {
        double mrz_heading = heading + remainder(mrz->pingInfo.headingVessel_deg - heading_ref, 360.0);
        if (mrz_heading < 0.0)
          mrz_heading += 360.0;
        else if (mrz_heading >= 360.0)
          mrz_heading -= 360.0;
        if (heading != heading_ref) {
          mrz->pingInfo.headingVessel_deg = mrz_heading;
          xmt->xmtPingInfo.heading = mrz_heading;
        }
        xmt->xmtPingInfo.longitude = navlon + remainder(xmt->xmtPingInfo.longitude - navlon_ref, 360.0);
        xmt->xmtPingInfo.latitude = navlat + (xmt->xmtPingInfo.latitude - navlat_ref);
        double dlon;
        double dlat;
        mb_platform_displacement_to_lonlat(xmt->xmtPingInfo.latitude, mrz_heading, xmt->xmtPingInfo.lever_acrosstrack,
                                           xmt->xmtPingInfo.lever_alongtrack, &dlon, &dlat);
        mrz->pingInfo.longitude_deg = xmt->xmtPingInfo.longitude - dlon;
        mrz->pingInfo.latitude_deg = xmt->xmtPingInfo.latitude - dlat;
      }

      if (speed != 3.6 * speed_ref)
        xmt->xmtPingInfo.speed = MAX(0.0, speed / 3.6 + (xmt->xmtPingInfo.speed - speed_ref));

      /* the draft passed in is the depth of the transducer at the time of the ping, as returned by
          mbsys_kmbes_extract_nav(), so the heave is already in it */
      if (draft != draft_ref) {
        const double sensordepth = draft + (mrz->pingInfo.txTransducerDepth_m - draft_ref);
        mrz->pingInfo.txTransducerDepth_m = sensordepth;
        xmt->xmtPingInfo.sensordepth = sensordepth;
      }

      if (roll != roll_ref)
        xmt->xmtPingInfo.roll = roll + (xmt->xmtPingInfo.roll - roll_ref);
      if (pitch != pitch_ref)
        xmt->xmtPingInfo.pitch = pitch + (xmt->xmtPingInfo.pitch - pitch_ref);
      if (heave != heave_ref)
        xmt->xmtPingInfo.heave = heave + (xmt->xmtPingInfo.heave - heave_ref);
    }
  }

  /* insert data in nav structure */
  else if (store->kind == MB_DATA_NAV) {
    double position_time_d;
    mbsys_kmbes_active_position(store_ptr, &position_time_d);
    if (position_time_d != time_d) {
      spo->header.time_sec = (unsigned int)floor(time_d);
      spo->header.time_nanosec = (unsigned int)((time_d - (double)spo->header.time_sec) * 1.0e9);
      spo->sensorData.timeFromSensor_sec = spo->header.time_sec;
      spo->sensorData.timeFromSensor_nanosec = spo->header.time_nanosec;
    }
    for (int i = 0; i < 7; i++)
      store->time_i[i] = time_i[i];
    store->time_d = time_d;

    /* get navigation */
    spo->sensorData.correctedLong_deg = navlon;
    spo->sensorData.correctedLat_deg = navlat;

    /* get heading */
    spo->sensorData.courseOverGround_deg = heading;

    /* get speed  */
    spo->sensorData.speedOverGround_mPerSec = speed / 3.6;
  }

  /* insert data in nav structure */
  else if (store->kind == MB_DATA_NAV1) {
    if (store->time_d != time_d) {
      skm->header.time_sec = (unsigned int)floor(time_d);
      skm->header.time_nanosec = (unsigned int)((time_d - (double)skm->header.time_sec) * 1.0e9);
    }
    for (int i = 0; i < 7; i++)
      store->time_i[i] = time_i[i];
    store->time_d = time_d;

    /* get navigation */
    skm->sample[0].KMdefault.longitude_deg = navlon;
    skm->sample[0].KMdefault.latitude_deg = navlat;

    /* get heading */
    skm->sample[0].KMdefault.heading_deg = heading;

    /* get speed  */
  }

  /* insert data in nav structure */
  else if (store->kind == MB_DATA_NAV2) {
    if (store->time_d != time_d) {
      skm->header.time_sec = (unsigned int)floor(time_d);
      skm->header.time_nanosec = (unsigned int)((time_d - (double)skm->header.time_sec) * 1.0e9);
    }
    for (int i = 0; i < 7; i++)
      store->time_i[i] = time_i[i];
    store->time_d = time_d;

    /* get navigation */
    skm->sample[0].KMdefault.longitude_deg = navlon;
    skm->sample[0].KMdefault.latitude_deg = navlat;

    /* get heading */
    skm->sample[0].KMdefault.heading_deg = heading;

    /* get speed  */
  }

  /* insert data in nav structure */
  else if (store->kind == MB_DATA_NAV3) {
    double position_time_d;
    mbsys_kmbes_active_position(store_ptr, &position_time_d);
    if (position_time_d != time_d) {
      cpo->header.time_sec = (unsigned int)floor(time_d);
      cpo->header.time_nanosec = (unsigned int)((time_d - (double)cpo->header.time_sec) * 1.0e9);
      cpo->sensorData.timeFromSensor_sec = cpo->header.time_sec;
      cpo->sensorData.timeFromSensor_nanosec = cpo->header.time_nanosec;
    }
    for (int i = 0; i < 7; i++)
      store->time_i[i] = time_i[i];
    store->time_d = time_d;

    /* get navigation */
    cpo->sensorData.correctedLong_deg = navlon;
    cpo->sensorData.correctedLat_deg = navlat;

    /* get heading */
    cpo->sensorData.courseOverGround_deg = heading;

    /* get speed  */
    cpo->sensorData.speedOverGround_mPerSec = speed / 3.6;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return value:\n");
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:  %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_extract_svp(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int *nsvp, double *depth,
                                     double *velocity, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;
  struct mbsys_kmbes_svp *svp = (struct mbsys_kmbes_svp *)&store->svp;

  /* get data kind */
  *kind = store->kind;

  int status = MB_SUCCESS;

  /* extract data from structure */
  if (*kind == MB_DATA_VELOCITY_PROFILE) {
      /* get number of depth-velocity pairs */
      *nsvp = svp->numSamples;

      /* get sound velocity profile data */
      for (int i = 0; i < *nsvp; i++) {
          depth[i] = svp->sensorData[i].depth_m;
          velocity[i] = svp->sensorData[i].soundVelocity_mPerSec;
      }

      /* done translating values */
  }

  /* deal with comment */
  else if (*kind == MB_DATA_COMMENT) {
    /* set status */
    *error = MB_ERROR_COMMENT;
    status = MB_FAILURE;
  }

  /* deal with other record type */
  else {
    /* set status */
    *error = MB_ERROR_OTHER;
    status = MB_FAILURE;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:              %d\n", *kind);
    fprintf(stderr, "dbg2       nsvp:              %d\n", *nsvp);
    for (int i = 0; i < *nsvp; i++)
      fprintf(stderr, "dbg2       depth[%d]: %f   velocity[%d]: %f\n", i, depth[i], i, velocity[i]);
    fprintf(stderr, "dbg2       error:             %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:            %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_insert_svp(int verbose, void *mbio_ptr, void *store_ptr, int nsvp, double *depth, double *velocity,
                                    int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       nsvp:       %d\n", nsvp);
    for (int i = 0; i < nsvp; i++)
      fprintf(stderr, "dbg2       depth[%d]: %f   velocity[%d]: %f\n", i, depth[i], i, velocity[i]);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;
  struct mbsys_kmbes_svp *svp = (struct mbsys_kmbes_svp *)&store->svp;

  /* insert data in structure */
  if (store->kind == MB_DATA_VELOCITY_PROFILE) {

      /* get number of depth-velocity pairs */
      svp->numSamples = MIN(nsvp, MBSYS_KMBES_MAX_SVP_POINTS);

      /* get sound velocity profile data */
      for (int i = 0; i < nsvp; i++) {
          svp->sensorData[i].depth_m = depth[i];
          svp->sensorData[i].soundVelocity_mPerSec = velocity[i];
      }
  }

  const int status = MB_SUCCESS;

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return value:\n");
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:  %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
/* Count the beams and the largest number of samples per beam in the #MWC datagrams of the
    current ping - mwc[] slots left over from an earlier ping (a fan missing at the start or
    end of a file) are skipped. Returns false if the record has no water column data. */
static bool mbsys_kmbes_wc_size(const struct mbsys_kmbes_struct *store, int *nbeams, int *nsamples_max) {
  *nbeams = 0;
  *nsamples_max = 0;
  if ((store->kind != MB_DATA_WATER_COLUMN && store->kind != MB_DATA_DATA) || store->n_mwc_read <= 0)
    return false;
  for (int imwc = 0; imwc < store->n_mwc_needed && imwc < MBSYS_KMBES_MAX_NUM_MWC_DGMS; imwc++) {
    const struct mbsys_kmbes_mwc *mwc = &store->mwc[imwc];
    if (mwc->cmnPart.rxFansPerPing == 0 || mwc->cmnPart.pingCnt != store->mwc_pingCnt)
      continue;
    *nbeams += mwc->rxInfo.numBeams;
    for (int i = 0; i < mwc->rxInfo.numBeams; i++) {
      *nsamples_max = MAX(*nsamples_max, mwc->beamData_p[i].numSampleData);
    }
  }
  return (*nbeams > 0);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_extract_wcdimensions(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int *nbeams,
                                     int *nsamples_max, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:     %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
  }

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  /* get data kind */
  *kind = store->kind;

  int status = MB_SUCCESS;

  /* get the dimensions of the water column data of the current ping */
  if (mbsys_kmbes_wc_size(store, nbeams, nsamples_max)) {
    *error = MB_ERROR_NO_ERROR;
  }
  else if (*kind == MB_DATA_COMMENT) {
    status = MB_FAILURE;
    *error = MB_ERROR_COMMENT;
  }
  else {
    status = MB_FAILURE;
    *error = MB_ERROR_OTHER;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:         %d\n", *kind);
    fprintf(stderr, "dbg2       nbeams:       %d\n", *nbeams);
    fprintf(stderr, "dbg2       nsamples_max: %d\n", *nsamples_max);
    fprintf(stderr, "dbg2       error:        %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:       %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_extract_wc(int verbose, void *mbio_ptr, void *store_ptr, int nbeams_alloc, int nsamples_alloc,
                           int *kind, int time_i[7], double *time_d, int *nbeams, int *nsamples_max,
                           int *swath, double *angle_across, double *angle_along, double *sample_interval,
                           double *soundspeed, int *start_sample, int *nsamples, double *detect_sample,
                           float *amplitude, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:        %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:         %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:      %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       nbeams_alloc:   %d\n", nbeams_alloc);
    fprintf(stderr, "dbg2       nsamples_alloc: %d\n", nsamples_alloc);
  }

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  /* get data kind */
  *kind = store->kind;

  int status = MB_SUCCESS;

  /* extract the water column data of the current ping */
  if (mbsys_kmbes_wc_size(store, nbeams, nsamples_max)) {
    /* get time */
    for (int i = 0; i < 7; i++)
      time_i[i] = store->time_i[i];
    *time_d = store->time_d;

    /* the caller's arrays must be large enough */
    if (*nbeams > nbeams_alloc || *nsamples_max > nsamples_alloc) {
      status = MB_FAILURE;
      *error = MB_ERROR_BAD_PARAMETER;
    }
    else {
      int ibeam = 0;
      for (int imwc = 0; imwc < store->n_mwc_needed && imwc < MBSYS_KMBES_MAX_NUM_MWC_DGMS; imwc++) {
        const struct mbsys_kmbes_mwc *mwc = &store->mwc[imwc];
        if (mwc->cmnPart.rxFansPerPing == 0 || mwc->cmnPart.pingCnt != store->mwc_pingCnt)
          continue;
        const double interval = (mwc->rxInfo.sampleFreq_Hz > 0.0) ? 1.0 / mwc->rxInfo.sampleFreq_Hz : 0.0;
        for (int i = 0; i < mwc->rxInfo.numBeams; i++) {
          const struct mbsys_kmbes_mwc_rx_beam_data *beam = &mwc->beamData_p[i];

          /* the along track steering angle is that of the beam's transmit sector */
          double tilt = 0.0;
          bool sector_found = false;
          for (int isector = 0; isector < mwc->txInfo.numTxSectors && !sector_found; isector++) {
            if (mwc->sectorData[isector].txSectorNum == beam->beamTxSectorNum) {
              tilt = mwc->sectorData[isector].tiltAngleReTx_deg;
              sector_found = true;
            }
          }
          if (!sector_found && beam->beamTxSectorNum < mwc->txInfo.numTxSectors)
            tilt = mwc->sectorData[beam->beamTxSectorNum].tiltAngleReTx_deg;

          swath[ibeam] = mwc->cmnPart.swathAlongPosition;
          /* Kongsberg beam pointing angles are positive to port, MB-System acrosstrack is
             positive to starboard */
          angle_across[ibeam] = -beam->beamPointAngReVertical_deg;
          angle_along[ibeam] = tilt;
          sample_interval[ibeam] = interval;
          soundspeed[ibeam] = mwc->rxInfo.soundVelocity_mPerSec;
          start_sample[ibeam] = beam->startRangeSampleNum;
          nsamples[ibeam] = beam->numSampleData;
          detect_sample[ibeam] = beam->detectedRangeInSamplesHighResolution;

          /* amplitudes in 0.5 dB steps include the gain offset (TVGoffset_dB) - return the
             display value without it, in dB */
          float *beam_amplitude = &amplitude[(size_t)ibeam * (size_t)nsamples_alloc];
          for (int k = 0; k < beam->numSampleData; k++) {
            beam_amplitude[k] = (float)(0.5 * beam->sampleAmplitude05dB_p[k] - mwc->rxInfo.TVGoffset_dB);
          }
          ibeam++;
        }
      }
      *error = MB_ERROR_NO_ERROR;
    }
  }
  else if (*kind == MB_DATA_COMMENT) {
    status = MB_FAILURE;
    *error = MB_ERROR_COMMENT;
  }
  else {
    status = MB_FAILURE;
    *error = MB_ERROR_OTHER;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:         %d\n", *kind);
    fprintf(stderr, "dbg2       nbeams:       %d\n", *nbeams);
    fprintf(stderr, "dbg2       nsamples_max: %d\n", *nsamples_max);
  }
  if (verbose >= 2 && status == MB_SUCCESS) {
    fprintf(stderr, "dbg2       time_d:       %f\n", *time_d);
    for (int i = 0; i < *nbeams; i++)
      fprintf(stderr, "dbg2       beam:%d swath:%d angle_across:%f angle_along:%f sample_interval:%g soundspeed:%f "
              "start_sample:%d nsamples:%d detect_sample:%f\n", i, swath[i], angle_across[i], angle_along[i],
              sample_interval[i], soundspeed[i], start_sample[i], nsamples[i], detect_sample[i]);
  }
  if (verbose >= 2) {
    fprintf(stderr, "dbg2       error:        %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:       %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
/* number of soundings of one #MRZ, bounded by the sounding array */
/* Crossover angle of Kongsberg's normal incidence correction (degrees) from the
   runtime parameter text of an #IOP datagram ("Normal incidence corr.: 10.0");
   NAN when no #IOP has been read or the parameter is absent. */
static double mbsys_kmbes_iop_crossover(const struct mbsys_kmbes_iop *iop) {
  const char key[] = "Normal incidence corr.:";
  if (iop->header.numBytesDgm <= MBSYS_KMBES_IOP_VAR_OFFSET)
    return NAN;
  const size_t length = MIN((size_t)(iop->header.numBytesDgm - MBSYS_KMBES_IOP_VAR_OFFSET),
                            (size_t)(MBSYS_KMBES_MAX_IOP_DATALENGTH - 1));
  char text[MBSYS_KMBES_MAX_IOP_DATALENGTH];
  memcpy(text, iop->runtime_txt, length);
  text[length] = '\0';
  const char *found = strstr(text, key);
  double angle;
  if (found == NULL || sscanf(found + strlen(key), "%lf", &angle) != 1 || !(angle > 0.0) || angle >= 90.0)
    return NAN;
  return angle;
}
static int mbsys_kmbes_radiometry_nsoundings(const struct mbsys_kmbes_mrz *mrz) {
  return MIN(mrz->rxInfo.numSoundingsMaxMain + mrz->rxInfo.numExtraDetections,
             MBSYS_KMBES_MAX_NUM_BEAMS + MBSYS_KMBES_MAX_EXTRA_DET);
}
/*--------------------------------------------------------------------*/
/* Backscatter level state and acquisition parameters of the current ping
   (Kongsberg EMdgmFormat Rev J, #MRZ sounding and ping info):
   - reflectivity1_dB (the beam amplitude) = EL - SL - M + TVG + BSoffset, where the
     traditional TVG = 40 log R - 10 log A + 2 alpha R + L (A: flat-bottom insonified
     area, L: Lambert's law and normal incidence suppression) is applied only when
     pingInfo.lambertsLawApplied is set; otherwise reflectivity1_dB carries the
     range law only (no area term; checked against reflectivity2_dB on EM124 and
     EM304 data, December 2026)
   - the seabed image samples (sidescan) carry the gain TVG_dB and are flattened by
     Lambert's law in every file examined; TVG_dB itself holds Lambert's law and the
     normal incidence correction only when lambertsLawApplied is set (fits against
     the flat-seafloor law on EM712, EM2040, EM304 and EM124 data, December 2026),
     which mb_pr_get_bs_levels() takes into account
   - SL (sourceLevelApplied_dB) includes the transmit beam pattern and
     BScalibration_dB; M (receiverSensitivityApplied_dB) the receive beam pattern
   - #MRZ versions before 1 do not record lambertsLawApplied
   Beams are in the order of mbsys_kmbes_extract(): soundings and extra detections of
   each #MRZ of the ping in turn; sectors of later #MRZ are numbered after those of
   the earlier ones. */
int mbsys_kmbes_extract_radiometry(int verbose, void *mbio_ptr, void *store_ptr, int nbeams_alloc, int *kind,
                                   int *nbeams, int *amp_state, int *ss_state, double *bs_normal, double *bs_oblique,
                                   double *crossover_angle, double *range_normal, double *calibration_offset,
                                   double *soundspeed, int *sector, double *frequency, double *pulse_length,
                                   double *absorption, double *source_level, double *receive_sensitivity, double *tvg,
                                   double *ss_mean, double *rx_angle, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:        %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:         %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:      %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       nbeams_alloc:   %d\n", nbeams_alloc);
  }

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  /* get data kind */
  *kind = store->kind;

  int status = MB_SUCCESS;
  *nbeams = 0;
  *amp_state = MB_RADIO_UNKNOWN;
  *ss_state = MB_RADIO_UNKNOWN;

  if (*kind == MB_DATA_DATA) {
    /* count the beams of all #MRZ of the ping */
    const int n_mrz = MIN(store->n_mrz_read, MBSYS_KMBES_MAX_NUM_MRZ_DGMS);
    for (int imrz = 0; imrz < n_mrz; imrz++)
      *nbeams += mbsys_kmbes_radiometry_nsoundings(&store->mrz[imrz]);

    /* the caller's arrays must be large enough */
    if (*nbeams > nbeams_alloc) {
      status = MB_FAILURE;
      *error = MB_ERROR_BAD_PARAMETER;
    }
    else {
      const struct mbsys_kmbes_mrz *mrz0 = &store->mrz[0];

      /* calibration: installation offset or calibration file values applied */
      bool calibrated = mrz0->header.dgmVersion >= 1 && mrz0->pingInfo.bsCorrectionOffset_dB != 0.0;
      for (int imrz = 0; imrz < n_mrz && !calibrated; imrz++) {
        const struct mbsys_kmbes_mrz *mrz = &store->mrz[imrz];
        for (int i = 0; i < mbsys_kmbes_radiometry_nsoundings(mrz) && !calibrated; i++)
          if (mrz->sounding[i].BScalibration_dB != 0.0)
            calibrated = true;
      }

      /* level states */
      const int common = MB_RADIO_SOURCE_LEVEL | MB_RADIO_RX_SENSITIVITY | MB_RADIO_RANGE_LOSS
                         | (calibrated ? MB_RADIO_CALIBRATION : 0);
      *ss_state = common | MB_RADIO_AREA_FLAT | MB_RADIO_ANGLE_MODEL;
      if (mrz0->header.dgmVersion < 1)
        *amp_state = common | MB_RADIO_UNKNOWN;
      else if (mrz0->pingInfo.lambertsLawApplied)
        *amp_state = common | MB_RADIO_AREA_FLAT | MB_RADIO_ANGLE_MODEL;
      else
        *amp_state = common;

      /* states set by MB-System processing (#XMT version 2) replace those of the sonar */
      const int amp_state_xmt = store->xmt[0].xmtPingInfo.bsAmpState | (store->xmt[0].xmtPingInfo.bsAmpStateHigh << 8);
      const int ss_state_xmt = store->xmt[0].xmtPingInfo.bsSsState | (store->xmt[0].xmtPingInfo.bsSsStateHigh << 8);
      if (amp_state_xmt != 0)
        *amp_state = amp_state_xmt;
      if (ss_state_xmt != 0)
        *ss_state = ss_state_xmt;

      /* the amplitudes were reduced before but the sidescan was not, or was made anew since: its
         reduction has to know that TVG_dB holds the angle model */
      if (mrz0->header.dgmVersion >= 1 && mrz0->pingInfo.lambertsLawApplied && !(*amp_state & MB_RADIO_ANGLE_MODEL)
          && !(*ss_state & MB_RADIO_AREA_TRUE))
        *amp_state |= MB_RADIO_GAIN_MODEL;

      /* Kongsberg angular response model: the crossover angle is the runtime parameter "Normal
         incidence corr." of the latest #IOP; the range to normal incidence is not recorded */
      *crossover_angle = mbsys_kmbes_iop_crossover(&store->iop);
      *range_normal = NAN;
      *calibration_offset = mrz0->header.dgmVersion >= 1 ? mrz0->pingInfo.bsCorrectionOffset_dB : NAN;
      *soundspeed = mbsys_kmbes_sonar_soundspeed(store, &mrz0->pingInfo);

      /* per beam values */
      int ibeam = 0;
      int sector_base = 0;
      for (int imrz = 0; imrz < n_mrz; imrz++) {
        const struct mbsys_kmbes_mrz *mrz = &store->mrz[imrz];
        const int nsectors = MIN(mrz->pingInfo.numTxSectors, MBSYS_KMBES_MAX_NUM_TX_PULSES);
        int nsamples = 0;
        for (int i = 0; i < mbsys_kmbes_radiometry_nsoundings(mrz); i++) {
          const struct mbsys_kmbes_mrz_sounding *sounding = &mrz->sounding[i];
          /* each swath has its own levels of the angular response model */
          bs_normal[ibeam] = mrz->rxInfo.BSnormal_dB;
          bs_oblique[ibeam] = mrz->rxInfo.BSoblique_dB;
          int isector = -1;
          for (int j = 0; j < nsectors && isector < 0; j++)
            if (mrz->sectorInfo[j].txSectorNumb == sounding->txSectorNumb)
              isector = j;
          if (isector >= 0) {
            const struct mbsys_kmbes_mrz_tx_sector_info *sectorInfo = &mrz->sectorInfo[isector];
            sector[ibeam] = sector_base + sounding->txSectorNumb;
            frequency[ibeam] = sectorInfo->centreFreq_Hz;
            pulse_length[ibeam] = (mrz->header.dgmVersion >= 1 && sectorInfo->effectiveSignalLength_sec > 0.0)
                                    ? sectorInfo->effectiveSignalLength_sec
                                    : sectorInfo->totalSignalLength_sec;
          }
          else {
            sector[ibeam] = -1;
            frequency[ibeam] = NAN;
            pulse_length[ibeam] = NAN;
          }
          absorption[ibeam] = sounding->meanAbsCoeff_dBPerkm;
          source_level[ibeam] = sounding->sourceLevelApplied_dB;
          receive_sensitivity[ibeam] = sounding->receiverSensitivityApplied_dB;
          tvg[ibeam] = sounding->TVG_dB;
          rx_angle[ibeam] = sounding->beamAngleReRx_deg;

          /* mean of the sounding's seabed image samples (0.1 dB), in dB as Kongsberg
             averages them for reflectivity1_dB; the samples of all soundings are stored
             in sequence, usable or not */
          double sum = 0.0;
          int nsum = 0;
          for (int k = nsamples; k < nsamples + sounding->SInumSamples && k < MBSYS_KMBES_MAX_SIDESCAN_SAMP; k++) {
            if (mrz->SIsample_desidB[k] > -32767) {
              sum += 0.1 * mrz->SIsample_desidB[k];
              nsum++;
            }
          }
          ss_mean[ibeam] = nsum > 0 ? sum / nsum : NAN;
          nsamples += sounding->SInumSamples;
          ibeam++;
        }
        sector_base += mrz->pingInfo.numTxSectors;
      }
      *error = MB_ERROR_NO_ERROR;
    }
  }
  else if (*kind == MB_DATA_COMMENT) {
    status = MB_FAILURE;
    *error = MB_ERROR_COMMENT;
  }
  else {
    status = MB_FAILURE;
    *error = MB_ERROR_OTHER;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       kind:               %d\n", *kind);
    fprintf(stderr, "dbg2       nbeams:             %d\n", *nbeams);
    fprintf(stderr, "dbg2       amp_state:          0x%x\n", *amp_state);
    fprintf(stderr, "dbg2       ss_state:           0x%x\n", *ss_state);
  }
  if (verbose >= 2 && status == MB_SUCCESS) {
    fprintf(stderr, "dbg2       calibration_offset: %f\n", *calibration_offset);
    for (int i = 0; i < *nbeams; i++)
      fprintf(stderr, "dbg2       beam:%d bs_normal:%f bs_oblique:%f sector:%d frequency:%f pulse_length:%g absorption:%f "
              "source_level:%f receive_sensitivity:%f tvg:%f ss_mean:%f rx_angle:%f\n", i, bs_normal[i], bs_oblique[i],
              sector[i], frequency[i], pulse_length[i], absorption[i], source_level[i], receive_sensitivity[i], tvg[i],
              ss_mean[i], rx_angle[i]);
  }
  if (verbose >= 2) {
    fprintf(stderr, "dbg2       error:              %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:             %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
/* Record the backscatter level states set by MB-System processing in the #XMT
   datagrams of the ping (version 2 fields; 0 = as recorded by the sonar). */
int mbsys_kmbes_insert_radiometry(int verbose, void *mbio_ptr, void *store_ptr, int amp_state, int ss_state, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:        %d\n", verbose);
    fprintf(stderr, "dbg2       mb_ptr:         %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:      %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       amp_state:      0x%x\n", amp_state);
    fprintf(stderr, "dbg2       ss_state:       0x%x\n", ss_state);
  }

  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  int status = MB_SUCCESS;
  if (store->kind == MB_DATA_DATA) {
    /* known from the sonar's datagram, see mbsys_kmbes_extract_radiometry() */
    amp_state &= ~MB_RADIO_GAIN_MODEL;

    const int n_mrz = MIN(store->n_mrz_read, MBSYS_KMBES_MAX_NUM_MRZ_DGMS);
    for (int imrz = 0; imrz < n_mrz; imrz++) {
      store->xmt[imrz].xmtPingInfo.bsAmpState = (mb_u_char)(amp_state & 0xff);
      store->xmt[imrz].xmtPingInfo.bsSsState = (mb_u_char)(ss_state & 0xff);
      store->xmt[imrz].xmtPingInfo.bsAmpStateHigh = (mb_u_char)((amp_state >> 8) & 0xff);
      store->xmt[imrz].xmtPingInfo.bsSsStateHigh = (mb_u_char)((ss_state >> 8) & 0xff);
    }
    *error = MB_ERROR_NO_ERROR;
  }
  else {
    status = MB_FAILURE;
    *error = MB_ERROR_OTHER;
  }

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       error:          %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:         %d\n", status);
  }

  return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_copy(int verbose, void *mbio_ptr, void *store_ptr, void *copy_ptr, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
    fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       copy_ptr:   %p\n", (void *)copy_ptr);
  }

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointers */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;
  struct mbsys_kmbes_struct *copy = (struct mbsys_kmbes_struct *)copy_ptr;

  /* copy the data - for many formats memory must be allocated and
      sub-structures copied separately */
  //*copy = *store;
  copy->kind = store->kind;
  copy->time_d = store->time_d;
  for (int i = 0; i < 7; i++) {
    copy->time_i[i] = store->time_i[i];
  }
  copy->num_soundings = store->num_soundings;
  copy->num_backscatter_samples = store->num_backscatter_samples;
  copy->num_pixels = store->num_pixels;
  copy->spo = store->spo;
  copy->spe = store->spe;
  copy->spd = store->spd;
  copy->skm = store->skm;
  copy->svp = store->svp;
  copy->svt = store->svt;
  copy->scl = store->scl;
  copy->sde = store->sde;
  copy->shi = store->shi;
  copy->sha = store->sha;
  copy->ping_returned = store->ping_returned;
  copy->n_mrz_read = store->n_mrz_read;
  copy->n_mrz_needed = store->n_mrz_needed;
  for (int i = 0; i < MBSYS_KMBES_MAX_NUM_MRZ_DGMS; i++) {
    copy->mrz[i] = store->mrz[i];
    copy->xmt[i] = store->xmt[i];
  }
  copy->xms = store->xms;
  copy->n_mwc_read = store->n_mwc_read;
  copy->n_mwc_needed = store->n_mwc_needed;
  copy->mwc_pingCnt = store->mwc_pingCnt;

  int status = MB_SUCCESS;

  for (int i = 0; i < MBSYS_KMBES_MAX_NUM_MWC_DGMS; i++) {
    struct mbsys_kmbes_mwc *copy_mwc = &copy->mwc[i];
    struct mbsys_kmbes_mwc *store_mwc = &store->mwc[i];

    copy_mwc->header = store_mwc->header;
    copy_mwc->partition = store_mwc->partition;
    copy_mwc->cmnPart = store_mwc->cmnPart;
    copy_mwc->txInfo = store_mwc->txInfo;
    for (int j = 0; j < MBSYS_KMBES_MAX_NUM_TX_PULSES; j++) {
      copy_mwc->sectorData[j] = store_mwc->sectorData[j];
    }
    copy_mwc->rxInfo = store_mwc->rxInfo;

    size_t alloc_size = (size_t)(store_mwc->rxInfo.numBeams * sizeof(struct mbsys_kmbes_mwc_rx_beam_data));
    if (copy_mwc->beamData_p_alloc_size < alloc_size || copy_mwc->beamData_p == NULL) {
      status = mb_reallocd(verbose, __FILE__, __LINE__, alloc_size,
                            (void **)&(copy_mwc->beamData_p), error);
      if (status == MB_SUCCESS) {
        /* zero only the newly allocated bytes, keeping the sample arrays of existing beams */
        memset((char *)copy_mwc->beamData_p + copy_mwc->beamData_p_alloc_size,
                0, alloc_size - copy_mwc->beamData_p_alloc_size);
        copy_mwc->beamData_p_alloc_size = alloc_size;
      } else {
        copy_mwc->beamData_p_alloc_size = 0;
      }
    }
    if (status == MB_SUCCESS) {
      for (int j = 0; j < store_mwc->rxInfo.numBeams; j++) {
        struct mbsys_kmbes_mwc_rx_beam_data *copy_beamData_p = &copy_mwc->beamData_p[j];
        struct mbsys_kmbes_mwc_rx_beam_data *store_beamData_p = &store_mwc->beamData_p[j];

        copy_beamData_p->beamPointAngReVertical_deg = store_beamData_p->beamPointAngReVertical_deg;
        copy_beamData_p->startRangeSampleNum = store_beamData_p->startRangeSampleNum;
        copy_beamData_p->detectedRangeInSamples = store_beamData_p->detectedRangeInSamples;
        copy_beamData_p->beamTxSectorNum = store_beamData_p->beamTxSectorNum;
        copy_beamData_p->numSampleData = store_beamData_p->numSampleData;
        copy_beamData_p->detectedRangeInSamplesHighResolution = store_beamData_p->detectedRangeInSamplesHighResolution;

        alloc_size = (size_t)(store_beamData_p->numSampleData);
        if (copy_beamData_p->sampleAmplitude05dB_p_alloc_size < alloc_size) {
          alloc_size = (1 + (int)(alloc_size / 1024)) * 1024;
          status = mb_reallocd(verbose, __FILE__, __LINE__, alloc_size,
                              (void **)&(copy_beamData_p->sampleAmplitude05dB_p), error);
          if (status == MB_SUCCESS) {
            copy_beamData_p->sampleAmplitude05dB_p_alloc_size = alloc_size;
          } else {
            copy_beamData_p->sampleAmplitude05dB_p_alloc_size = 0;
          }
        }
        if (status == MB_SUCCESS) {
          memcpy(copy_beamData_p->sampleAmplitude05dB_p, store_beamData_p->sampleAmplitude05dB_p,
                  (size_t)(store_beamData_p->numSampleData));
          memset(&copy_beamData_p->sampleAmplitude05dB_p[(size_t)(store_beamData_p->numSampleData)],
                0, copy_beamData_p->sampleAmplitude05dB_p_alloc_size - (size_t)(store_beamData_p->numSampleData));
        }

        if (status == MB_SUCCESS && store_mwc->rxInfo.phaseFlag == 1) {
          alloc_size = (size_t)(store_beamData_p->numSampleData);
          if (copy_beamData_p->samplePhase8bit_alloc_size < alloc_size) {
            alloc_size = (1 + (int)(alloc_size / 1024)) * 1024;
            status = mb_reallocd(verbose, __FILE__, __LINE__, alloc_size,
                                (void **)&(copy_beamData_p->samplePhase8bit), error);
            if (status == MB_SUCCESS) {
              copy_beamData_p->samplePhase8bit_alloc_size = alloc_size;
            } else {
              copy_beamData_p->samplePhase8bit_alloc_size = 0;
            }
          }
          if (status == MB_SUCCESS) {
            memcpy(copy_beamData_p->samplePhase8bit, store_beamData_p->samplePhase8bit,
                    copy_beamData_p->numSampleData);
            memset(&copy_beamData_p->samplePhase8bit[(size_t)(store_beamData_p->numSampleData)],
                0, copy_beamData_p->samplePhase8bit_alloc_size - (size_t)(store_beamData_p->numSampleData));
          }
        }

        if (status == MB_SUCCESS && store_mwc->rxInfo.phaseFlag == 2) {
          alloc_size = (size_t)(2 * store_beamData_p->numSampleData);
          if (copy_beamData_p->samplePhase16bit_alloc_size < alloc_size) {
            alloc_size = (1 + (int)(alloc_size / 1024)) * 1024;
            status = mb_reallocd(verbose, __FILE__, __LINE__, alloc_size,
                                (void **)&(copy_beamData_p->samplePhase16bit), error);
            if (status == MB_SUCCESS) {
              copy_beamData_p->samplePhase16bit_alloc_size = alloc_size;
            } else {
              copy_beamData_p->samplePhase16bit_alloc_size = 0;
            }
          }
          if (status == MB_SUCCESS) {
            memcpy(copy_beamData_p->samplePhase16bit, store_beamData_p->samplePhase16bit,
                    (size_t)(2 * store_beamData_p->numSampleData));
            memset(&copy_beamData_p->samplePhase16bit[(size_t)(store_beamData_p->numSampleData)],
                0, copy_beamData_p->samplePhase16bit_alloc_size - (size_t)(2 * store_beamData_p->numSampleData));
          }
        }
      }
    }
  }

  /* the bytes of the #MSC datagram have their own memory in each structure */
  copy->msc_read = false;
  copy->msc.header = store->msc.header;
  copy->msc.num_rawbytes = 0;
  if (status == MB_SUCCESS && store->msc.rawbytes != NULL && store->msc.num_rawbytes > 0) {
    if (copy->msc.num_rawbytes_alloc < store->msc.num_rawbytes) {
      status = mb_reallocd(verbose, __FILE__, __LINE__, store->msc.num_rawbytes, (void **)&copy->msc.rawbytes, error);
      copy->msc.num_rawbytes_alloc = status == MB_SUCCESS ? store->msc.num_rawbytes : 0;
    }
    if (status == MB_SUCCESS) {
      memcpy(copy->msc.rawbytes, store->msc.rawbytes, store->msc.num_rawbytes);
      copy->msc.num_rawbytes = store->msc.num_rawbytes;
      copy->msc_read = store->msc_read;
    }
  }
  copy->cpo = store->cpo;
  copy->che = store->che;
  copy->iip = store->iip;
  copy->active_attitude_system = store->active_attitude_system;
  copy->iop = store->iop;
  copy->ibe = store->ibe;
  copy->ibr = store->ibr;
  copy->ibs = store->ibs;
  copy->fcf = store->fcf;
  copy->xmb = store->xmb;
  copy->mbsystem_beamflags = store->mbsystem_beamflags;
  copy->sonar_soundspeed = store->sonar_soundspeed;
  copy->xmc = store->xmc;
  copy->unknown = store->unknown;

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return values:\n");
    fprintf(stderr, "dbg2       error:      %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:     %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
/* Gets the numbers of seabed image samples of a sounding to port and to starboard of its centre
   sample. The samples are stored in order of time, so from the inside to the outside of the swath. */
static void mbsys_kmbes_ss_samples(const struct mbsys_kmbes_mrz_sounding *sounding, int *nport, int *nstarboard) {
  const int nbefore = MAX(sounding->SIcentreSample - 1, 0);
  const int nafter = MAX(sounding->SInumSamples - sounding->SIcentreSample, 0);
  *nport = sounding->y_reRefPoint_m < 0.0 ? nafter : nbefore;
  *nstarboard = sounding->y_reRefPoint_m < 0.0 ? nbefore : nafter;
}
/*--------------------------------------------------------------------*/
/* Gets the acrosstrack distance between the seabed image samples of a sounding, to port and to
   starboard of its centre sample. The samples of a swath follow one another along the seafloor, so
   those between the centre samples of two usable soundings share the distance between the two. Their
   number is the difference of the travel times times the sample rate, or, where the travel times
   are nearly equal (near nadir), the number of samples that the two soundings have on this way. */
static void mbsys_kmbes_ss_spacing(const struct mbsys_kmbes_mrz *mrz, double soundspeed, int isounding,
                                   double *spacing_port, double *spacing_starboard) {
  const struct mbsys_kmbes_mrz_sounding *sounding = &mrz->sounding[isounding];
  int nsamples[2];
  mbsys_kmbes_ss_samples(sounding, &nsamples[0], &nsamples[1]);

  /* get the spacing towards the next usable main sounding on each side - extra detections do not
     lie on the line of the main soundings */
  const int nmain = isounding < mrz->rxInfo.numSoundingsMaxMain ? mrz->rxInfo.numSoundingsMaxMain : 0;
  double spacing[2] = {-1.0, -1.0};
  bool gap[2] = {false, false};
  for (int iside = 0; iside < 2; iside++) {
    const int step = iside == 0 ? -1 : 1;
    int j = isounding + step;
    while (j >= 0 && j < nmain && !mb_beam_ok(mrz->sounding[j].beamflag))
      j += step;
    if (j >= 0 && j < nmain) {
      const struct mbsys_kmbes_mrz_sounding *neighbor = &mrz->sounding[j];
      int nsamples_neighbor[2];
      mbsys_kmbes_ss_samples(neighbor, &nsamples_neighbor[0], &nsamples_neighbor[1]);
      const double nsamples_time = fabs(neighbor->twoWayTravelTime_sec - sounding->twoWayTravelTime_sec) * mrz->rxInfo.seabedImageSampleRate;
      const int nsamples_stored = nsamples[iside] + nsamples_neighbor[1 - iside];
      spacing[iside] = fabs(neighbor->y_reRefPoint_m - sounding->y_reRefPoint_m) / MAX(nsamples_time, MAX(nsamples_stored, 1));
      gap[iside] = j != isounding + step;
    }
  }

  /* the outermost soundings have no neighbor on one side - use the spacing on a flat seafloor
     there, or that of the other side if it is smaller. Do so also next to flagged soundings: the
     mean spacing over the gap says little about the samples at its edge, above all if nadir lies in it */
  double spacing_use[2] = {MAX(spacing[0], 0.0), MAX(spacing[1], 0.0)};
  for (int iside = 0; iside < 2; iside++) {
    if ((spacing[iside] < 0.0 || gap[iside]) && nsamples[iside] > 0 && mrz->rxInfo.seabedImageSampleRate > 0.0) {
      const double acrosstrack = fabs(sounding->y_reRefPoint_m);
      const double depth = sounding->z_reRefPoint_m;
      const bool outward = (sounding->y_reRefPoint_m < 0.0) == (iside == 0);
      const double range = sqrt(acrosstrack * acrosstrack + depth * depth)
          + (outward ? nsamples[iside] : -nsamples[iside]) * 0.5 * soundspeed / mrz->rxInfo.seabedImageSampleRate;
      const double acrosstrack_end = range > fabs(depth) ? sqrt(range * range - depth * depth) : 0.0;
      spacing_use[iside] = fabs(acrosstrack_end - acrosstrack) / nsamples[iside];
      const double spacing_other = spacing[gap[iside] ? iside : 1 - iside];
      if (spacing_other >= 0.0)
        spacing_use[iside] = MIN(spacing_use[iside], spacing_other);
    }
  }
  *spacing_port = spacing_use[0];
  *spacing_starboard = spacing_use[1];
}
/*--------------------------------------------------------------------*/
/* Gets the position of a sounding for the sidescan. The distances of a sounding are relative to the
   position and heading of its own swath, but the sidescan of all swaths is returned with those of
   the first one: convert them, as mbsys_kmbes_extract() does for the soundings. */
static void mbsys_kmbes_ss_position(const struct mbsys_kmbes_struct *store, int imrz, int isounding, double *acrosstrack, double *alongtrack) {
  const struct mbsys_kmbes_mrz *mrz = &store->mrz[imrz];
  *acrosstrack = mrz->sounding[isounding].y_reRefPoint_m;
  *alongtrack = mrz->sounding[isounding].x_reRefPoint_m;
  if (imrz > 0) {
    const struct mbsys_kmbes_xmt *xmt0 = &store->xmt[0];
    const struct mbsys_kmbes_xmt *xmt = &store->xmt[imrz];
    mbsys_kmbes_reproject_beam_to_reference(
        xmt->xmtPingInfo.longitude, xmt->xmtPingInfo.latitude, mrz->pingInfo.headingVessel_deg,
        xmt0->xmtPingInfo.longitude, xmt0->xmtPingInfo.latitude, xmt0->xmtPingInfo.heading,
        *acrosstrack - xmt->xmtPingInfo.lever_acrosstrack,
        *alongtrack - xmt->xmtPingInfo.lever_alongtrack, acrosstrack, alongtrack);
    *acrosstrack += xmt->xmtPingInfo.lever_acrosstrack;
    *alongtrack += xmt->xmtPingInfo.lever_alongtrack;
  }
}
/*--------------------------------------------------------------------*/
int mbsys_kmbes_makess(
    int verbose, void *mbio_ptr, void *store_ptr,
    int pixel_size_set,  // TODO(schwehr): bool
    double *pixel_size,
    int swath_width_set, // TODO(schwehr): bool
    double *swath_width, int pixel_int, int *error) {
  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
    fprintf(stderr, "dbg2  Input arguments:\n");
    fprintf(stderr, "dbg2       verbose:         %d\n", verbose);
    fprintf(stderr, "dbg2       mbio_ptr:        %p\n", (void *)mbio_ptr);
    fprintf(stderr, "dbg2       store_ptr:       %p\n", (void *)store_ptr);
    fprintf(stderr, "dbg2       pixel_size_set:  %d\n", pixel_size_set);
    fprintf(stderr, "dbg2       pixel_size:      %f\n", *pixel_size);
    fprintf(stderr, "dbg2       swath_width_set: %d\n", swath_width_set);
    fprintf(stderr, "dbg2       swath_width:     %f\n", *swath_width);
    fprintf(stderr, "dbg2       pixel_int:       %d\n", pixel_int);
  }

  double ss[MBSYS_KMBES_MAX_PIXELS];
  int ss_cnt[MBSYS_KMBES_MAX_PIXELS];
  double ssalongtrack[MBSYS_KMBES_MAX_PIXELS];
  int nsoundings, nsamples;
  double median_altitude;
  double pixel_size_calc;
  const int pixel_int_use = pixel_int + 1;
  int first, last, k1, kc, k2;
  double dx1, dx2, xx;

  /* get mbio descriptor */
  // struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

  /* get data structure pointer */
  struct mbsys_kmbes_struct *store = (struct mbsys_kmbes_struct *)store_ptr;

  /* insert data in structure */
	if (store->kind == MB_DATA_DATA) {
		/* the new sidescan is at the level of the seabed image samples, whatever MB-System
		   processing did to the one it replaces: clear the sidescan state */
		for (int imrz = 0; imrz < MIN(store->n_mrz_read, MBSYS_KMBES_MAX_NUM_MRZ_DGMS); imrz++) {
				store->xmt[imrz].xmtPingInfo.bsSsState = 0;
				store->xmt[imrz].xmtPingInfo.bsSsStateHigh = 0;
		}

		/* get number of swaths */
		const int num_swaths = (store->n_mrz_read > 0)
													 ? store->mrz[0].cmnPart.swathsPerPing
													 : 1;
		const int pixels_per_swath = MBSYS_KMBES_MAX_PIXELS / num_swaths;
		
		/* initialize per-swath sidescan binning arrays */
		double ss[MBSYS_KMBES_MAX_PIXELS];
		int ss_cnt[MBSYS_KMBES_MAX_PIXELS];
		double ssalongtrack[MBSYS_KMBES_MAX_PIXELS];
		for (int i = 0; i < MBSYS_KMBES_MAX_PIXELS; i++) {
				ss[i] = 0.0;
				ss_cnt[i] = 0;
				ssalongtrack[i] = 0.0;
		}
		
		/* get median altitude across all sub-pings for pixel size calculation, and the distance
		   of the outermost seabed image sample */
		if (!pixel_size_set) {
				double sample_max = 0.0;
				int nbathsort = 0;
				size_t nbathsort_max = 0;
				for (int imrz = 0; imrz < store->n_mrz_read; imrz++)
						nbathsort_max += store->mrz[imrz].rxInfo.numSoundingsMaxMain + store->mrz[imrz].rxInfo.numExtraDetections;
				double *bathsort = NULL;
				if (nbathsort_max > 0
						&& mb_mallocd(verbose, __FILE__, __LINE__, nbathsort_max * sizeof(double), (void **)&bathsort, error) != MB_SUCCESS)
						return (MB_FAILURE);
				for (int imrz = 0; imrz < store->n_mrz_read; imrz++) {
						struct mbsys_kmbes_mrz *mrz = &store->mrz[imrz];
						const double soundspeed = mbsys_kmbes_sonar_soundspeed(store, &mrz->pingInfo);
						for (int i = 0; i < (mrz->rxInfo.numSoundingsMaxMain + mrz->rxInfo.numExtraDetections); i++) {
								if (mb_beam_ok(mrz->sounding[i].beamflag)) {
										bathsort[nbathsort++] = mrz->sounding[i].z_reRefPoint_m;
										double acrosstrack, alongtrack, spacing_port, spacing_starboard;
										int nport, nstarboard;
										mbsys_kmbes_ss_position(store, imrz, i, &acrosstrack, &alongtrack);
										mbsys_kmbes_ss_spacing(mrz, soundspeed, i, &spacing_port, &spacing_starboard);
										mbsys_kmbes_ss_samples(&mrz->sounding[i], &nport, &nstarboard);
										sample_max = MAX(sample_max, MAX(nport * spacing_port - acrosstrack,
																			acrosstrack + nstarboard * spacing_starboard));
								}
						}
				}
				/* a ping without valid soundings keeps the pixel size of the ping before */
				if (nbathsort > 0) {
						qsort((char *)bathsort, nbathsort, sizeof(double), (void *)mb_double_compare);
						double median_altitude = bathsort[nbathsort / 2];
						double pixel_size_calc = 2 * tan(DTR * (*swath_width)) * median_altitude / pixels_per_swath;
						/* if the swath width is not set the pixels reach to the outermost sample - from the
						   sector edge and the median altitude the strip is too narrow on slopes */
						if (!swath_width_set) {
								*swath_width = RTD * atan2(sample_max, median_altitude);
								pixel_size_calc = sample_max / (pixels_per_swath / 2 - 1);
						}
						pixel_size_calc = MAX(pixel_size_calc, median_altitude * tan(DTR * 0.1));
						/* the strip gets wider at once, so that no sample is lost, but narrower slowly */
						(*pixel_size) = MAX(0.95 * (*pixel_size), pixel_size_calc);
				}
				if (bathsort != NULL)
						mb_freed(verbose, __FILE__, __LINE__, (void **)&bathsort, error);
		}
		
		/* loop over all sub-ping MRZ datagrams, binning into per-swath pixel strips */
		for (int imrz = 0; imrz < store->n_mrz_read; imrz++) {
				struct mbsys_kmbes_mrz *mrz = &store->mrz[imrz];
		
				/* determine which strip this swath maps to:
				 * swathAlongPosition 0 = aft = first strip (pixel offset 0)
				 * swathAlongPosition 1 = forward = second strip (pixel offset pixels_per_swath) */
				const int swath_index = mrz->cmnPart.swathAlongPosition;
				const int pixel_offset = swath_index * pixels_per_swath;
				const int center_pixel = pixel_offset + pixels_per_swath / 2;
		
				int nsoundings = mrz->rxInfo.numSoundingsMaxMain + mrz->rxInfo.numExtraDetections;
				int nsamples = 0;
				const double soundspeed = mbsys_kmbes_sonar_soundspeed(store, &mrz->pingInfo);
				for (int i = 0; i < nsoundings; i++) {
						if (mb_beam_ok(mrz->sounding[i].beamflag)) {
								int k1 = nsamples;
								int kc = k1 + mrz->sounding[i].SIcentreSample - 1;
								int k2 = k1 + mrz->sounding[i].SInumSamples - 1;
		
								double acrosstrack, alongtrack, spacing_port, spacing_starboard;
								mbsys_kmbes_ss_position(store, imrz, i, &acrosstrack, &alongtrack);
								mbsys_kmbes_ss_spacing(mrz, soundspeed, i, &spacing_port, &spacing_starboard);
		
								/* the samples are stored from the inside to the outside of the swath */
								const int outward = mrz->sounding[i].y_reRefPoint_m < 0.0 ? -1 : 1;
								for (int k = k1; k <= k2; k++) {
										const int n = outward * (k - kc);
										const double xx = acrosstrack + n * (n < 0 ? spacing_port : spacing_starboard);
										const int kk = center_pixel + (int)floor(xx / (*pixel_size) + 0.5);
										if (kk >= pixel_offset && kk < pixel_offset + pixels_per_swath
														&& mrz->SIsample_desidB[k] > -32767) {
												ss[kk] += 0.1 * (float)(mrz->SIsample_desidB[k]);
												ssalongtrack[kk] += alongtrack;
												ss_cnt[kk]++;
										}
								}
						}
						/* seabed image samples of all soundings are stored in sequence, usable or not */
						nsamples += mrz->sounding[i].SInumSamples;
				}
		}
		
		/* average, find bounds, and interpolate — do this per swath strip */
		int first = MBSYS_KMBES_MAX_PIXELS;
		int last = -1;
		for (int k = 0; k < MBSYS_KMBES_MAX_PIXELS; k++) {
				if (ss_cnt[k] > 0) {
						ss[k] /= ss_cnt[k];
						ssalongtrack[k] /= ss_cnt[k];
						first = MIN(first, k);
						last = k;
				} else {
						ss[k] = MB_SIDESCAN_NULL;
				}
		}
		
		/* interpolate within each swath strip only — do not interpolate across the boundary */
		for (int iswath = 0; iswath < num_swaths; iswath++) {
				int strip_start = iswath * pixels_per_swath;
				int strip_end   = strip_start + pixels_per_swath - 1;
		
				/* find first and last valid pixel in this strip */
				int sfirst = strip_end + 1, slast = strip_start - 1;
				for (int k = strip_start; k <= strip_end; k++) {
						if (ss_cnt[k] > 0) { sfirst = MIN(sfirst, k); slast = k; }
				}
		
				int k1 = sfirst, k2 = sfirst;
				for (int k = sfirst + 1; k < slast; k++) {
						if (ss_cnt[k] <= 0) {
								if (k2 <= k) {
										k2 = k + 1;
										while (ss_cnt[k2] <= 0 && k2 < slast) k2++;
								}
								if (k2 - k1 <= pixel_int_use) {
										ss[k] = ss[k1] + (ss[k2] - ss[k1]) * ((double)(k - k1)) / ((double)(k2 - k1));
										ssalongtrack[k] = ssalongtrack[k1]
												+ (ssalongtrack[k2] - ssalongtrack[k1])
												* ((double)(k - k1)) / ((double)(k2 - k1));
								}
						} else {
								k1 = k;
						}
				}
		}
		
		/* insert pseudosidescan into XMS datagram */
		store->num_pixels = MBSYS_KMBES_MAX_PIXELS;
		struct mbsys_kmbes_mrz *mrz0 = &store->mrz[0];
		struct mbsys_kmbes_xms *xms_out = &store->xms;
		xms_out->header = mrz0->header;
		xms_out->header.numBytesDgm = MBSYS_KMBES_HEADER_SIZE + 8 * MBSYS_KMBES_MAX_PIXELS + 48;
		strncpy((char *)xms_out->header.dgmType, "#XMS", 4);
		xms_out->pingCnt = mrz0->cmnPart.pingCnt;
		xms_out->spare = 0;
		xms_out->pixel_size = *pixel_size;
		xms_out->pixels_ss = MBSYS_KMBES_MAX_PIXELS;
		xms_out->num_swaths = num_swaths;   /* NEW field */
		memset((char *)xms_out->unused, 0, 28);
		for (int k = 0; k < MBSYS_KMBES_MAX_PIXELS; k++) {
			xms_out->ss[k] = ss[k];
			xms_out->ss_alongtrack[k] = ssalongtrack[k];
		}

		if (verbose >= 4) {
			fprintf(stderr, "\ndbg5  Values calculated in MBIO function <%s>\n", __func__);
			fprintf(stderr, "dbg4  xms->header.numBytesDgm:          %d\n", xms_out->header.numBytesDgm);
			fprintf(stderr, "dbg4  xms->header.dgmType:              %c\n", *xms_out->header.dgmType);
			fprintf(stderr, "dbg4  xms->pingCnt:                     %d\n", xms_out->pingCnt);
			fprintf(stderr, "dbg4  xms->spare:                       %d\n", xms_out->spare);
			fprintf(stderr, "dbg4  xms->pixel_size:                  %f\n", xms_out->pixel_size);
			fprintf(stderr, "dbg4  xms->pixels_ss:                   %d\n", xms_out->pixels_ss);
			fprintf(stderr, "dbg4  xms->num_swaths:                  %d\n", xms_out->num_swaths);
			fprintf(stderr, "dbg4  xms->unused:                      ");
			for (int i=0; i< 28; i++) {
				fprintf(stderr, "%x ", xms_out->unused[i]);
			}
			fprintf(stderr, "\n");
			fprintf(stderr, "dbg4  pixel swath xtrack ltrack ss\n");
			for (int k = 0; k < MBSYS_KMBES_MAX_PIXELS; k++) {
				int swath = k / pixels_per_swath;
				int center_pixel = pixels_per_swath * swath + pixels_per_swath / 2;
				double ssacrosstrack = xms_out->pixel_size * (k - center_pixel);
				fprintf(stderr, "dbg4    %5d %d   %.3f %.3f %.6f\n", k, swath, ssacrosstrack, ssalongtrack[k], ss[k]);
			}
		}
	}

  const int status = MB_SUCCESS;

  if (verbose >= 2) {
    fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
    fprintf(stderr, "dbg2  Return value:\n");
    fprintf(stderr, "dbg2       pixel_size:      %f\n", *pixel_size);
    fprintf(stderr, "dbg2       swath_width:     %f\n", *swath_width);
    fprintf(stderr, "dbg2       error:           %d\n", *error);
    fprintf(stderr, "dbg2  Return status:\n");
    fprintf(stderr, "dbg2       status:          %d\n", status);
  }

  /* return status */
  return (status);
}
/*--------------------------------------------------------------------*/
