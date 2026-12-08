/*--------------------------------------------------------------------
 *    The MB-system:	mbsys_r2sonic.c	12/8/2026
 *
 *    Copyright (c) 2026 by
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
 * mbsys_r2sonic.c contains the MBIO functions for handling data from
 * R2Sonic multibeam sonars logged as the sonar's own uplink packets.
 * The data formats associated with this system are:
 *      MBSYS_R2SONIC formats (code in mbsys_r2sonic.c and mbsys_r2sonic.h):
 *        MBF_R2SONICR : MBIO ID 271 - R2Sonic packets as logged, read only
 *        MBF_R2SONICP : MBIO ID 272 - R2Sonic packets with MB-System
 *                                     processing packets
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mb_define.h"
#include "mb_format.h"
#include "mb_io.h"
#include "mb_process.h"
#include "mb_status.h"
#include "mbsys_r2sonic.h"

/* packets larger than this are not R2Sonic packets (resynchronize) */
#define MBSYS_R2SONIC_PACKET_SIZE_LIMIT (64 * 1024 * 1024)

/* samples kept before the first ping preprocessed in a file (s) */
#define MBSYS_R2SONIC_FIRST_PING_SAMPLES 1.0

/*--------------------------------------------------------------------*/
int mbsys_r2sonic_alloc(int verbose, void *mbio_ptr, void **store_ptr, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
	}

	/* allocate memory for the data structure */
	const int status =
	    mb_mallocd(verbose, __FILE__, __LINE__, sizeof(struct mbsys_r2sonic_struct), (void **)store_ptr, error);
	if (status == MB_SUCCESS) {
		struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)*store_ptr;
		memset(store, 0, sizeof(struct mbsys_r2sonic_struct));
		store->kind = MB_DATA_NONE;
		store->async = NULL;
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)*store_ptr);
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_deall(int verbose, void *mbio_ptr, void **store_ptr, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)*store_ptr);
	}

	int status = MB_SUCCESS;
	*error = MB_ERROR_NO_ERROR;
	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)*store_ptr;
	if (store != NULL) {
		if (store->async != NULL)
			status &= mb_freed(verbose, __FILE__, __LINE__, (void **)&store->async, error);
		status &= mb_freed(verbose, __FILE__, __LINE__, (void **)store_ptr, error);
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
/* make room for n asynchronous samples; on failure the samples are lost
    and n_async and n_async_alloc are zero */
int mbsys_r2sonic_async_alloc(int verbose, struct mbsys_r2sonic_struct *store, int n, int *error) {
	int status = MB_SUCCESS;
	*error = MB_ERROR_NO_ERROR;
	if (n > store->n_async_alloc) {
		status = mb_reallocd(verbose, __FILE__, __LINE__, (size_t)n * sizeof(struct mbsys_r2sonic_async_struct),
		                     (void **)&store->async, error);
		if (status == MB_SUCCESS) {
			store->n_async_alloc = n;
		}
		else {
			store->n_async = 0;
			store->n_async_alloc = 0;
		}
	}
	return (status);
}
/*--------------------------------------------------------------------*/
static bool mbsys_r2sonic_header_ok(const char *header) {
	/* packet names are four upper case letters or digits, the first a letter */
	if (header[0] < 'A' || header[0] > 'Z')
		return (false);
	for (int i = 1; i < 4; i++) {
		if (!((header[i] >= 'A' && header[i] <= 'Z') || (header[i] >= '0' && header[i] <= '9')))
			return (false);
	}
	unsigned int size = 0;
	mb_get_binary_int(false, (void *)&header[4], (void *)&size);
	return (size >= MBSYS_R2SONIC_HEADER_SIZE && size <= MBSYS_R2SONIC_PACKET_SIZE_LIMIT);
}
/*--------------------------------------------------------------------*/
/* read the next packet: BTH0, MBS0, MBP0 and MBC0 packets that fit are read
    into buffer (in_buffer true), all other packets are skipped */
int mbsys_r2sonic_read_packet(int verbose, void *mbio_ptr, char *buffer, unsigned int *name, unsigned int *size,
                              bool *in_buffer, int *error) {
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;
	FILE *fp = mb_io_ptr->mbfp;
	char header[MBSYS_R2SONIC_HEADER_SIZE];
	const size_t header_len = sizeof(header);
	*in_buffer = false;
	*name = 0;
	*size = 0;

	int status = MB_SUCCESS;
	*error = MB_ERROR_NO_ERROR;
	if (fread(header, 1, header_len, fp) != header_len) {
		status = MB_FAILURE;
		*error = MB_ERROR_EOF;
	}

	/* resynchronize on a bad packet start */
	long skipped = 0;
	while (status == MB_SUCCESS && !mbsys_r2sonic_header_ok(header)) {
		memmove(header, &header[1], header_len - 1);
		if (fread(&header[header_len - 1], 1, 1, fp) != 1) {
			status = MB_FAILURE;
			*error = MB_ERROR_EOF;
		}
		skipped++;
	}
	if (verbose > 0 && skipped > 0)
		fprintf(stderr, "R2Sonic reader skipped %ld bytes to find the next packet\n", skipped);

	if (status == MB_SUCCESS) {
		mb_get_binary_int(false, &header[0], (void *)name);
		mb_get_binary_int(false, &header[4], (void *)size);
		const bool wanted = (*name == MBSYS_R2SONIC_BTH0 || *name == MBSYS_R2SONIC_MBS0 ||
		                     *name == MBSYS_R2SONIC_MBP0 || *name == MBSYS_R2SONIC_MBC0);
		if (wanted && *size <= MBSYS_R2SONIC_MAXPACKET) {
			memcpy(buffer, header, header_len);
			const size_t remaining = *size - header_len;
			if (fread(&buffer[header_len], 1, remaining, fp) != remaining) {
				status = MB_FAILURE;
				*error = MB_ERROR_EOF;
			}
			else {
				*in_buffer = true;
			}
		}
		else {
			if (wanted && verbose > 0)
				fprintf(stderr, "R2Sonic packet %c%c%c%c of %u bytes exceeds the read buffer - skipped\n", header[0],
				        header[1], header[2], header[3], *size);
			if (fseek(fp, (long)(*size - header_len), SEEK_CUR) != 0) {
				status = MB_FAILURE;
				*error = MB_ERROR_EOF;
			}
		}
	}

	if (verbose >= 5) {
		fprintf(stderr, "\ndbg5  Packet read in MBIO function <%s>\n", __func__);
		fprintf(stderr, "dbg5       name:       0x%8.8x\n", *name);
		fprintf(stderr, "dbg5       size:       %u\n", *size);
		fprintf(stderr, "dbg5       in_buffer:  %d\n", *in_buffer);
		fprintf(stderr, "dbg5       skipped:    %ld\n", skipped);
		fprintf(stderr, "dbg5       status:     %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
/* decode a BTH0 packet into the store; the packet is kept unchanged in
    store->bth; returns MB_FAILURE with MB_ERROR_UNINTELLIGIBLE for a
    packet that cannot be used (the store is then not changed) */
int mbsys_r2sonic_parse_bth0(int verbose, void *mbio_ptr, struct mbsys_r2sonic_struct *store, const char *buffer,
                             unsigned int size, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store:      %p\n", (void *)store);
		fprintf(stderr, "dbg2       size:       %u\n", size);
	}

	/* find the sections */
	unsigned int off_h0 = 0, off_r0 = 0, off_a0 = 0, off_i1 = 0, off_q0 = 0;
	unsigned int size_r0 = 0, size_i1 = 0, size_q0 = 0;
	bool has_a2 = false;
	bool ok = (size >= MBSYS_R2SONIC_HEADER_SIZE && size <= MBSYS_R2SONIC_MAXPACKET);
	unsigned int off = MBSYS_R2SONIC_HEADER_SIZE;
	while (ok && off + 4 <= size) {
		unsigned short sname = 0, ssize = 0;
		mb_get_binary_short(false, (void *)&buffer[off], (void *)&sname);
		mb_get_binary_short(false, (void *)&buffer[off + 2], (void *)&ssize);
		if (ssize < 4 || off + ssize > size) {
			ok = false;
		}
		else if (sname == MBSYS_R2SONIC_H0 && ssize >= MBSYS_R2SONIC_H0_SIZE) {
			off_h0 = off;
		}
		else if (sname == MBSYS_R2SONIC_R0 && ssize >= 8) {
			off_r0 = off;
			size_r0 = ssize;
		}
		else if (sname == MBSYS_R2SONIC_A0 && ssize >= 36) {
			off_a0 = off;
		}
		else if (sname == MBSYS_R2SONIC_A2) {
			has_a2 = true;
		}
		else if (sname == MBSYS_R2SONIC_I1 && ssize >= 8) {
			off_i1 = off;
			size_i1 = ssize;
		}
		else if (sname == MBSYS_R2SONIC_Q0) {
			off_q0 = off;
			size_q0 = ssize;
		}
		off += ok ? ssize : 0;
	}

	/* check the sections against the number of points */
	unsigned short points = 0;
	if (ok && off_h0 > 0)
		mb_get_binary_short(false, (void *)&buffer[off_h0 + 114], (void *)&points);
	if (!ok || off_h0 == 0 || off_r0 == 0 || off_a0 == 0) {
		if (verbose > 0) {
			if (has_a2 && off_a0 == 0)
				fprintf(stderr, "R2Sonic BTH0 packet with A2 (equidistant) beam angles - not supported, skipped\n");
			else
				fprintf(stderr, "R2Sonic BTH0 packet without H0, R0 or A0 section - skipped\n");
		}
		ok = false;
	}
	else if (points > MBSYS_R2SONIC_MAXBEAMS || (size_r0 - 8) / 2 < points ||
	         (off_i1 > 0 && (size_i1 - 8) / 2 < points) || (off_q0 > 0 && size_q0 - 4 < (points + 1u) / 2)) {
		if (verbose > 0)
			fprintf(stderr, "R2Sonic BTH0 packet with %u points does not fit its sections - skipped\n", points);
		ok = false;
	}

	int status = MB_SUCCESS;
	*error = MB_ERROR_NO_ERROR;
	if (!ok) {
		status = MB_FAILURE;
		*error = MB_ERROR_UNINTELLIGIBLE;
	}
	else {
		/* keep the packet */
		memcpy(store->bth, buffer, size);
		store->bth_size = size;
		mb_get_binary_int(false, (void *)&buffer[8], (void *)&store->stream_id);

		/* H0 */
		const char *h0 = &buffer[off_h0];
		memcpy(store->model, &h0[4], 12);
		store->model[12] = '\0';
		memcpy(store->serial, &h0[16], 12);
		store->serial[12] = '\0';
		mb_get_binary_int(false, (void *)&h0[28], (void *)&store->time_seconds);
		mb_get_binary_int(false, (void *)&h0[32], (void *)&store->time_nanoseconds);
		mb_get_binary_int(false, (void *)&h0[36], (void *)&store->ping_number);
		mb_get_binary_float(false, (void *)&h0[40], (void *)&store->ping_period);
		mb_get_binary_float(false, (void *)&h0[44], (void *)&store->sound_speed);
		mb_get_binary_float(false, (void *)&h0[48], (void *)&store->frequency);
		mb_get_binary_float(false, (void *)&h0[52], (void *)&store->tx_power);
		mb_get_binary_float(false, (void *)&h0[56], (void *)&store->tx_pulse_width);
		mb_get_binary_float(false, (void *)&h0[60], (void *)&store->tx_beamwidth_vert);
		mb_get_binary_float(false, (void *)&h0[64], (void *)&store->tx_beamwidth_horiz);
		mb_get_binary_float(false, (void *)&h0[68], (void *)&store->tx_steering_vert);
		mb_get_binary_float(false, (void *)&h0[72], (void *)&store->tx_steering_horiz);
		mb_get_binary_int(false, (void *)&h0[76], (void *)&store->tx_misc_info);
		mb_get_binary_float(false, (void *)&h0[80], (void *)&store->rx_bandwidth);
		mb_get_binary_float(false, (void *)&h0[84], (void *)&store->rx_sample_rate);
		mb_get_binary_float(false, (void *)&h0[88], (void *)&store->rx_range);
		mb_get_binary_float(false, (void *)&h0[92], (void *)&store->rx_gain);
		mb_get_binary_float(false, (void *)&h0[96], (void *)&store->rx_spreading);
		mb_get_binary_float(false, (void *)&h0[100], (void *)&store->rx_absorption);
		mb_get_binary_float(false, (void *)&h0[104], (void *)&store->rx_mount_tilt);
		mb_get_binary_int(false, (void *)&h0[108], (void *)&store->rx_misc_info);
		mb_get_binary_short(false, (void *)&h0[112], (void *)&store->reserved);
		store->points = points;

		/* A0: beams equally spaced in angle */
		const char *a0 = &buffer[off_a0];
		mb_get_binary_float(false, (void *)&a0[4], (void *)&store->angle_first);
		mb_get_binary_float(false, (void *)&a0[8], (void *)&store->angle_last);
		for (int j = 0; j < 6; j++)
			mb_get_binary_float(false, (void *)&a0[12 + 4 * j], (void *)&store->angle_more_info[j]);

		/* R0, I1, Q0 */
		float r0_scale = 0.0f, i1_scale = 0.0f;
		mb_get_binary_float(false, (void *)&buffer[off_r0 + 4], (void *)&r0_scale);
		if (off_i1 > 0)
			mb_get_binary_float(false, (void *)&buffer[off_i1 + 4], (void *)&i1_scale);
		store->nbeams = points;
		for (int i = 0; i < store->nbeams; i++) {
			unsigned short range = 0;
			mb_get_binary_short(false, (void *)&buffer[off_r0 + 8 + 2 * i], (void *)&range);
			store->ttime[i] = range * (double)r0_scale;
			if (store->nbeams > 1)
				store->angle[i] = store->angle_first +
				                  i * ((double)store->angle_last - (double)store->angle_first) / (store->nbeams - 1);
			else
				store->angle[i] = store->angle_first;
			store->intensity[i] = 0.0;
			if (off_i1 > 0) {
				unsigned short intensity = 0;
				mb_get_binary_short(false, (void *)&buffer[off_i1 + 8 + 2 * i], (void *)&intensity);
				store->intensity[i] = intensity * (double)i1_scale;
			}
			if (off_q0 > 0) {
				const unsigned char q = (unsigned char)buffer[off_q0 + 4 + i / 2];
				store->quality[i] = (i % 2 == 0) ? (q >> 4) : (q & 0x0f);
			}
			else {
				/* no quality section: a detection of unknown type that passed */
				store->quality[i] = (range > 0) ? (MBSYS_R2SONIC_QUALITY_BRIGHTNESS | MBSYS_R2SONIC_QUALITY_COLINEARITY) : 0;
			}
		}

		/* a ping record without processed values or samples yet */
		store->kind = MB_DATA_DATA;
		store->time_d = store->time_seconds + 1.0e-9 * store->time_nanoseconds;
		store->processed = false;
		store->n_async = 0;
	}

	if (verbose >= 5 && status == MB_SUCCESS) {
		fprintf(stderr, "\ndbg5  BTH0 packet parsed in MBIO function <%s>\n", __func__);
		fprintf(stderr, "dbg5       model:          %s\n", store->model);
		fprintf(stderr, "dbg5       serial:         %s\n", store->serial);
		fprintf(stderr, "dbg5       time:           %u.%9.9u\n", store->time_seconds, store->time_nanoseconds);
		fprintf(stderr, "dbg5       ping_number:    %u\n", store->ping_number);
		fprintf(stderr, "dbg5       sound_speed:    %f\n", store->sound_speed);
		fprintf(stderr, "dbg5       frequency:      %f\n", store->frequency);
		fprintf(stderr, "dbg5       rx_sample_rate: %f\n", store->rx_sample_rate);
		fprintf(stderr, "dbg5       angle_first:    %f\n", store->angle_first);
		fprintf(stderr, "dbg5       angle_last:     %f\n", store->angle_last);
		fprintf(stderr, "dbg5       nbeams:         %d\n", store->nbeams);
		for (int i = 0; i < store->nbeams; i++)
			fprintf(stderr, "dbg5       beam %4d: ttime:%f angle:%f intensity:%f quality:%x\n", i, store->ttime[i],
			        store->angle[i], store->intensity[i], store->quality[i]);
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
/* bathymetry relative to the sonar head from the travel times and beam
    angles: straight rays at the H0 sound speed, no attitude, no navigation */
int mbsys_r2sonic_calc_bathymetry(int verbose, struct mbsys_r2sonic_struct *store, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       store:      %p\n", (void *)store);
	}

	store->navlon = 0.0;
	store->navlat = 0.0;
	store->speed = 0.0;
	store->heading = 0.0;
	store->sensordepth = 0.0;
	store->roll = 0.0;
	store->pitch = 0.0;
	store->heave = 0.0;
	store->soundspeed_used =
	    (store->sound_speed > 1300.0 && store->sound_speed < 1700.0) ? store->sound_speed : 1500.0;
	for (int i = 0; i < store->nbeams; i++) {
		const unsigned char q = store->quality[i];
		if (store->ttime[i] <= 0.0) {
			store->beamflag[i] = MB_FLAG_NULL;
			store->bath[i] = 0.0;
			store->bathacrosstrack[i] = 0.0;
			store->bathalongtrack[i] = 0.0;
		}
		else {
			const double range = 0.5 * store->soundspeed_used * store->ttime[i];
			store->bath[i] = range * cos(store->angle[i]);
			store->bathacrosstrack[i] = range * sin(store->angle[i]);
			store->bathalongtrack[i] = 0.0;

			/* detections that failed a sonar quality test, or without a
			    detection type, are flagged by the sonar */
			const unsigned char tests = MBSYS_R2SONIC_QUALITY_BRIGHTNESS | MBSYS_R2SONIC_QUALITY_COLINEARITY;
			if ((q & tests) == tests)
				store->beamflag[i] = MB_FLAG_NONE;
			else
				store->beamflag[i] = (char)(MB_FLAG_FLAG | MB_FLAG_SONAR);
		}
	}

	*error = MB_ERROR_NO_ERROR;
	const int status = MB_SUCCESS;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_dimensions(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int *nbath, int *namp, int *nss,
                             int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
	}

	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)store_ptr;
	*kind = store->kind;
	if (*kind == MB_DATA_DATA) {
		*nbath = store->nbeams;
		*namp = store->nbeams;
		*nss = 0;
	}
	else {
		*nbath = 0;
		*namp = 0;
		*nss = 0;
	}

	*error = MB_ERROR_NO_ERROR;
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

	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_extract(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int time_i[7], double *time_d,
                          double *navlon, double *navlat, double *speed, double *heading, int *nbath, int *namp, int *nss,
                          char *beamflag, double *bath, double *amp, double *bathacrosstrack, double *bathalongtrack,
                          double *ss, double *ssacrosstrack, double *ssalongtrack, char *comment, int *error) {
	(void)ss;
	(void)ssacrosstrack;
	(void)ssalongtrack;
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
	}

	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;
	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)store_ptr;
	*kind = store->kind;
	*error = MB_ERROR_NO_ERROR;
	int status = MB_SUCCESS;

	if (*kind == MB_DATA_DATA) {
		*time_d = store->time_d;
		mb_get_date(verbose, *time_d, time_i);
		*navlon = store->navlon;
		*navlat = store->navlat;
		*speed = store->speed;
		*heading = store->heading;
		*nbath = store->nbeams;
		*namp = store->nbeams;
		*nss = 0;
		for (int i = 0; i < store->nbeams; i++) {
			beamflag[i] = store->beamflag[i];
			bath[i] = store->bath[i];
			bathacrosstrack[i] = store->bathacrosstrack[i];
			bathalongtrack[i] = store->bathalongtrack[i];
			amp[i] = (store->intensity[i] > 0.0) ? 20.0 * log10(store->intensity[i]) : 0.0;
		}

		/* beamwidths from the transmit beamwidths of this ping */
		if (store->tx_beamwidth_horiz > 0.0)
			mb_io_ptr->beamwidth_xtrack = RTD * store->tx_beamwidth_horiz;
		if (store->tx_beamwidth_vert > 0.0)
			mb_io_ptr->beamwidth_ltrack = RTD * store->tx_beamwidth_vert;
	}
	else if (*kind == MB_DATA_NAV1) {
		const struct mbsys_r2sonic_async_struct *last =
		    (store->n_async > 0) ? &store->async[store->n_async - 1] : NULL;
		*time_d = (last != NULL) ? last->time_d : 0.0;
		mb_get_date(verbose, *time_d, time_i);
		*navlon = (last != NULL) ? last->navlon : 0.0;
		*navlat = (last != NULL) ? last->navlat : 0.0;
		*speed = (last != NULL) ? last->speed : 0.0;
		*heading = (last != NULL) ? last->heading : 0.0;
		*nbath = 0;
		*namp = 0;
		*nss = 0;
	}
	else if (*kind == MB_DATA_COMMENT) {
		strncpy(comment, store->comment, MB_COMMENT_MAXLINE - 1);
		comment[MB_COMMENT_MAXLINE - 1] = '\0';
		*nbath = 0;
		*namp = 0;
		*nss = 0;
	}
	else {
		*nbath = 0;
		*namp = 0;
		*nss = 0;
		status = MB_FAILURE;
		*error = MB_ERROR_OTHER;
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       kind:       %d\n", *kind);
	}
	if (verbose >= 2 && (*kind == MB_DATA_DATA || *kind == MB_DATA_NAV1)) {
		fprintf(stderr, "dbg2       time_d:     %f\n", *time_d);
		fprintf(stderr, "dbg2       longitude:  %f\n", *navlon);
		fprintf(stderr, "dbg2       latitude:   %f\n", *navlat);
		fprintf(stderr, "dbg2       speed:      %f\n", *speed);
		fprintf(stderr, "dbg2       heading:    %f\n", *heading);
	}
	if (verbose >= 2 && *kind == MB_DATA_DATA) {
		fprintf(stderr, "dbg2       nbath:      %d\n", *nbath);
		for (int i = 0; i < *nbath; i++)
			fprintf(stderr, "dbg2       beam:%d  flag:%3d  bath:%f  amp:%f  acrosstrack:%f  alongtrack:%f\n", i,
			        beamflag[i], bath[i], amp[i], bathacrosstrack[i], bathalongtrack[i]);
	}
	if (verbose >= 2 && *kind == MB_DATA_COMMENT)
		fprintf(stderr, "dbg2       comment:    %s\n", comment);
	if (verbose >= 2) {
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_insert(int verbose, void *mbio_ptr, void *store_ptr, int kind, int time_i[7], double time_d, double navlon,
                         double navlat, double speed, double heading, int nbath, int namp, int nss, char *beamflag,
                         double *bath, double *amp, double *bathacrosstrack, double *bathalongtrack, double *ss,
                         double *ssacrosstrack, double *ssalongtrack, char *comment, int *error) {
	(void)time_i;
	(void)namp;
	(void)nss;
	(void)amp;
	(void)ss;
	(void)ssacrosstrack;
	(void)ssalongtrack;
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
		fprintf(stderr, "dbg2       kind:       %d\n", kind);
	}
	if (verbose >= 2 && kind == MB_DATA_DATA) {
		fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
		fprintf(stderr, "dbg2       navlon:     %f\n", navlon);
		fprintf(stderr, "dbg2       navlat:     %f\n", navlat);
		fprintf(stderr, "dbg2       speed:      %f\n", speed);
		fprintf(stderr, "dbg2       heading:    %f\n", heading);
		fprintf(stderr, "dbg2       nbath:      %d\n", nbath);
	}
	if (verbose >= 2 && kind == MB_DATA_COMMENT)
		fprintf(stderr, "dbg2       comment:    %s\n", comment);

	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)store_ptr;
	*error = MB_ERROR_NO_ERROR;
	int status = MB_SUCCESS;

	if (kind == MB_DATA_DATA) {
		/* the beams must be those of the stored BTH0 packet */
		if (store->kind != MB_DATA_DATA || nbath != store->nbeams) {
			status = MB_FAILURE;
			*error = MB_ERROR_BAD_KIND;
		}
		else {
			store->time_d = time_d;
			store->navlon = navlon;
			store->navlat = navlat;
			store->speed = speed;
			store->heading = heading;
			for (int i = 0; i < nbath; i++) {
				store->beamflag[i] = beamflag[i];
				store->bath[i] = bath[i];
				store->bathacrosstrack[i] = bathacrosstrack[i];
				store->bathalongtrack[i] = bathalongtrack[i];
			}
			store->processed = true;
		}
	}
	else if (kind == MB_DATA_COMMENT) {
		store->kind = MB_DATA_COMMENT;
		strncpy(store->comment, comment, MBSYS_R2SONIC_COMMENT_LENGTH - 1);
		store->comment[MBSYS_R2SONIC_COMMENT_LENGTH - 1] = '\0';
	}
	else {
		status = MB_FAILURE;
		*error = MB_ERROR_BAD_KIND;
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_ttimes(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int *nbeams, double *ttimes,
                         double *angles, double *angles_forward, double *angles_null, double *heave,
                         double *alongtrack_offset, double *draft, double *ssv, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
	}

	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)store_ptr;
	*kind = store->kind;
	*error = MB_ERROR_NO_ERROR;
	int status = MB_SUCCESS;

	if (*kind == MB_DATA_DATA) {
		*ssv = store->soundspeed_used;
		*draft = store->sensordepth - store->heave;
		*nbeams = store->nbeams;
		for (int i = 0; i < store->nbeams; i++) {
			ttimes[i] = store->ttime[i];

			/* the beam angle is relative to the sonar head, positive to
			    starboard; rolling starboard up turns the beams to starboard */
			const double alpha = store->pitch;
			const double beta = 90.0 - (RTD * store->angle[i] + store->roll);
			mb_rollpitch_to_takeoff(verbose, alpha, beta, &angles[i], &angles_forward[i], error);
			angles_null[i] = 0.0;
			heave[i] = store->heave;
			alongtrack_offset[i] = 0.0;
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
		fprintf(stderr, "dbg2       kind:       %d\n", *kind);
	}
	if (verbose >= 2 && *error == MB_ERROR_NO_ERROR) {
		fprintf(stderr, "dbg2       draft:      %f\n", *draft);
		fprintf(stderr, "dbg2       ssv:        %f\n", *ssv);
		fprintf(stderr, "dbg2       nbeams:     %d\n", *nbeams);
		for (int i = 0; i < *nbeams; i++)
			fprintf(stderr, "dbg2       beam %d: tt:%f  angle_xtrk:%f  angle_ltrk:%f  angle_null:%f  heave:%f  ltrk_off:%f\n",
			        i, ttimes[i], angles[i], angles_forward[i], angles_null[i], heave[i], alongtrack_offset[i]);
	}
	if (verbose >= 2) {
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_detects(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int *nbeams, int *detects, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
	}

	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)store_ptr;
	*kind = store->kind;
	*error = MB_ERROR_NO_ERROR;
	int status = MB_SUCCESS;

	if (*kind == MB_DATA_DATA) {
		*nbeams = store->nbeams;
		for (int i = 0; i < store->nbeams; i++) {
			if (store->quality[i] & MBSYS_R2SONIC_QUALITY_PHASE)
				detects[i] = MB_DETECT_PHASE;
			else if (store->quality[i] & MBSYS_R2SONIC_QUALITY_MAGNITUDE)
				detects[i] = MB_DETECT_AMPLITUDE;
			else
				detects[i] = MB_DETECT_UNKNOWN;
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

	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_gains(int verbose, void *mbio_ptr, void *store_ptr, int *kind, double *transmit_gain,
                        double *pulse_length, double *receive_gain, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
	}

	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)store_ptr;
	*kind = store->kind;
	*error = MB_ERROR_NO_ERROR;
	int status = MB_SUCCESS;

	if (*kind == MB_DATA_DATA) {
		*transmit_gain = store->tx_power;
		*pulse_length = store->tx_pulse_width;
		*receive_gain = store->rx_gain;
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

	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_extract_altitude(int verbose, void *mbio_ptr, void *store_ptr, int *kind, double *transducer_depth,
                                   double *altitude, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
	}

	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)store_ptr;
	*kind = store->kind;
	*error = MB_ERROR_NO_ERROR;
	int status = MB_SUCCESS;

	if (*kind == MB_DATA_DATA) {
		/* altitude from the usable beam nearest to nadir */
		*transducer_depth = store->sensordepth;
		*altitude = 0.0;
		double xtrack_min = 99999999.9;
		for (int i = 0; i < store->nbeams; i++) {
			if (mb_beam_ok(store->beamflag[i]) && fabs(store->bathacrosstrack[i]) < xtrack_min) {
				xtrack_min = fabs(store->bathacrosstrack[i]);
				*altitude = store->bath[i] - store->sensordepth;
			}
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
		fprintf(stderr, "dbg2       transducer_depth:  %f\n", *transducer_depth);
		fprintf(stderr, "dbg2       altitude:          %f\n", *altitude);
		fprintf(stderr, "dbg2       error:             %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:            %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_extract_nav(int verbose, void *mbio_ptr, void *store_ptr, int *kind, int time_i[7], double *time_d,
                              double *navlon, double *navlat, double *speed, double *heading, double *draft, double *roll,
                              double *pitch, double *heave, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
	}

	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)store_ptr;
	*kind = store->kind;
	*error = MB_ERROR_NO_ERROR;
	int status = MB_SUCCESS;

	if (*kind == MB_DATA_DATA) {
		*time_d = store->time_d;
		*navlon = store->navlon;
		*navlat = store->navlat;
		*speed = store->speed;
		*heading = store->heading;
		*draft = store->sensordepth - store->heave;
		*roll = store->roll;
		*pitch = store->pitch;
		*heave = store->heave;
	}
	else if (*kind == MB_DATA_NAV1 && store->n_async > 0) {
		const struct mbsys_r2sonic_async_struct *last = &store->async[store->n_async - 1];
		*time_d = last->time_d;
		*navlon = last->navlon;
		*navlat = last->navlat;
		*speed = last->speed;
		*heading = last->heading;
		*draft = last->sensordepth - last->heave;
		*roll = last->roll;
		*pitch = last->pitch;
		*heave = last->heave;
	}
	else if (*kind == MB_DATA_COMMENT) {
		status = MB_FAILURE;
		*error = MB_ERROR_COMMENT;
	}
	else {
		status = MB_FAILURE;
		*error = MB_ERROR_OTHER;
	}
	if (status == MB_SUCCESS)
		mb_get_date(verbose, *time_d, time_i);

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       kind:          %d\n", *kind);
	}
	if (verbose >= 2 && *error == MB_ERROR_NO_ERROR) {
		fprintf(stderr, "dbg2       time_d:        %f\n", *time_d);
		fprintf(stderr, "dbg2       longitude:     %f\n", *navlon);
		fprintf(stderr, "dbg2       latitude:      %f\n", *navlat);
		fprintf(stderr, "dbg2       speed:         %f\n", *speed);
		fprintf(stderr, "dbg2       heading:       %f\n", *heading);
		fprintf(stderr, "dbg2       draft:         %f\n", *draft);
		fprintf(stderr, "dbg2       roll:          %f\n", *roll);
		fprintf(stderr, "dbg2       pitch:         %f\n", *pitch);
		fprintf(stderr, "dbg2       heave:         %f\n", *heave);
	}
	if (verbose >= 2) {
		fprintf(stderr, "dbg2       error:         %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:        %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_extract_nnav(int verbose, void *mbio_ptr, void *store_ptr, int nmax, int *kind, int *n, int *time_i,
                               double *time_d, double *navlon, double *navlat, double *speed, double *heading,
                               double *draft, double *roll, double *pitch, double *heave, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
		fprintf(stderr, "dbg2       nmax:       %d\n", nmax);
	}

	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)store_ptr;
	*kind = store->kind;
	*n = 0;
	*error = MB_ERROR_NO_ERROR;
	int status = MB_SUCCESS;

	if (*kind == MB_DATA_NAV1) {
		/* all samples of the MBS0 packet */
		*n = MIN(store->n_async, nmax);
		for (int i = 0; i < *n; i++) {
			const struct mbsys_r2sonic_async_struct *sample = &store->async[i];
			time_d[i] = sample->time_d;
			mb_get_date(verbose, time_d[i], &time_i[7 * i]);
			navlon[i] = sample->navlon;
			navlat[i] = sample->navlat;
			speed[i] = sample->speed;
			heading[i] = sample->heading;
			draft[i] = sample->sensordepth - sample->heave;
			roll[i] = sample->roll;
			pitch[i] = sample->pitch;
			heave[i] = sample->heave;
		}
	}
	else if (*kind == MB_DATA_DATA && nmax > 0) {
		*n = 1;
		time_d[0] = store->time_d;
		mb_get_date(verbose, time_d[0], time_i);
		navlon[0] = store->navlon;
		navlat[0] = store->navlat;
		speed[0] = store->speed;
		heading[0] = store->heading;
		draft[0] = store->sensordepth - store->heave;
		roll[0] = store->roll;
		pitch[0] = store->pitch;
		heave[0] = store->heave;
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
		fprintf(stderr, "dbg2       kind:       %d\n", *kind);
		fprintf(stderr, "dbg2       n:          %d\n", *n);
		for (int i = 0; i < *n; i++)
			fprintf(stderr,
			        "dbg2       %d: time_d:%f lon:%f lat:%f speed:%f heading:%f draft:%f roll:%f pitch:%f heave:%f\n", i,
			        time_d[i], navlon[i], navlat[i], speed[i], heading[i], draft[i], roll[i], pitch[i], heave[i]);
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_insert_nav(int verbose, void *mbio_ptr, void *store_ptr, int time_i[7], double time_d, double navlon,
                             double navlat, double speed, double heading, double draft, double roll, double pitch,
                             double heave, int *error) {
	(void)time_i;
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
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

	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)store_ptr;
	*error = MB_ERROR_NO_ERROR;
	int status = MB_SUCCESS;

	if (store->kind == MB_DATA_DATA) {
		store->time_d = time_d;
		store->navlon = navlon;
		store->navlat = navlat;
		store->speed = speed;
		store->heading = heading;
		store->sensordepth = draft + heave;
		store->roll = roll;
		store->pitch = pitch;
		store->heave = heave;
		store->processed = true;
	}
	else {
		status = MB_FAILURE;
		*error = MB_ERROR_BAD_KIND;
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_copy(int verbose, void *mbio_ptr, void *store_ptr, void *copy_ptr, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:  %p\n", (void *)store_ptr);
		fprintf(stderr, "dbg2       copy_ptr:   %p\n", (void *)copy_ptr);
	}

	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)store_ptr;
	struct mbsys_r2sonic_struct *copy = (struct mbsys_r2sonic_struct *)copy_ptr;

	/* copy everything but the sample array, which the copy owns */
	struct mbsys_r2sonic_async_struct *copy_async = copy->async;
	const int copy_async_alloc = copy->n_async_alloc;
	memcpy(copy, store, sizeof(struct mbsys_r2sonic_struct));
	copy->async = copy_async;
	copy->n_async_alloc = copy_async_alloc;
	copy->n_async = 0;

	int status = mbsys_r2sonic_async_alloc(verbose, copy, store->n_async, error);
	if (status == MB_SUCCESS && store->n_async > 0) {
		memcpy(copy->async, store->async, (size_t)store->n_async * sizeof(struct mbsys_r2sonic_async_struct));
		copy->n_async = store->n_async;
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
/* values of the merged series at time_d; series without values leave the
    values unchanged */
static void mbsys_r2sonic_interp(int verbose, const struct mb_preprocess_struct *pars, double time_d,
                                 struct mbsys_r2sonic_async_struct *value) {
	int jnav = 0, jsensordepth = 0, jheading = 0, jattitude = 0;
	int interp_error = MB_ERROR_NO_ERROR;
	value->time_d = time_d;
	if (pars->n_nav > 0) {
		mb_linear_interp_longitude(verbose, pars->nav_time_d - 1, pars->nav_lon - 1, pars->n_nav, time_d, &value->navlon,
		                           &jnav, &interp_error);
		mb_linear_interp_latitude(verbose, pars->nav_time_d - 1, pars->nav_lat - 1, pars->n_nav, time_d, &value->navlat,
		                          &jnav, &interp_error);
		if (pars->nav_speed != NULL)
			mb_linear_interp(verbose, pars->nav_time_d - 1, pars->nav_speed - 1, pars->n_nav, time_d, &value->speed, &jnav,
			                 &interp_error);
	}
	if (pars->n_sensordepth > 0)
		mb_linear_interp(verbose, pars->sensordepth_time_d - 1, pars->sensordepth_sensordepth - 1, pars->n_sensordepth,
		                 time_d, &value->sensordepth, &jsensordepth, &interp_error);
	if (pars->n_heading > 0)
		mb_linear_interp_heading(verbose, pars->heading_time_d - 1, pars->heading_heading - 1, pars->n_heading, time_d,
		                         &value->heading, &jheading, &interp_error);
	if (pars->n_attitude > 0) {
		mb_linear_interp(verbose, pars->attitude_time_d - 1, pars->attitude_roll - 1, pars->n_attitude, time_d,
		                 &value->roll, &jattitude, &interp_error);
		mb_linear_interp(verbose, pars->attitude_time_d - 1, pars->attitude_pitch - 1, pars->n_attitude, time_d,
		                 &value->pitch, &jattitude, &interp_error);
		mb_linear_interp(verbose, pars->attitude_time_d - 1, pars->attitude_heave - 1, pars->n_attitude, time_d,
		                 &value->heave, &jattitude, &interp_error);
	}
}
/*--------------------------------------------------------------------*/
/* keep the merged samples in (time_start, time_end] with the ping, on the
    time base of the attitude series (or the navigation series without one) */
static int mbsys_r2sonic_keep_samples(int verbose, struct mbsys_r2sonic_struct *store,
                                      const struct mb_preprocess_struct *pars, double time_start, double time_end,
                                      int *error) {
	const double *base = NULL;
	int nbase = 0;
	if (pars->n_attitude > 0) {
		base = pars->attitude_time_d;
		nbase = pars->n_attitude;
	}
	else if (pars->n_nav > 0) {
		base = pars->nav_time_d;
		nbase = pars->n_nav;
	}
	store->n_async = 0;
	if (nbase == 0)
		return (MB_SUCCESS);

	/* first sample after time_start */
	int lo = 0, hi = nbase;
	while (lo < hi) {
		const int mid = lo + (hi - lo) / 2;
		if (base[mid] <= time_start)
			lo = mid + 1;
		else
			hi = mid;
	}
	int n = 0;
	while (lo + n < nbase && base[lo + n] <= time_end)
		n++;

	int status = mbsys_r2sonic_async_alloc(verbose, store, n, error);
	if (status == MB_SUCCESS) {
		struct mbsys_r2sonic_async_struct value = {0};
		value.navlon = store->navlon;
		value.navlat = store->navlat;
		value.speed = store->speed;
		value.heading = store->heading;
		value.sensordepth = store->sensordepth;
		for (int i = 0; i < n; i++) {
			mbsys_r2sonic_interp(verbose, pars, base[lo + i], &value);
			store->async[i] = value;
		}
		store->n_async = n;
	}
	return (status);
}
/*--------------------------------------------------------------------*/
int mbsys_r2sonic_preprocess(int verbose, void *mbio_ptr, void *store_ptr, void *platform_ptr, void *preprocess_pars_ptr,
                             int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:             %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:            %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       store_ptr:           %p\n", (void *)store_ptr);
		fprintf(stderr, "dbg2       platform_ptr:        %p\n", (void *)platform_ptr);
		fprintf(stderr, "dbg2       preprocess_pars_ptr: %p\n", (void *)preprocess_pars_ptr);
	}

	struct mbsys_r2sonic_struct *store = (struct mbsys_r2sonic_struct *)store_ptr;
	const struct mb_preprocess_struct *pars = (const struct mb_preprocess_struct *)preprocess_pars_ptr;
	struct mb_platform_struct *platform = (struct mb_platform_struct *)platform_ptr;
	int status = MB_SUCCESS;
	*error = MB_ERROR_NO_ERROR;

	/* nothing to do before reading (store_ptr == NULL) or for other records */
	if (store != NULL && pars != NULL && store->kind == MB_DATA_DATA) {
		if (verbose >= 2) {
			fprintf(stderr, "dbg2       target_sensor:       %d\n", pars->target_sensor);
			fprintf(stderr, "dbg2       timestamp_changed:   %d\n", pars->timestamp_changed);
			fprintf(stderr, "dbg2       n_nav:               %d\n", pars->n_nav);
			fprintf(stderr, "dbg2       n_sensordepth:       %d\n", pars->n_sensordepth);
			fprintf(stderr, "dbg2       n_heading:           %d\n", pars->n_heading);
			fprintf(stderr, "dbg2       n_attitude:          %d\n", pars->n_attitude);
			fprintf(stderr, "dbg2       no_change_survey:    %d\n", pars->no_change_survey);
		}

		/* from now on the samples come from the merged series */
		const bool first_ping = !store->preprocessing;
		store->preprocessing = true;

		/* ping time */
		if (pars->timestamp_changed)
			store->time_d = pars->time_d;
		const double time_d = store->time_d;

		/* navigation and attitude at the ping time */
		struct mbsys_r2sonic_async_struct ping = {0};
		ping.navlon = store->navlon;
		ping.navlat = store->navlat;
		ping.speed = store->speed;
		ping.heading = store->heading;
		ping.sensordepth = store->sensordepth;
		ping.roll = store->roll;
		ping.pitch = store->pitch;
		ping.heave = store->heave;
		mbsys_r2sonic_interp(verbose, pars, time_d, &ping);

		/* the merged samples since the previous ping */
		const double time_start =
		    (first_ping || store->preprocess_last_time >= time_d) ? time_d - MBSYS_R2SONIC_FIRST_PING_SAMPLES
		                                                          : store->preprocess_last_time;
		status = mbsys_r2sonic_keep_samples(verbose, store, pars, time_start, time_d, error);
		store->preprocess_last_time = time_d;

		/* sonar position, heading and attitude from the platform model */
		double navlon = ping.navlon;
		double navlat = ping.navlat;
		double sensordepth = ping.sensordepth;
		double heading = ping.heading;
		double roll = ping.roll;
		double pitch = ping.pitch;
		mb_3D_orientation tx_align = {0.0, 0.0, 0.0};
		mb_3D_orientation rx_align = {0.0, 0.0, 0.0};
		if (platform != NULL && pars->target_sensor >= 0 && pars->target_sensor < platform->num_sensors) {
			int platform_error = MB_ERROR_NO_ERROR;
			mb_platform_position(verbose, platform_ptr, pars->target_sensor, 0, ping.navlon, ping.navlat, ping.sensordepth,
			                     ping.heading, ping.roll, ping.pitch, &navlon, &navlat, &sensordepth, &platform_error);
			mb_platform_orientation_target(verbose, platform_ptr, pars->target_sensor, 0, ping.heading, ping.roll,
			                               ping.pitch, &heading, &roll, &pitch, &platform_error);
			mb_platform_orientation_offset(verbose, platform_ptr, pars->target_sensor, 0, &tx_align.heading,
			                               &tx_align.roll, &tx_align.pitch, &platform_error);
			rx_align = tx_align;
			if (platform->sensors[pars->target_sensor].num_offsets > 1)
				mb_platform_orientation_offset(verbose, platform_ptr, pars->target_sensor, 1, &rx_align.heading,
				                               &rx_align.roll, &rx_align.pitch, &platform_error);
		}
		store->navlon = navlon;
		store->navlat = navlat;
		store->speed = ping.speed;
		store->heading = heading;
		store->sensordepth = sensordepth;
		store->roll = roll;
		store->pitch = pitch;
		store->heave = ping.heave;

		/* bathymetry from the travel times and beam angles with the attitude
		    of the navigation sensor at transmit and receive time; mb_beaudoin
		    rotates with roll positive starboard down (the opposite of the
		    MB-System roll) and takes receive steering angles positive to port */
		if (!pars->no_change_survey) {
			const double soundspeed = store->soundspeed_used;
			tx_align.roll = -tx_align.roll;
			rx_align.roll = -rx_align.roll;
			const mb_3D_orientation tx_orientation = {-ping.roll, ping.pitch, ping.heading};
			struct mbsys_r2sonic_async_struct receive = ping;
			for (int i = 0; i < store->nbeams; i++) {
				if (store->ttime[i] <= 0.0) {
					store->beamflag[i] = MB_FLAG_NULL;
					store->bath[i] = 0.0;
					store->bathacrosstrack[i] = 0.0;
					store->bathalongtrack[i] = 0.0;
					continue;
				}
				mbsys_r2sonic_interp(verbose, pars, time_d + store->ttime[i], &receive);
				const mb_3D_orientation rx_orientation = {-receive.roll, receive.pitch, receive.heading};
				double azimuth, depression;
				int beam_error = MB_ERROR_NO_ERROR;
				mb_beaudoin(verbose, tx_align, tx_orientation, 0.0, rx_align, rx_orientation, -RTD * store->angle[i],
				            ping.heading, &azimuth, &depression, &beam_error);
				const double theta = 90.0 - depression;
				const double phi = 90.0 - azimuth;
				const double rr = 0.5 * soundspeed * store->ttime[i];
				const double xx = rr * sin(DTR * theta);
				store->bath[i] = rr * cos(DTR * theta) + sensordepth;
				store->bathacrosstrack[i] = xx * cos(DTR * phi);
				store->bathalongtrack[i] = xx * sin(DTR * phi);
			}
		}
		store->processed = true;
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
