/*--------------------------------------------------------------------
 *    The MB-system:	mb_time.c	10/30/2000
  *
 *    Copyright (c) 2000-2025 by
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
 * mb_navint.c includes the "mb_" functions used to interpolate
 * navigation for data formats using asynchronous nav.
 *
 * Author:	D. W. Caress
 * Date:	October 30, 2000
 */

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mb_define.h"
#include "mb_io.h"
#include "mb_process.h"
#include "mb_status.h"
#include "mbsys_kmbes.h"

//    #define MB_NAVINT_DEBUG 1
//    #define MB_ATTINT_DEBUG 1
//    #define MB_HEDINT_DEBUG 1
//    #define MB_DEPINT_DEBUG 1
//    #define MB_ALTINT_DEBUG 1

/*--------------------------------------------------------------------*/
/* 	function mb_navint_add adds a nav fix to the internal
        list used for interpolation/extrapolation. */
int mb_navint_add(int verbose, void *mbio_ptr, double time_d, double lon_easting, double lat_northing, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:      %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:     %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       time_d:       %f\n", time_d);
		fprintf(stderr, "dbg2       lon_easting:  %f\n", lon_easting);
		fprintf(stderr, "dbg2       lat_northing: %f\n", lat_northing);
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  Current nav fix values:\n");
		for (int i = 0; i < mb_io_ptr->nfix; i++)
			fprintf(stderr, "dbg2       nav fix[%2d]:   %f %f %f\n", i, mb_io_ptr->fix_time_d[i], mb_io_ptr->fix_lon[i],
			        mb_io_ptr->fix_lat[i]);
	}

	/* add another fix only if time stamp has changed */
	if (mb_io_ptr->nfix == 0 || (time_d > mb_io_ptr->fix_time_d[mb_io_ptr->nfix - 1])) {
		/* if list if full make room for another nav fix */
		if (mb_io_ptr->nfix >= MB_ASYNCH_SAVE_MAX) {
			int shift = MB_ASYNCH_SAVE_MAX / 2;
			for (int i = 0; i < mb_io_ptr->nfix - shift; i++) {
				mb_io_ptr->fix_time_d[i] = mb_io_ptr->fix_time_d[i + shift];
				mb_io_ptr->fix_lon[i] = mb_io_ptr->fix_lon[i + shift];
				mb_io_ptr->fix_lat[i] = mb_io_ptr->fix_lat[i + shift];
			}
			mb_io_ptr->nfix -= shift;
		}

		/* add new fix to list */
		mb_io_ptr->fix_time_d[mb_io_ptr->nfix] = time_d;
		mb_io_ptr->fix_lon[mb_io_ptr->nfix] = lon_easting;
		mb_io_ptr->fix_lat[mb_io_ptr->nfix] = lat_northing;
		mb_io_ptr->nfix++;
#ifdef MB_NAVINT_DEBUG
		fprintf(stderr, "mb_navint_add:    Nav fix %d %f %f added\n", mb_io_ptr->nfix, lon_easting, lat_northing);
#endif

		if (verbose >= 4) {
			fprintf(stderr, "\ndbg4  Nav fix added to list by MBIO function <%s>\n", __func__);
			fprintf(stderr, "dbg4  New fix values:\n");
			fprintf(stderr, "dbg4       nfix:       %d\n", mb_io_ptr->nfix);
			fprintf(stderr, "dbg4       time_d:     %f\n", mb_io_ptr->fix_time_d[mb_io_ptr->nfix - 1]);
			fprintf(stderr, "dbg4       fix_lon:    %f\n", mb_io_ptr->fix_lon[mb_io_ptr->nfix - 1]);
			fprintf(stderr, "dbg4       fix_lat:    %f\n", mb_io_ptr->fix_lat[mb_io_ptr->nfix - 1]);
		}
	}

	/* assume success */
	int status = MB_SUCCESS;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
		fprintf(stderr, "\ndbg2  Current nav fix values:\n");
		for (int i = 0; i < mb_io_ptr->nfix; i++)
			fprintf(stderr, "dbg2       nav fix[%2d]:   %f %f %f\n", i, mb_io_ptr->fix_time_d[i], mb_io_ptr->fix_lon[i],
			        mb_io_ptr->fix_lat[i]);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/
/* 	function mb_navint_interp interpolates or extrapolates a
        nav fix from the internal list. */
int mb_navint_interp(int verbose, void *mbio_ptr, double time_d, double heading, double rawspeed, double *lon, double *lat,
                     double *speed, int *error) {
	double mtodeglon = 0.0;
	double mtodeglat = 0.0;
	double dx, dy, dt, dd;
	double factor, headingx, headingy;
	double speed_mps;
	int ifix = 0;
	int ifix0, ifix1;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
		fprintf(stderr, "dbg2       heading:    %f\n", heading);
		fprintf(stderr, "dbg2       rawspeed:   %f\n", rawspeed);
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  Current nav fix values:\n");
		for (int i = 0; i < mb_io_ptr->nfix; i++)
			fprintf(stderr, "dbg2       nav fix[%2d]:   %f %f %f\n", i, mb_io_ptr->fix_time_d[i], mb_io_ptr->fix_lon[i],
			        mb_io_ptr->fix_lat[i]);
	}

	/* get degrees to meters conversion if fix available */
	if (mb_io_ptr->nfix > 0) {
		mb_coor_scale(verbose, mb_io_ptr->fix_lat[mb_io_ptr->nfix - 1], &mtodeglon, &mtodeglat);
	}

	/* find location of time_d in the list arrays */
	if (mb_io_ptr->nfix > 1) {
		if (time_d <= mb_io_ptr->fix_time_d[0])
			ifix = 0;
		else if (time_d >= mb_io_ptr->fix_time_d[mb_io_ptr->nfix - 1])
			ifix = mb_io_ptr->nfix - 1;
		else {
			ifix = (mb_io_ptr->nfix - 1) * (time_d - mb_io_ptr->fix_time_d[0]) /
			       (mb_io_ptr->fix_time_d[mb_io_ptr->nfix - 1] - mb_io_ptr->fix_time_d[0]);
			while (time_d > mb_io_ptr->fix_time_d[ifix]) {
				ifix++;
			}
			while (time_d < mb_io_ptr->fix_time_d[ifix - 1]) {
				ifix--;
			}
		}
	}
	else if (mb_io_ptr->nfix == 1) {
		ifix = 0;
	}

	/* use raw speed if available */
	if (rawspeed > 0.0)
		*speed = rawspeed; /* km/hr */

	/* else get speed averaged over as many as 100 fixes */
	else if (mb_io_ptr->nfix > 1) {
		ifix0 = MAX(ifix - 50, 0);
		ifix1 = MIN(ifix + 50, mb_io_ptr->nfix - 1);
		dx = remainder(mb_io_ptr->fix_lon[ifix1] - mb_io_ptr->fix_lon[ifix0], 360.0) / mtodeglon;
		dy = (mb_io_ptr->fix_lat[ifix1] - mb_io_ptr->fix_lat[ifix0]) / mtodeglat;
		dt = mb_io_ptr->fix_time_d[ifix1] - mb_io_ptr->fix_time_d[ifix0];
		*speed = 3.6 * sqrt(dx * dx + dy * dy) / dt; /* km/hr */
	}

	/* else speed unknown */
	else
		*speed = 0.0;

	/* get speed in m/s */
	speed_mps = *speed / 3.6;

	int status = MB_SUCCESS;

	/* interpolate if possible */
	if (mb_io_ptr->nfix > 1 && (time_d >= mb_io_ptr->fix_time_d[0]) && (time_d <= mb_io_ptr->fix_time_d[mb_io_ptr->nfix - 1])) {
		factor = (time_d - mb_io_ptr->fix_time_d[ifix - 1]) / (mb_io_ptr->fix_time_d[ifix] - mb_io_ptr->fix_time_d[ifix - 1]);
		/* the short way from one longitude to the other, also across 180 degrees */
		*lon = mb_io_ptr->fix_lon[ifix - 1]
		       + factor * remainder(mb_io_ptr->fix_lon[ifix] - mb_io_ptr->fix_lon[ifix - 1], 360.0);
		*lat = mb_io_ptr->fix_lat[ifix - 1] + factor * (mb_io_ptr->fix_lat[ifix] - mb_io_ptr->fix_lat[ifix - 1]);
		status = MB_SUCCESS;
#ifdef MB_NAVINT_DEBUG
		fprintf(stderr, "mb_navint_interp: Nav  %f %f interpolated at fix %d of %d with factor:%f\n", *lon, *lat, ifix,
		        mb_io_ptr->nfix, factor);
#endif
	}

	/* extrapolate from last fix - note zero speed
	    results in just using the last fix */
	else if (mb_io_ptr->nfix > 1 && (time_d > mb_io_ptr->fix_time_d[mb_io_ptr->nfix - 1])) {
		/* extrapolated position using average speed */
		dd = (time_d - mb_io_ptr->fix_time_d[mb_io_ptr->nfix - 1]) * speed_mps; /* meters */
		headingx = sin(DTR * heading);
		headingy = cos(DTR * heading);
		*lon = mb_io_ptr->fix_lon[mb_io_ptr->nfix - 1] + headingx * mtodeglon * dd;
		*lat = mb_io_ptr->fix_lat[mb_io_ptr->nfix - 1] + headingy * mtodeglat * dd;
		status = MB_SUCCESS;
#ifdef MB_NAVINT_DEBUG
		fprintf(stderr, "mb_navint_interp: Nav %f %f extrapolated from last fix of %d with distance:%f and speed:%f\n", *lon,
		        *lat, mb_io_ptr->nfix, dd, speed_mps);
#endif
	}

	/* extrapolate from first fix - note zero speed
	    results in just using the first fix */
	else if (mb_io_ptr->nfix >= 1) {
		/* extrapolated position using average speed */
		dd = (time_d - mb_io_ptr->fix_time_d[0]) * speed_mps; /* meters */
		headingx = sin(DTR * heading);
		headingy = cos(DTR * heading);
		*lon = mb_io_ptr->fix_lon[0] + headingx * mtodeglon * dd;
		*lat = mb_io_ptr->fix_lat[0] + headingy * mtodeglat * dd;
		status = MB_SUCCESS;
#ifdef MB_NAVINT_DEBUG
		fprintf(stderr, "mb_navint_interp: Nav %f %f extrapolated from first fix of %d with distance %f and speed:%f\n", *lon,
		        *lat, mb_io_ptr->nfix, dd, speed_mps);
#endif
	}

	/* else no fix */
	else {
		*lon = 0.0;
		*lat = 0.0;
		*speed = 0.0;
		status = MB_FAILURE;
		*error = MB_ERROR_NOT_ENOUGH_DATA;
#ifdef MB_NAVINT_DEBUG
		fprintf(stderr, "mb_navint_interp: Nav zeroed\n");
#endif
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       lon:        %f\n", *lon);
		fprintf(stderr, "dbg2       lat:        %f\n", *lat);
		fprintf(stderr, "dbg2       speed:      %f\n", *speed);
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/
/* 	function mb_navint_prjinterp interpolates or extrapolates a
        nav fix from the internal list treating the position
        list as being in a projected coordinate system
        rather than in geographic lon lat. */
int mb_navint_prjinterp(int verbose, void *mbio_ptr, double time_d, double heading, double rawspeed, double *easting,
                        double *northing, double *speed, int *error) {
	double dx, dy, dt, dd;
	double factor, headingx, headingy;
	double speed_mps;
	int ifix = 0;
	int ifix0, ifix1;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
		fprintf(stderr, "dbg2       heading:    %f\n", heading);
		fprintf(stderr, "dbg2       rawspeed:   %f\n", rawspeed);
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  Current nav fix values:\n");
		for (int i = 0; i < mb_io_ptr->nfix; i++)
			fprintf(stderr, "dbg2       nav fix[%2d]:   %f %f %f\n", i, mb_io_ptr->fix_time_d[i], mb_io_ptr->fix_lon[i],
			        mb_io_ptr->fix_lat[i]);
	}

	/* find location of time_d in the list arrays */
	if (mb_io_ptr->nfix > 1) {
		if (time_d <= mb_io_ptr->fix_time_d[0])
			ifix = 0;
		else if (time_d >= mb_io_ptr->fix_time_d[mb_io_ptr->nfix - 1])
			ifix = mb_io_ptr->nfix - 1;
		else {
			ifix = (mb_io_ptr->nfix - 1) * (time_d - mb_io_ptr->fix_time_d[0]) /
			       (mb_io_ptr->fix_time_d[mb_io_ptr->nfix - 1] - mb_io_ptr->fix_time_d[0]);
			while (time_d > mb_io_ptr->fix_time_d[ifix]) {
				ifix++;
			}
			while (time_d < mb_io_ptr->fix_time_d[ifix - 1]) {
				ifix--;
			}
		}
	}
	else if (mb_io_ptr->nfix == 1) {
		ifix = 0;
	}

	/* use raw speed if available */
	if (rawspeed > 0.0)
		*speed = rawspeed; /* km/hr */

	/* else get speed averaged over as many as 100 fixes */
	else if (mb_io_ptr->nfix > 1) {
		ifix0 = MAX(ifix - 50, 0);
		ifix1 = MIN(ifix + 50, mb_io_ptr->nfix - 1);
		dx = (mb_io_ptr->fix_lon[ifix1] - mb_io_ptr->fix_lon[ifix0]);
		dy = (mb_io_ptr->fix_lat[ifix1] - mb_io_ptr->fix_lat[ifix0]);
		dt = mb_io_ptr->fix_time_d[ifix1] - mb_io_ptr->fix_time_d[ifix0];
		*speed = 3.6 * sqrt(dx * dx + dy * dy) / dt; /* km/hr */
	}

	/* else speed unknown */
	else
		*speed = 0.0;

	/* get speed in m/s */
	speed_mps = *speed / 3.6;

	int status = MB_SUCCESS;

	/* interpolate if possible */
	if (mb_io_ptr->nfix > 1 && (time_d >= mb_io_ptr->fix_time_d[0]) && (time_d <= mb_io_ptr->fix_time_d[mb_io_ptr->nfix - 1])) {
		factor = (time_d - mb_io_ptr->fix_time_d[ifix - 1]) / (mb_io_ptr->fix_time_d[ifix] - mb_io_ptr->fix_time_d[ifix - 1]);
		*easting = mb_io_ptr->fix_lon[ifix - 1] + factor * (mb_io_ptr->fix_lon[ifix] - mb_io_ptr->fix_lon[ifix - 1]);
		*northing = mb_io_ptr->fix_lat[ifix - 1] + factor * (mb_io_ptr->fix_lat[ifix] - mb_io_ptr->fix_lat[ifix - 1]);
		status = MB_SUCCESS;
#ifdef MB_NAVINT_DEBUG
		fprintf(stderr, "mb_navint_interp: Nav  %f %f interpolated at fix %d of %d with factor:%f\n", *easting, *northing, ifix,
		        mb_io_ptr->nfix, factor);
#endif
	}

	/* extrapolate from last fix - note zero speed
	    results in just using the last fix */
	else if (mb_io_ptr->nfix > 1 && (time_d > mb_io_ptr->fix_time_d[mb_io_ptr->nfix - 1])) {
		/* extrapolated position using average speed */
		dd = (time_d - mb_io_ptr->fix_time_d[mb_io_ptr->nfix - 1]) * speed_mps; /* meters */
		headingx = sin(DTR * heading);
		headingy = cos(DTR * heading);
		*easting = mb_io_ptr->fix_lon[mb_io_ptr->nfix - 1] + headingx * dd;
		*northing = mb_io_ptr->fix_lat[mb_io_ptr->nfix - 1] + headingy * dd;
		status = MB_SUCCESS;
#ifdef MB_NAVINT_DEBUG
		fprintf(stderr, "mb_navint_interp: Nav %f %f extrapolated from last fix of %d with distance:%f and speed:%f\n", *easting,
		        *northing, mb_io_ptr->nfix, dd, speed_mps);
#endif
	}

	/* extrapolate from first fix - note zero speed
	    results in just using the first fix */
	else if (mb_io_ptr->nfix >= 1) {
		/* extrapolated position using average speed */
		dd = (time_d - mb_io_ptr->fix_time_d[0]) * speed_mps; /* meters */
		headingx = sin(DTR * heading);
		headingy = cos(DTR * heading);
		*easting = mb_io_ptr->fix_lon[0] + headingx * dd;
		*northing = mb_io_ptr->fix_lat[0] + headingy * dd;
		status = MB_SUCCESS;
#ifdef MB_NAVINT_DEBUG
		fprintf(stderr, "mb_navint_interp: Nav %f %f extrapolated from first fix of %d with distance %f and speed:%f\n", *easting,
		        *northing, mb_io_ptr->nfix, dd, speed_mps);
#endif
	}

	/* else no fix */
	else {
		*easting = 0.0;
		*northing = 0.0;
		*speed = 0.0;
		status = MB_FAILURE;
		*error = MB_ERROR_NOT_ENOUGH_DATA;
#ifdef MB_NAVINT_DEBUG
		fprintf(stderr, "mb_navint_interp: Nav zeroed\n");
#endif
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       easting:    %f\n", *easting);
		fprintf(stderr, "dbg2       northing:   %f\n", *northing);
		fprintf(stderr, "dbg2       speed:      %f\n", *speed);
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/
/* 	function mb_attint_add adds a attitude fix to the internal
        list used for interpolation/extrapolation. */
int mb_attint_add(int verbose, void *mbio_ptr, double time_d, double heave, double roll, double pitch, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
		fprintf(stderr, "dbg2       heave:      %f\n", heave);
		fprintf(stderr, "dbg2       roll:       %f\n", roll);
		fprintf(stderr, "dbg2       pitch:      %f\n", pitch);
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	/* apply platform-based sensor sign-flip calibration, if a platform model is loaded */
	if (mb_io_ptr->platform_initialized && mb_io_ptr->platformptr != NULL) {
		mb_platform_apply_flipsign_attitude(verbose, mb_io_ptr->platformptr, &roll, &pitch, error);
	}

	/* add another attitude fix only if time stamp has changed */
	if (mb_io_ptr->nattitude == 0 || (time_d > mb_io_ptr->attitude_time_d[mb_io_ptr->nattitude - 1])) {
		/* if list if full make room for another attitude fix */
		if (mb_io_ptr->nattitude >= MB_ASYNCH_SAVE_MAX) {
			int shift = MB_ASYNCH_SAVE_MAX / 2;
			for (int i = 0; i < mb_io_ptr->nattitude - shift; i++) {
				mb_io_ptr->attitude_time_d[i] = mb_io_ptr->attitude_time_d[i  + shift];
				mb_io_ptr->attitude_heave[i] = mb_io_ptr->attitude_heave[i  + shift];
				mb_io_ptr->attitude_roll[i] = mb_io_ptr->attitude_roll[i  + shift];
				mb_io_ptr->attitude_pitch[i] = mb_io_ptr->attitude_pitch[i  + shift];
			}
			mb_io_ptr->nattitude -= shift;
		}

		/* add new fix to list */
		mb_io_ptr->attitude_time_d[mb_io_ptr->nattitude] = time_d;
		mb_io_ptr->attitude_heave[mb_io_ptr->nattitude] = heave;
		mb_io_ptr->attitude_roll[mb_io_ptr->nattitude] = roll;
		mb_io_ptr->attitude_pitch[mb_io_ptr->nattitude] = pitch;
		mb_io_ptr->nattitude++;
#ifdef MB_ATTINT_DEBUG
		fprintf(stderr, "mb_attint_add:    Attitude fix %d time_d:%f roll:%f pitch:%f heave:%f added\n", mb_io_ptr->nattitude,
		        time_d, roll, pitch, heave);
#endif

		if (verbose >= 4) {
			fprintf(stderr, "\ndbg4  Attitude fix added to list by MBIO function <%s>\n", __func__);
			fprintf(stderr, "dbg4  New fix values:\n");
			fprintf(stderr, "dbg4       nattitude:       %d\n", mb_io_ptr->nattitude);
			fprintf(stderr, "dbg4       time_d:     %f\n", mb_io_ptr->attitude_time_d[mb_io_ptr->nattitude - 1]);
			fprintf(stderr, "dbg4       attitude_heave:    %f\n", mb_io_ptr->attitude_heave[mb_io_ptr->nattitude - 1]);
			fprintf(stderr, "dbg4       attitude_roll:     %f\n", mb_io_ptr->attitude_roll[mb_io_ptr->nattitude - 1]);
			fprintf(stderr, "dbg4       attitude_pitch:    %f\n", mb_io_ptr->attitude_pitch[mb_io_ptr->nattitude - 1]);
		}
	}

	/* assume success */
	const int status = MB_SUCCESS;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/
/* 	function mb_attint_nadd adds multiple attitude fixes to the internal
        list used for interpolation/extrapolation. */
int mb_attint_nadd(int verbose, void *mbio_ptr, int nsamples, double *time_d, double *heave, double *roll, double *pitch,
                   int *error) {

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       nsamples:   %d\n", nsamples);
		for (int i = 0; i < nsamples; i++) {
			fprintf(stderr, "dbg2       %d time_d:%f heave:%f roll:%f pitch:%f\n", i, time_d[i], heave[i], roll[i], pitch[i]);
		}
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	/* if necessary make room for attitude fixes */
	if (mb_io_ptr->nattitude + nsamples >= MB_ASYNCH_SAVE_MAX) {
		int shift = MB_ASYNCH_SAVE_MAX / 2;
		if (mb_io_ptr->nattitude - shift + nsamples >= MB_ASYNCH_SAVE_MAX)
			shift = mb_io_ptr->nattitude + nsamples - MB_ASYNCH_SAVE_MAX;
		for (int i = 0; i < mb_io_ptr->nattitude - shift; i++) {
			mb_io_ptr->attitude_time_d[i] = mb_io_ptr->attitude_time_d[i + shift];
			mb_io_ptr->attitude_heave[i] = mb_io_ptr->attitude_heave[i + shift];
			mb_io_ptr->attitude_roll[i] = mb_io_ptr->attitude_roll[i + shift];
			mb_io_ptr->attitude_pitch[i] = mb_io_ptr->attitude_pitch[i + shift];
		}
		mb_io_ptr->nattitude = mb_io_ptr->nattitude - shift;
	}

	/* apply platform-based sensor sign-flip calibration, if a platform model is loaded */
	const bool apply_flipsign_attitude = (mb_io_ptr->platform_initialized && mb_io_ptr->platformptr != NULL);

	/* add fixes */
	for (int i = 0; i < nsamples; i++) {
		double roll_i = roll[i];
		double pitch_i = pitch[i];
		if (apply_flipsign_attitude) {
			mb_platform_apply_flipsign_attitude(verbose, mb_io_ptr->platformptr, &roll_i, &pitch_i, error);
		}

		/* add new fix to list */
		mb_io_ptr->attitude_time_d[mb_io_ptr->nattitude] = time_d[i];
		mb_io_ptr->attitude_heave[mb_io_ptr->nattitude] = heave[i];
		mb_io_ptr->attitude_roll[mb_io_ptr->nattitude] = roll_i;
		mb_io_ptr->attitude_pitch[mb_io_ptr->nattitude] = pitch_i;
#ifdef MB_ATTINT_DEBUG
		fprintf(stderr, "mb_attint_add:    Attitude fix %d of %d: time:%f roll:%f pitch:%f heave:%f added\n", i,
		        mb_io_ptr->nattitude, time_d[i], roll_i, pitch_i, heave[i]);
#endif
		mb_io_ptr->nattitude++;

		if (verbose >= 4) {
			fprintf(stderr, "\ndbg4  Attitude fixes added to list by MBIO function <%s>\n", __func__);
			fprintf(stderr, "dbg4  New fix values:\n");
			fprintf(stderr, "dbg4       nattitude:       %d\n", mb_io_ptr->nattitude);
			fprintf(stderr, "dbg4       time_d:     %f\n", mb_io_ptr->attitude_time_d[mb_io_ptr->nattitude - 1]);
			fprintf(stderr, "dbg4       attitude_heave:    %f\n", mb_io_ptr->attitude_heave[mb_io_ptr->nattitude - 1]);
			fprintf(stderr, "dbg4       attitude_roll:     %f\n", mb_io_ptr->attitude_roll[mb_io_ptr->nattitude - 1]);
			fprintf(stderr, "dbg4       attitude_pitch:    %f\n", mb_io_ptr->attitude_pitch[mb_io_ptr->nattitude - 1]);
		}
	}

	/* assume success */
	const int status = MB_SUCCESS;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/
/* 	function mb_attint_interp interpolates or extrapolates a
        attitude fix from the internal list. */
int mb_attint_interp(int verbose, void *mbio_ptr, double time_d, double *heave, double *roll, double *pitch, int *error) {
	double factor;
	int ifix;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	int status = MB_SUCCESS;

	/* interpolate if possible */
	if (mb_io_ptr->nattitude > 1 && (mb_io_ptr->attitude_time_d[mb_io_ptr->nattitude - 1] >= time_d) &&
	    (mb_io_ptr->attitude_time_d[0] <= time_d)) {
		/* get interpolated position */
		ifix = (mb_io_ptr->nattitude - 1) * (time_d - mb_io_ptr->attitude_time_d[0]) /
		       (mb_io_ptr->attitude_time_d[mb_io_ptr->nattitude - 1] - mb_io_ptr->attitude_time_d[0]);
		while (time_d > mb_io_ptr->attitude_time_d[ifix])
			ifix++;
		while (time_d < mb_io_ptr->attitude_time_d[ifix - 1])
			ifix--;

		factor = (time_d - mb_io_ptr->attitude_time_d[ifix - 1]) /
		         (mb_io_ptr->attitude_time_d[ifix] - mb_io_ptr->attitude_time_d[ifix - 1]);
		*heave = mb_io_ptr->attitude_heave[ifix - 1] +
		         factor * (mb_io_ptr->attitude_heave[ifix] - mb_io_ptr->attitude_heave[ifix - 1]);
		*roll =
		    mb_io_ptr->attitude_roll[ifix - 1] + factor * (mb_io_ptr->attitude_roll[ifix] - mb_io_ptr->attitude_roll[ifix - 1]);
		*pitch = mb_io_ptr->attitude_pitch[ifix - 1] +
		         factor * (mb_io_ptr->attitude_pitch[ifix] - mb_io_ptr->attitude_pitch[ifix - 1]);
		status = MB_SUCCESS;
#ifdef MB_ATTINT_DEBUG
		fprintf(stderr,
		        "mb_attint_interp: Attitude time_d:%f roll:%f pitch:%f heave:%f interpolated at fix %d of %d with factor:%f\n",
		        time_d, *roll, *pitch, *heave, ifix, mb_io_ptr->nattitude, factor);
#endif
	}

	/* extrapolate from last fix */
	else if (mb_io_ptr->nattitude > 1 && (mb_io_ptr->attitude_time_d[mb_io_ptr->nattitude - 1] < time_d)) {
		/* extrapolated position using average speed */
		*heave = mb_io_ptr->attitude_heave[mb_io_ptr->nattitude - 1];
		*roll = mb_io_ptr->attitude_roll[mb_io_ptr->nattitude - 1];
		*pitch = mb_io_ptr->attitude_pitch[mb_io_ptr->nattitude - 1];
		status = MB_SUCCESS;
#ifdef MB_ATTINT_DEBUG
		fprintf(stderr, "mb_attint_interp: Attitude time_d:%f roll:%f pitch:%f heave:%f extrapolated from last fix of %d\n",
		        time_d, *roll, *pitch, *heave, mb_io_ptr->nattitude);
#endif
	}

	/* extrapolate from first fix */
	else if (mb_io_ptr->nattitude >= 1) {
		*heave = mb_io_ptr->attitude_heave[0];
		*roll = mb_io_ptr->attitude_roll[0];
		*pitch = mb_io_ptr->attitude_pitch[0];
		status = MB_SUCCESS;
#ifdef MB_ATTINT_DEBUG
		fprintf(stderr, "mb_attint_interp: Attitude time_d:%f roll:%f pitch:%f heave:%f extrapolated from first fix of %d\n",
		        time_d, *roll, *pitch, *heave, mb_io_ptr->nattitude);
#endif
	}

	/* else no fix */
	else {
		*heave = 0.0;
		*roll = 0.0;
		*pitch = 0.0;
		status = MB_FAILURE;
		*error = MB_ERROR_NOT_ENOUGH_DATA;
#ifdef MB_ATTINT_DEBUG
		fprintf(stderr, "mb_attint_interp: Attitude zeroed\n");
#endif
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       heave:        %f\n", *heave);
		fprintf(stderr, "dbg2       roll:         %f\n", *roll);
		fprintf(stderr, "dbg2       pitch:        %f\n", *pitch);
		fprintf(stderr, "dbg2       error:        %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:       %d\n", status);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/
/* 	function mb_hedint_add adds a heading fix to the internal
        list used for interpolation/extrapolation. */
int mb_hedint_add(int verbose, void *mbio_ptr, double time_d, double heading, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
		fprintf(stderr, "dbg2       heading:    %f\n", heading);
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	/* apply platform-based sensor sign-flip calibration, if a platform model is loaded */
	if (mb_io_ptr->platform_initialized && mb_io_ptr->platformptr != NULL) {
		mb_platform_apply_flipsign_heading(verbose, mb_io_ptr->platformptr, &heading, error);
	}

	/* add another fix only if time stamp has changed */
	if (mb_io_ptr->nheading == 0 || (time_d > mb_io_ptr->heading_time_d[mb_io_ptr->nheading - 1])) {
		/* if list if full make room for another heading fix */
		if (mb_io_ptr->nheading >= MB_ASYNCH_SAVE_MAX) {
			int shift = MB_ASYNCH_SAVE_MAX / 2;
			for (int i = 0; i < mb_io_ptr->nheading - shift; i++) {
				mb_io_ptr->heading_time_d[i] = mb_io_ptr->heading_time_d[i + shift];
				mb_io_ptr->heading_heading[i] = mb_io_ptr->heading_heading[i + shift];
			}
			mb_io_ptr->nheading -= shift;
		}

		/* add new fix to list */
		mb_io_ptr->heading_time_d[mb_io_ptr->nheading] = time_d;
		mb_io_ptr->heading_heading[mb_io_ptr->nheading] = heading;
		mb_io_ptr->nheading++;
#ifdef MB_HEDINT_DEBUG
		fprintf(stderr, "mb_hedint_add:    Heading fix %d %f added\n", mb_io_ptr->nheading, heading);
#endif

		if (verbose >= 4) {
			fprintf(stderr, "\ndbg4  Heading fix added to list by MBIO function <%s>\n", __func__);
			fprintf(stderr, "dbg4  New fix values:\n");
			fprintf(stderr, "dbg4       nheading:       %d\n", mb_io_ptr->nheading);
			fprintf(stderr, "dbg4       time_d:     %f\n", mb_io_ptr->heading_time_d[mb_io_ptr->nheading - 1]);
			fprintf(stderr, "dbg4       heading_heading:  %f\n", mb_io_ptr->heading_heading[mb_io_ptr->nheading - 1]);
		}
	}

	/* assume success */
	const int status = MB_SUCCESS;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/
/* 	function mb_hedint_nadd adds multiple heading fixes to the internal
        list used for interpolation/extrapolation. */
int mb_hedint_nadd(int verbose, void *mbio_ptr, int nsamples, double *time_d, double *heading, int *error) {

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       nsamples:   %d\n", nsamples);
		for (int i = 0; i < nsamples; i++) {
			fprintf(stderr, "dbg2       %d time_d:%f heading:%f\n", i, time_d[i], heading[i]);
		}
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	/* if necessary make room for heading fixes */
	if (mb_io_ptr->nheading + nsamples >= MB_ASYNCH_SAVE_MAX) {
		int shift = MB_ASYNCH_SAVE_MAX / 2;
		if (mb_io_ptr->nheading - shift + nsamples >= MB_ASYNCH_SAVE_MAX)
			shift = mb_io_ptr->nheading + nsamples - MB_ASYNCH_SAVE_MAX;
		for (int i = 0; i < mb_io_ptr->nheading - shift; i++) {
			mb_io_ptr->heading_time_d[i] = mb_io_ptr->heading_time_d[i + shift];
			mb_io_ptr->heading_heading[i] = mb_io_ptr->heading_heading[i + shift];
		}
		mb_io_ptr->nheading = mb_io_ptr->nheading - shift;
	}

	/* apply platform-based sensor sign-flip calibration, if a platform model is loaded */
	const bool apply_flipsign_heading = (mb_io_ptr->platform_initialized && mb_io_ptr->platformptr != NULL);

	/* add fixes */
	for (int i = 0; i < nsamples; i++) {
		double heading_i = heading[i];
		if (apply_flipsign_heading) {
			mb_platform_apply_flipsign_heading(verbose, mb_io_ptr->platformptr, &heading_i, error);
		}

		/* add new fix to list */
		mb_io_ptr->heading_time_d[mb_io_ptr->nheading] = time_d[i];
		mb_io_ptr->heading_heading[mb_io_ptr->nheading] = heading_i;
#ifdef MB_HEDINT_DEBUG
		fprintf(stderr, "mb_hedint_nadd:    Heading fix %d of %d: %f added\n", i, mb_io_ptr->nheading, heading_i);
#endif
		mb_io_ptr->nheading++;

		if (verbose >= 4) {
			fprintf(stderr, "\ndbg4  Heading fixes added to list by MBIO function <%s>\n", __func__);
			fprintf(stderr, "dbg4  New fix values:\n");
			fprintf(stderr, "dbg4       nheading:       %d\n", mb_io_ptr->nheading);
			fprintf(stderr, "dbg4       time_d:          %f\n", mb_io_ptr->heading_time_d[mb_io_ptr->nheading - 1]);
			fprintf(stderr, "dbg4       heading_heading: %f\n", mb_io_ptr->heading_heading[mb_io_ptr->nheading - 1]);
		}
	}

	/* assume success */
	int status = MB_SUCCESS;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/
/* 	function mb_hedint_interp interpolates or extrapolates a
        heading fix from the internal list. */
int mb_hedint_interp(int verbose, void *mbio_ptr, double time_d, double *heading, int *error) {
	double factor;
	int ifix;
	double heading1, heading2;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	int status = MB_SUCCESS;

	/* interpolate if possible */
	if (mb_io_ptr->nheading > 1 && (mb_io_ptr->heading_time_d[mb_io_ptr->nheading - 1] >= time_d) &&
	    (mb_io_ptr->heading_time_d[0] <= time_d)) {
		/* get interpolated heading */
		ifix = (mb_io_ptr->nheading - 1) * (time_d - mb_io_ptr->heading_time_d[0]) /
		       (mb_io_ptr->heading_time_d[mb_io_ptr->nheading - 1] - mb_io_ptr->heading_time_d[0]);
		while (time_d > mb_io_ptr->heading_time_d[ifix])
			ifix++;
		while (time_d < mb_io_ptr->heading_time_d[ifix - 1])
			ifix--;

		factor = (time_d - mb_io_ptr->heading_time_d[ifix - 1]) /
		         (mb_io_ptr->heading_time_d[ifix] - mb_io_ptr->heading_time_d[ifix - 1]);
		heading1 = mb_io_ptr->heading_heading[ifix - 1];
		heading2 = mb_io_ptr->heading_heading[ifix];
		if (heading2 - heading1 > 180.0)
			heading2 -= 360.0;
		else if (heading2 - heading1 < -180.0)
			heading2 += 360.0;
		*heading = heading1 + factor * (heading2 - heading1);
		if (*heading < 0.0)
			*heading += 360.0;
		else if (*heading > 360.0)
			*heading -= 360.0;
		status = MB_SUCCESS;
#ifdef MB_HEDINT_DEBUG
		fprintf(stderr, "mb_hedint_interp: Heading %f interpolated at value %d of %d with factor:%f\n", *heading, ifix,
		        mb_io_ptr->nheading, factor);
#endif
	}

	/* extrapolate from last fix */
	else if (mb_io_ptr->nheading > 1 && (mb_io_ptr->heading_time_d[mb_io_ptr->nheading - 1] < time_d)) {
		/* extrapolated heading using average speed */
		*heading = mb_io_ptr->heading_heading[mb_io_ptr->nheading - 1];
		status = MB_SUCCESS;
#ifdef MB_HEDINT_DEBUG
		fprintf(stderr, "mb_hedint_interp: Heading %f taken from last value of %d\n", *heading, mb_io_ptr->nheading);
#endif
	}

	/* extrapolate from first fix */
	else if (mb_io_ptr->nheading >= 1) {
		*heading = mb_io_ptr->heading_heading[0];
		status = MB_SUCCESS;
#ifdef MB_HEDINT_DEBUG
		fprintf(stderr, "mb_hedint_interp: Heading %f taken from first value of %d\n", *heading, mb_io_ptr->nheading);
#endif
	}

	/* else no fix */
	else {
		*heading = 0.0;
		status = MB_FAILURE;
		*error = MB_ERROR_NOT_ENOUGH_DATA;
#ifdef MB_HEDINT_DEBUG
		fprintf(stderr, "mb_hedint_interp: Heading zeroed\n");
#endif
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       heading:      %f\n", *heading);
		fprintf(stderr, "dbg2       error:        %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:       %d\n", status);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/
/* 	function mb_depint_add adds a sonar depth fix to the internal
        list used for interpolation/extrapolation. */
int mb_depint_add(int verbose, void *mbio_ptr, double time_d, double sensordepth, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
		fprintf(stderr, "dbg2       sensordepth: %f\n", sensordepth);
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	/* add another fix only if time stamp has changed */
	if (mb_io_ptr->nsensordepth == 0 || (time_d > mb_io_ptr->sensordepth_time_d[mb_io_ptr->nsensordepth - 1])) {
		/* if list if full make room for another sensordepth fix */
		if (mb_io_ptr->nsensordepth >= MB_ASYNCH_SAVE_MAX) {
			int shift = MB_ASYNCH_SAVE_MAX / 2;
			for (int i = 0; i < mb_io_ptr->nsensordepth - shift; i++) {
				mb_io_ptr->sensordepth_time_d[i] = mb_io_ptr->sensordepth_time_d[i + shift];
				mb_io_ptr->sensordepth_sensordepth[i] = mb_io_ptr->sensordepth_sensordepth[i + shift];
			}
			mb_io_ptr->nsensordepth -= shift;
		}

		/* add new fix to list */
		mb_io_ptr->sensordepth_time_d[mb_io_ptr->nsensordepth] = time_d;
		mb_io_ptr->sensordepth_sensordepth[mb_io_ptr->nsensordepth] = sensordepth;
		mb_io_ptr->nsensordepth++;
#ifdef MB_DEPINT_DEBUG
		fprintf(stderr, "mb_depint_add:    sensordepth fix %d %f added\n", mb_io_ptr->nsensordepth, sensordepth);
#endif

		if (verbose >= 4) {
			fprintf(stderr, "\ndbg4  Sonar depth fix added to list by MBIO function <%s>\n", __func__);
			fprintf(stderr, "dbg4  New fix values:\n");
			fprintf(stderr, "dbg4       nsensordepth:       %d\n", mb_io_ptr->nsensordepth);
			fprintf(stderr, "dbg4       time_d:     %f\n", mb_io_ptr->sensordepth_time_d[mb_io_ptr->nsensordepth - 1]);
			fprintf(stderr, "dbg4       sensordepth_sensordepth:  %f\n",
			        mb_io_ptr->sensordepth_sensordepth[mb_io_ptr->nsensordepth - 1]);
		}
	}

	/* assume success */
	const int status = MB_SUCCESS;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/
/* 	function mb_depint_interp interpolates or extrapolates a
        sonar depth fix from the internal list. */
int mb_depint_interp(int verbose, void *mbio_ptr, double time_d, double *sensordepth, int *error) {
	double factor;
	int ifix;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	int status = MB_SUCCESS;

	/* interpolate if possible */
	if (mb_io_ptr->nsensordepth > 1 && (mb_io_ptr->sensordepth_time_d[mb_io_ptr->nsensordepth - 1] >= time_d) &&
	    (mb_io_ptr->sensordepth_time_d[0] <= time_d)) {
		/* get interpolated position */
		ifix = (mb_io_ptr->nsensordepth - 1) * (time_d - mb_io_ptr->sensordepth_time_d[0]) /
		       (mb_io_ptr->sensordepth_time_d[mb_io_ptr->nsensordepth - 1] - mb_io_ptr->sensordepth_time_d[0]);
		while (time_d > mb_io_ptr->sensordepth_time_d[ifix])
			ifix++;
		while (time_d < mb_io_ptr->sensordepth_time_d[ifix - 1])
			ifix--;

		factor = (time_d - mb_io_ptr->sensordepth_time_d[ifix - 1]) /
		         (mb_io_ptr->sensordepth_time_d[ifix] - mb_io_ptr->sensordepth_time_d[ifix - 1]);
		*sensordepth = mb_io_ptr->sensordepth_sensordepth[ifix - 1] +
		              factor * (mb_io_ptr->sensordepth_sensordepth[ifix] - mb_io_ptr->sensordepth_sensordepth[ifix - 1]);
		status = MB_SUCCESS;
#ifdef MB_DEPINT_DEBUG
		fprintf(stderr, "mb_depint_interp: sensordepth %f interpolated at fix %d of %d with factor:%f\n", *sensordepth, ifix,
		        mb_io_ptr->nsensordepth, factor);
#endif
	}

	/* extrapolate from last value */
	else if (mb_io_ptr->nsensordepth > 1 && (mb_io_ptr->sensordepth_time_d[mb_io_ptr->nsensordepth - 1] < time_d)) {
		/* extrapolated depth using last value */
		*sensordepth = mb_io_ptr->sensordepth_sensordepth[mb_io_ptr->nsensordepth - 1];
		status = MB_SUCCESS;
#ifdef MB_DEPINT_DEBUG
		fprintf(stderr, "mb_depint_interp: sensordepth %f extrapolated from last fix of %d\n", *sensordepth,
		        mb_io_ptr->nsensordepth);
#endif
	}

	/* extrapolate from first fix */
	else if (mb_io_ptr->nsensordepth >= 1) {
		*sensordepth = mb_io_ptr->sensordepth_sensordepth[0];
		status = MB_SUCCESS;
#ifdef MB_DEPINT_DEBUG
		fprintf(stderr, "mb_depint_interp: sensordepth %f extrapolated from first fix of %d\n", *sensordepth,
		        mb_io_ptr->nsensordepth);
#endif
	}

	/* else no fix */
	else {
		*sensordepth = 0.0;
		status = MB_FAILURE;
		*error = MB_ERROR_NOT_ENOUGH_DATA;
#ifdef MB_DEPINT_DEBUG
		fprintf(stderr, "mb_depint_interp: sensordepth zeroed\n");
#endif
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       sensordepth:   %f\n", *sensordepth);
		fprintf(stderr, "dbg2       error:        %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:       %d\n", status);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/
/* 	function mb_altint_add adds a heading fix to the internal
        list used for interpolation/extrapolation. */
int mb_altint_add(int verbose, void *mbio_ptr, double time_d, double altitude, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
		fprintf(stderr, "dbg2       altitude:   %f\n", altitude);
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	/* add another fix only if time stamp has changed */
	if (mb_io_ptr->naltitude == 0 || (time_d > mb_io_ptr->altitude_time_d[mb_io_ptr->naltitude - 1])) {
		/* if list if full make room for another altitude fix */
		if (mb_io_ptr->naltitude >= MB_ASYNCH_SAVE_MAX) {
			int shift = MB_ASYNCH_SAVE_MAX / 2;
			for (int i = 0; i < mb_io_ptr->naltitude - shift; i++) {
				mb_io_ptr->altitude_time_d[i] = mb_io_ptr->altitude_time_d[i + shift];
				mb_io_ptr->altitude_altitude[i] = mb_io_ptr->altitude_altitude[i + shift];
			}
			mb_io_ptr->naltitude -= shift;
		}

		/* add new fix to list */
		mb_io_ptr->altitude_time_d[mb_io_ptr->naltitude] = time_d;
		mb_io_ptr->altitude_altitude[mb_io_ptr->naltitude] = altitude;
		mb_io_ptr->naltitude++;
#ifdef MB_ALTINT_DEBUG
		fprintf(stderr, "mb_altint_add:    altitude fix %d %f added\n", mb_io_ptr->naltitude, altitude);
#endif

		if (verbose >= 4) {
			fprintf(stderr, "\ndbg4  Altitude fix added to list by MBIO function <%s>\n", __func__);
			fprintf(stderr, "dbg4  New fix values:\n");
			fprintf(stderr, "dbg4       naltitude:       %d\n", mb_io_ptr->naltitude);
			fprintf(stderr, "dbg4       time_d:     %f\n", mb_io_ptr->altitude_time_d[mb_io_ptr->naltitude - 1]);
			fprintf(stderr, "dbg4       altitude_altitude:  %f\n", mb_io_ptr->altitude_altitude[mb_io_ptr->naltitude - 1]);
		}
	}

	/* assume success */
	const int status = MB_SUCCESS;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       error:      %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:     %d\n", status);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/
/* 	function mb_altint_interp interpolates or extrapolates a
        altitude fix from the internal list. */
int mb_altint_interp(int verbose, void *mbio_ptr, double time_d, double *altitude, int *error) {
	double factor;
	int ifix;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:    %d\n", verbose);
		fprintf(stderr, "dbg2       mbio_ptr:   %p\n", (void *)mbio_ptr);
		fprintf(stderr, "dbg2       time_d:     %f\n", time_d);
	}

	/* get pointers to mbio descriptor and data structures */
	struct mb_io_struct *mb_io_ptr = (struct mb_io_struct *)mbio_ptr;

	int status = MB_SUCCESS;

	/* interpolate if possible */
	if (mb_io_ptr->naltitude > 1 && (mb_io_ptr->altitude_time_d[mb_io_ptr->naltitude - 1] >= time_d) &&
	    (mb_io_ptr->altitude_time_d[0] <= time_d)) {
		/* get interpolated position */
		ifix = (mb_io_ptr->naltitude - 1) * (time_d - mb_io_ptr->altitude_time_d[0]) /
		       (mb_io_ptr->altitude_time_d[mb_io_ptr->naltitude - 1] - mb_io_ptr->altitude_time_d[0]);
		while (time_d > mb_io_ptr->altitude_time_d[ifix])
			ifix++;
		while (time_d < mb_io_ptr->fix_time_d[ifix - 1])
			ifix--;

		factor = (time_d - mb_io_ptr->altitude_time_d[ifix - 1]) /
		         (mb_io_ptr->altitude_time_d[ifix] - mb_io_ptr->altitude_time_d[ifix - 1]);
		*altitude = mb_io_ptr->altitude_altitude[ifix - 1] +
		            factor * (mb_io_ptr->altitude_altitude[ifix] - mb_io_ptr->altitude_altitude[ifix - 1]);
		status = MB_SUCCESS;
#ifdef MB_ALTINT_DEBUG
		fprintf(stderr, "mb_altint_interp: altitude %f interpolated at fix %d of %d with factor:%f\n", *altitude, ifix,
		        mb_io_ptr->naltitude, factor);
#endif
	}

	/* extrapolate from last fix */
	else if (mb_io_ptr->naltitude > 1 && (mb_io_ptr->altitude_time_d[mb_io_ptr->naltitude - 1] < time_d)) {
		/* extrapolated position using average speed */
		*altitude = mb_io_ptr->altitude_altitude[mb_io_ptr->naltitude - 1];
		status = MB_SUCCESS;
#ifdef MB_ALTINT_DEBUG
		fprintf(stderr, "mb_altint_interp: altitude %f extrapolated from last fix of %d\n", *altitude, mb_io_ptr->naltitude);
#endif
	}

	/* extrapolate from first fix */
	else if (mb_io_ptr->naltitude >= 1) {
		*altitude = mb_io_ptr->altitude_altitude[0];
		status = MB_SUCCESS;
#ifdef MB_ALTINT_DEBUG
		fprintf(stderr, "mb_altint_interp: altitude %f extrapolated from first fix of %d\n", *altitude, mb_io_ptr->naltitude);
#endif
	}

	/* else no fix */
	else {
		*altitude = 0.0;
		status = MB_FAILURE;
		*error = MB_ERROR_NOT_ENOUGH_DATA;
#ifdef MB_ALTINT_DEBUG
		fprintf(stderr, "mb_altint_interp: altitude zeroed\n");
#endif
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       altitude:     %f\n", *altitude);
		fprintf(stderr, "dbg2       error:        %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:       %d\n", status);
	}

	/* return success */
	return (status);
}

/*--------------------------------------------------------------------*/

/* 	Get a field of an NMEA 0183 sentence, whose fields are separated by commas and end
	before the checksum. Field 0 is the name of the sentence. A field that the sentence
	does not have is empty. */
static void mb_nmea_field(const char *sentence, int ifield, char *field, size_t size) {
	for (int i = 0; i < ifield && sentence != NULL; i++) {
		sentence = strchr(sentence, ',');
		if (sentence != NULL)
			sentence++;
	}
	if (sentence == NULL)
		sentence = "";
	snprintf(field, size, "%.*s", (int)strcspn(sentence, ",*\r\n"), sentence);
}

/* 	Check the NMEA 0183 sentence of a line, which starts with "$". The checksum after the "*"
	is the exclusive or of all characters between the "$" and the "*". It is wrong if
	characters were lost or changed. A sentence without checksum cannot be checked. */
static bool mb_nmea_intact(const char *line) {
	const char *end = strchr(line, '*');
	if (end == NULL)
		return true;
	unsigned int checksum = 0;
	for (const char *c = line + 1; c < end; c++)
		checksum ^= (unsigned char)*c;
	char hex[3];
	snprintf(hex, sizeof(hex), "%.2s", end + 1);
	char *hex_end;
	return strtoul(hex, &hex_end, 16) == checksum && hex_end == &hex[2];
}

/* 	Convert a latitude or longitude of an NMEA 0183 sentence (degrees * 100 + minutes)
	to decimal degrees */
static double mb_nmea_degrees(const char *field) {
	const double value = strtod(field, NULL);
	const double degrees = floor(value / 100.0);
	return degrees + (value - 100.0 * degrees) / 60.0;
}

/* 	Convert a time of an NMEA 0183 sentence (hours * 10000 + minutes * 100 + seconds)
	to seconds */
static double mb_nmea_seconds(const char *field) {
	const double value = strtod(field, NULL);
	const double hours = floor(value / 10000.0);
	const double minutes = floor((value - 10000.0 * hours) / 100.0);
	return 3600.0 * hours + 60.0 * minutes + value - 10000.0 * hours - 100.0 * minutes;
}

/*--------------------------------------------------------------------*/
/* 	function mb_nmea_position reads one line of a navigation file with NMEA 0183
	sentences, and returns the position if it is a GLL sentence (navigation format
	MB_PR_NAV_FORMAT_NMEAGLL) or a GGA sentence (MB_PR_NAV_FORMAT_NMEAGGA) with a
	valid position. These sentences have the time of the day. The date is the one for
	which this time is nearest to that of the last position, or of the ZDA or UNX sentence
	(hhmmss.ss,dd,mm,yyyy) if this came later. A DAT sentence (yyyymmdd) also gives the
	date. A position without time has the time of the last ZDA or UNX
	sentence. The arguments clock_time_d and earliest_time_d keep the time of the last
	ZDA or UNX sentence and the earliest possible time of the next position (seconds
	since 1970) from one line to the next; both have to be -1.0 before the first line.
	Sentences with a wrong checksum are skipped. The return value is MB_FAILURE for all
	lines that give no position. */
int mb_nmea_position(int verbose, const char *line, int nav_format, double *clock_time_d, double *earliest_time_d,
                     double *time_d, double *lon, double *lat, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                %d\n", verbose);
		fprintf(stderr, "dbg2       line:                   %s\n", line);
		fprintf(stderr, "dbg2       nav_format:             %d\n", nav_format);
		fprintf(stderr, "dbg2       clock_time_d:           %f\n", *clock_time_d);
		fprintf(stderr, "dbg2       earliest_time_d:        %f\n", *earliest_time_d);
	}

	int status = MB_FAILURE;
	*error = MB_ERROR_NO_ERROR;
	char name[16];
	mb_nmea_field(line, 0, name, sizeof(name));
	const char *sentence = name[0] == '$' && strlen(name) == 6 && mb_nmea_intact(line) ? &name[3] : "";
	const bool gga = strcmp(sentence, "GGA") == 0;

	/* the date */
	if (strcmp(sentence, "ZDA") == 0 || strcmp(sentence, "UNX") == 0 || strcmp(sentence, "DAT") == 0) {
		const bool dat = strcmp(sentence, "DAT") == 0;
		int time_i[7] = {0, 0, 0, 0, 0, 0, 0};
		char field[32];
		mb_nmea_field(line, 1, field, sizeof(field));
		const double seconds = mb_nmea_seconds(field);
		if (dat)
			sscanf(field, "%4d%2d%2d", &time_i[0], &time_i[1], &time_i[2]);
		else {
			for (int i = 0; i < 3; i++) {
				mb_nmea_field(line, 2 + i, field, sizeof(field));
				time_i[2 - i] = atoi(field);
			}
		}
		double day_d;
		if (time_i[1] > 0 && time_i[2] > 0 && mb_get_time(verbose, time_i, &day_d) == MB_SUCCESS) {
			if (!dat) {
				*clock_time_d = day_d + seconds;
				*earliest_time_d = *clock_time_d - 43200.0;
			}
			/* a new day, unless the last position is of this day or of the hour before it */
			else if (*earliest_time_d < day_d - 46800.0 || *earliest_time_d >= day_d + 46800.0)
				*earliest_time_d = day_d;
		}
	}

	/* the position */
	else if ((gga && nav_format == MB_PR_NAV_FORMAT_NMEAGGA)
	         || (strcmp(sentence, "GLL") == 0 && nav_format == MB_PR_NAV_FORMAT_NMEAGLL)) {
		const int iposition = gga ? 2 : 1;
		char latitude[32], north[4], longitude[32], east[4], hhmmss[32], quality[4];
		mb_nmea_field(line, iposition, latitude, sizeof(latitude));
		mb_nmea_field(line, iposition + 1, north, sizeof(north));
		mb_nmea_field(line, iposition + 2, longitude, sizeof(longitude));
		mb_nmea_field(line, iposition + 3, east, sizeof(east));
		mb_nmea_field(line, gga ? 1 : 5, hhmmss, sizeof(hhmmss));
		mb_nmea_field(line, 6, quality, sizeof(quality));
		const bool valid = latitude[0] != '\0' && (strcmp(north, "N") == 0 || strcmp(north, "S") == 0)
		                   && longitude[0] != '\0' && (strcmp(east, "E") == 0 || strcmp(east, "W") == 0)
		                   && strcmp(quality, gga ? "0" : "V") != 0;
		if (valid && *earliest_time_d >= 0.0 && hhmmss[0] != '\0') {
			/* the date that puts the position in the 24 hours around the last time */
			*time_d = mb_nmea_seconds(hhmmss);
			*time_d += 86400.0 * ceil((*earliest_time_d - *time_d) / 86400.0);
			*earliest_time_d = *time_d - 43200.0;
			status = MB_SUCCESS;
		}
		else if (valid && *clock_time_d >= 0.0 && hhmmss[0] == '\0') {
			*time_d = *clock_time_d;
			status = MB_SUCCESS;
		}
		if (status == MB_SUCCESS) {
			*lat = north[0] == 'S' ? -mb_nmea_degrees(latitude) : mb_nmea_degrees(latitude);
			*lon = east[0] == 'W' ? -mb_nmea_degrees(longitude) : mb_nmea_degrees(longitude);
		}
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       clock_time_d:           %f\n", *clock_time_d);
		fprintf(stderr, "dbg2       earliest_time_d:        %f\n", *earliest_time_d);
		if (status == MB_SUCCESS) {
			fprintf(stderr, "dbg2       time_d:                 %f\n", *time_d);
			fprintf(stderr, "dbg2       lon:                    %f\n", *lon);
			fprintf(stderr, "dbg2       lat:                    %f\n", *lat);
		}
		fprintf(stderr, "dbg2       error:                  %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:                 %d\n", status);
	}

	return (status);
}

/*--------------------------------------------------------------------*/
/* 	function mb_nmea_select removes the positions with a wrong time from the nav_num
	positions that mb_nmea_position returned for the lines of a file. It keeps the
	largest number of positions with increasing times, so that some wrong times do no
	harm. If there is a choice it starts with the latest time and goes on with the
	earliest ones, and of positions with the same time it keeps the first. */
int mb_nmea_select(int verbose, int *nav_num, double *time_d, double *lon, double *lat, int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                %d\n", verbose);
		fprintf(stderr, "dbg2       nav_num:                %d\n", *nav_num);
		fprintf(stderr, "dbg2       time_d:                 %p\n", time_d);
		fprintf(stderr, "dbg2       lon:                    %p\n", lon);
		fprintf(stderr, "dbg2       lat:                    %p\n", lat);
	}

	/* length[i] is the largest number of positions with increasing times that starts with
	    position i, and start_time_d[n-1] the latest time with which n such positions start */
	int status = MB_SUCCESS;
	*error = MB_ERROR_NO_ERROR;
	int *length = NULL;
	double *start_time_d = NULL;
	if (*nav_num > 0) {
		status = mb_mallocd(verbose, __FILE__, __LINE__, *nav_num * sizeof(int), (void **)&length, error);
		if (status == MB_SUCCESS)
			status = mb_mallocd(verbose, __FILE__, __LINE__, *nav_num * sizeof(double), (void **)&start_time_d, error);
	}
	if (status == MB_SUCCESS) {
		int longest = 0;
		for (int i = *nav_num - 1; i >= 0; i--) {
			int n = 0;
			int nmax = longest;
			while (n < nmax) {
				const int middle = (n + nmax) / 2;
				if (start_time_d[middle] > time_d[i])
					n = middle + 1;
				else
					nmax = middle;
			}
			start_time_d[n] = time_d[i];
			length[i] = n + 1;
			if (n == longest)
				longest++;
		}

		/* place n is taken by the first position that starts a sequence with the right length,
		    and by a later one if that is earlier in time, which then replaces all after it */
		int num = 0;
		for (int i = 0; i < *nav_num; i++) {
			const int n = longest - length[i];
			if (n <= num && (n == 0 ? num == 0 : time_d[i] > time_d[n - 1]) && (n == num || time_d[i] < time_d[n])) {
				time_d[n] = time_d[i];
				lon[n] = lon[i];
				lat[n] = lat[i];
				num = n + 1;
			}
		}
		*nav_num = num;
	}
	int error_free = MB_ERROR_NO_ERROR;
	mb_freed(verbose, __FILE__, __LINE__, (void **)&length, &error_free);
	mb_freed(verbose, __FILE__, __LINE__, (void **)&start_time_d, &error_free);

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       nav_num:                %d\n", *nav_num);
		fprintf(stderr, "dbg2       error:                  %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:                 %d\n", status);
	}

	return (status);
}

/*--------------------------------------------------------------------*/
/* 	Calculate the speed (km/hr) at each position of a track from the positions one second
	or more before and after it, so that the resolution of the positions matters little */
static void mb_navint_track_speed(int verbose, int n, const double *time_d, const double *lon, const double *lat,
                                  double *speed) {
	int j1 = 0;
	int j2 = 0;
	for (int i = 0; i < n; i++) {
		while (j1 < i && time_d[j1 + 1] <= time_d[i] - 1.0)
			j1++;
		while (j2 < n - 1 && time_d[j2] < time_d[i] + 1.0)
			j2++;
		if (time_d[j2] > time_d[j1]) {
			double mtodeglon;
			double mtodeglat;
			mb_coor_scale(verbose, lat[i], &mtodeglon, &mtodeglat);
			const double dx = remainder(lon[j2] - lon[j1], 360.0) / mtodeglon;
			const double dy = (lat[j2] - lat[j1]) / mtodeglat;
			speed[i] = 3.6 * sqrt(dx * dx + dy * dy) / (time_d[j2] - time_d[j1]);
		}
	}
}

/*--------------------------------------------------------------------*/

int mb_loadnavdata(int verbose, char *merge_nav_file, int merge_nav_format, int merge_nav_lonflip, int *merge_nav_num,
                   int *merge_nav_alloc, double **merge_nav_time_d, double **merge_nav_lon, double **merge_nav_lat,
                   double **merge_nav_speed, int *error) {
	char buffer[MBP_FILENAMESIZE], dummy[MBP_FILENAMESIZE], *result;
	int nrecord;
	int nchar, nget;
	size_t size;
	FILE *tfp;
	int time_i[7], time_j[6], ihr, ioff;
	char NorS[2], EorW[2];
	double mlon, llon, mlat, llat;
	double sec, hr;
	double time_d, heading, sensordepth, roll, pitch, heave;
	double nmea_clock_time_d = -1.0;
	double nmea_earliest_time_d = -1.0;
	int quality, nsatellite, dilution, gpsheight;
	double *n_time_d;
	double *n_lon;
	double *n_lat;
	double *n_speed;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                %d\n", verbose);
		fprintf(stderr, "dbg2       merge_nav_file:         %s\n", merge_nav_file);
		fprintf(stderr, "dbg2       merge_nav_format:       %d\n", merge_nav_format);
		fprintf(stderr, "dbg2       merge_nav_lonflip:      %d\n", merge_nav_lonflip);
		fprintf(stderr, "dbg2       merge_nav_num *:        %p\n", merge_nav_num);
		fprintf(stderr, "dbg2       merge_nav_num:          %d\n", *merge_nav_num);
		fprintf(stderr, "dbg2       merge_nav_alloc *:      %p\n", merge_nav_alloc);
		fprintf(stderr, "dbg2       merge_nav_alloc:        %d\n", *merge_nav_alloc);
		fprintf(stderr, "dbg2       merge_nav_time_d **:    %p\n", merge_nav_time_d);
		fprintf(stderr, "dbg2       merge_nav_time_d *:     %p\n", *merge_nav_time_d);
		fprintf(stderr, "dbg2       merge_nav_lon **:       %p\n", merge_nav_lon);
		fprintf(stderr, "dbg2       merge_nav_lon *:        %p\n", *merge_nav_lon);
		fprintf(stderr, "dbg2       merge_nav_lat **:       %p\n", merge_nav_lat);
		fprintf(stderr, "dbg2       merge_nav_lat *:        %p\n", *merge_nav_lat);
		fprintf(stderr, "dbg2       merge_nav_speed **:     %p\n", merge_nav_speed);
		fprintf(stderr, "dbg2       merge_nav_speed *:      %p\n", *merge_nav_speed);
	}

	/* set max number of characters to be read at a time */
	if (merge_nav_format == 8)
		nchar = 96;
	else
		nchar = MBP_FILENAMESIZE - 1;

	int status = MB_SUCCESS;

	/* Kongsberg kmall #SKM navigation: read with mb_loadkmallnav() */
	if (merge_nav_format == MB_PR_NAV_FORMAT_KMALL) {
		int nkmall = 0;
		double *k_time_d = NULL, *k_lon = NULL, *k_lat = NULL, *k_speed = NULL;
		double *k_heading = NULL, *k_roll = NULL, *k_pitch = NULL, *k_heave = NULL;
		status = mb_loadkmallnav(verbose, merge_nav_file, &nkmall, &k_time_d, &k_lon, &k_lat, &k_speed, &k_heading,
		                         &k_roll, &k_pitch, &k_heave, error);
		if (status == MB_SUCCESS && *merge_nav_alloc < nkmall) {
			const size_t size = nkmall * sizeof(double);
			status = mb_reallocd(verbose, __FILE__, __LINE__, size, (void **)merge_nav_time_d, error);
			if (status == MB_SUCCESS)
				status = mb_reallocd(verbose, __FILE__, __LINE__, size, (void **)merge_nav_lon, error);
			if (status == MB_SUCCESS)
				status = mb_reallocd(verbose, __FILE__, __LINE__, size, (void **)merge_nav_lat, error);
			if (status == MB_SUCCESS)
				status = mb_reallocd(verbose, __FILE__, __LINE__, size, (void **)merge_nav_speed, error);
			*merge_nav_alloc = status == MB_SUCCESS ? nkmall : 0;
		}
		*merge_nav_num = 0;
		if (status == MB_SUCCESS) {
			for (int i = 0; i < nkmall; i++) {
				(*merge_nav_time_d)[i] = k_time_d[i];
				(*merge_nav_lon)[i] = k_lon[i];
				(*merge_nav_lat)[i] = k_lat[i];
				(*merge_nav_speed)[i] = k_speed[i];
				mb_apply_lonflip(verbose, merge_nav_lonflip, &(*merge_nav_lon)[i]);
			}
			*merge_nav_num = nkmall;
		}
		int error_free = MB_ERROR_NO_ERROR;
		mb_freed(verbose, __FILE__, __LINE__, (void **)&k_time_d, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)&k_lon, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)&k_lat, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)&k_speed, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)&k_heading, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)&k_roll, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)&k_pitch, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)&k_heave, &error_free);
		if (verbose >= 2) {
			fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
			fprintf(stderr, "dbg2  Return values:\n");
			fprintf(stderr, "dbg2       merge_nav_num:      %d\n", *merge_nav_num);
			fprintf(stderr, "dbg2       error:              %d\n", *error);
			fprintf(stderr, "dbg2  Return status:\n");
			fprintf(stderr, "dbg2       status:             %d\n", status);
		}
		return (status);
	}

	/* count the records */
	*error = MB_ERROR_NO_ERROR;
	nrecord = 0;
	if (merge_nav_format == MB_PR_NAV_FORMAT_NAVLAB) {
		/* Kongsberg Navlab binary: count records from file size */
		FILE *bfp;
		if ((bfp = fopen(merge_nav_file, "rb")) != NULL) {
			fseeko(bfp, 0, SEEK_END);
			off_t filesize = ftello(bfp);
			fclose(bfp);
			nrecord = (int)(filesize / (21 * sizeof(double)));
		}
		else {
			*error = MB_ERROR_OPEN_FAIL;
			status = MB_FAILURE;
		}
	}
	else if ((tfp = fopen(merge_nav_file, "r")) != NULL) {
		/* loop over reading the records */
		while ((result = fgets(buffer, nchar, tfp)) == buffer)
			nrecord++;

		/* close the file */
		fclose(tfp);
		tfp = NULL;
	}
	else {
		*error = MB_ERROR_OPEN_FAIL;
		status = MB_FAILURE;
	}

	/* allocate memory if necessary */
	if (status == MB_SUCCESS && *merge_nav_alloc < nrecord) {
		size = nrecord * sizeof(double);
		status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_nav_time_d, error);
		if (status == MB_SUCCESS)
			status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_nav_lon, error);
		if (status == MB_SUCCESS)
			status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_nav_lat, error);
		if (status == MB_SUCCESS)
			status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_nav_speed, error);
		if (status == MB_SUCCESS)
			*merge_nav_alloc = nrecord;
		n_time_d = *merge_nav_time_d;
		n_lon = *merge_nav_lon;
		n_lat = *merge_nav_lat;
		n_speed = *merge_nav_speed;
	}

	/* read the records */
	if (status == MB_SUCCESS) {
		bool nav_ok;
		nrecord = 0;
		if (merge_nav_format == MB_PR_NAV_FORMAT_NAVLAB) {
			/* Kongsberg Navlab binary format (navlab_smooth.bin)
			 * Records: 21 x little-endian float64, no header
			 *   [0] time_d (Unix epoch seconds)
			 *   [1] latitude (decimal degrees, positive north)
			 *   [2] longitude (decimal degrees, positive east)
			 *   [7] velocity north (m/s)
			 *   [8] velocity east (m/s)
			 * Speed (km/hr) is computed from the north and east velocities
			 */
			FILE *bfp;
			if ((bfp = fopen(merge_nav_file, "rb")) == NULL) {
				*error = MB_ERROR_OPEN_FAIL;
				status = MB_FAILURE;
			}
			else {
				bool swap = (mb_swap_check() == MB_YES);
				double brec[21];
				while (fread(brec, sizeof(double), 21, bfp) == 21) {
					if (!swap)
						for (int ii = 0; ii < 21; ii++)
							mb_swap_double(&brec[ii]);
					nav_ok = true;
					n_time_d[nrecord] = brec[0];
					n_lat[nrecord]    = brec[1];
					n_lon[nrecord]    = brec[2];
					n_speed[nrecord]  = 3.6 * sqrt(brec[7] * brec[7] + brec[8] * brec[8]);
					/* apply lonflip */
					if (merge_nav_lonflip == -1 && n_lon[nrecord] > 0.0)
						n_lon[nrecord] -= 360.0;
					else if (merge_nav_lonflip == 0 && n_lon[nrecord] < -180.0)
						n_lon[nrecord] += 360.0;
					else if (merge_nav_lonflip == 0 && n_lon[nrecord] > 180.0)
						n_lon[nrecord] -= 360.0;
					else if (merge_nav_lonflip == 1 && n_lon[nrecord] < 0.0)
						n_lon[nrecord] += 360.0;
					if (verbose >= 5) {
						fprintf(stderr, "\ndbg5  New navigation point read in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       nav[%d]: %f %f %f\n", nrecord,
						        n_time_d[nrecord], n_lon[nrecord], n_lat[nrecord]);
					}
					if (nrecord == 0)
						nrecord++;
					else if (n_time_d[nrecord] > n_time_d[nrecord - 1])
						nrecord++;
					else if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1] && verbose >= 5) {
						fprintf(stderr, "\ndbg5  Navigation time error in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       nav[%d]: %f %f %f\n", nrecord - 1,
						        n_time_d[nrecord - 1], n_lon[nrecord - 1], n_lat[nrecord - 1]);
						fprintf(stderr, "dbg5       nav[%d]: %f %f %f\n", nrecord,
						        n_time_d[nrecord], n_lon[nrecord], n_lat[nrecord]);
					}
				}
				/* get the good record count */
				*merge_nav_num = nrecord;
				fclose(bfp);
			}
		}
		else if ((tfp = fopen(merge_nav_file, "r")) == NULL) {
			*error = MB_ERROR_OPEN_FAIL;
			status = MB_FAILURE;
		}
		else {
			/* loop over reading the records - handle the different formats */
			while ((result = fgets(buffer, nchar, tfp)) == buffer) {
				nav_ok = false;

				/* deal with nav in form: time_d lon lat speed */
				if (merge_nav_format == MB_PR_NAV_FORMAT_TLLS) {
					nget = sscanf(buffer, "%lf %lf %lf %lf", &n_time_d[nrecord], &n_lon[nrecord], &n_lat[nrecord],
					              &n_speed[nrecord]);
					if (nget == 3)
						n_speed[nrecord] = 0.0;
					if (nget >= 3)
						nav_ok = true;
				}

				/* deal with nav in form: yr mon day hour min sec lon lat */
				else if (merge_nav_format == MB_PR_NAV_FORMAT_YMDHMSLL) {
					nget = sscanf(buffer, "%d %d %d %d %d %lf %lf %lf", &time_i[0], &time_i[1], &time_i[2], &time_i[3],
					              &time_i[4], &sec, &n_lon[nrecord], &n_lat[nrecord]);
					time_i[5] = (int)sec;
					time_i[6] = 1000000 * (sec - time_i[5]);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					n_speed[nrecord] = 0.0;
					if (nget == 8)
						nav_ok = true;
				}

				/* deal with nav in form: yr jday hour min sec lon lat */
				else if (merge_nav_format == MB_PR_NAV_FORMAT_YJHMSLL) {
					nget = sscanf(buffer, "%d %d %d %d %lf %lf %lf", &time_j[0], &time_j[1], &ihr, &time_j[2], &sec,
					              &n_lon[nrecord], &n_lat[nrecord]);
					time_j[2] = time_j[2] + 60 * ihr;
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					n_speed[nrecord] = 0.0;
					if (nget == 7)
						nav_ok = true;
				}

				/* deal with nav in form: yr jday daymin sec lon lat */
				else if (merge_nav_format == MB_PR_NAV_FORMAT_YJMSLL) {
					nget = sscanf(buffer, "%d %d %d %lf %lf %lf", &time_j[0], &time_j[1], &time_j[2], &sec, &n_lon[nrecord],
					              &n_lat[nrecord]);
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					n_speed[nrecord] = 0.0;
					if (nget == 6)
						nav_ok = true;
				}

				/* deal with nav in L-DEO processed nav format */
				else if (merge_nav_format == MB_PR_NAV_FORMAT_LDEO) {
					strncpy(dummy, "", MBP_FILENAMESIZE);
					if (buffer[2] == '+') {
						time_j[0] = strtol(strncpy(dummy, buffer, 2), NULL, 10);
						mb_fix_y2k(verbose, time_j[0], &time_j[0]);
						ioff = 3;
					}
					else {
						time_j[0] = strtol(strncpy(dummy, buffer, 4), NULL, 10);
						ioff = 5;
					}
					strncpy(dummy, "", MBP_FILENAMESIZE);
					time_j[1] = strtol(strncpy(dummy, buffer + ioff, 3), NULL, 10);
					strncpy(dummy, "", MBP_FILENAMESIZE);
					ioff += 4;
					hr = strtol(strncpy(dummy, buffer + ioff, 2), NULL, 10);
					strncpy(dummy, "", MBP_FILENAMESIZE);
					ioff += 3;
					time_j[2] = strtol(strncpy(dummy, buffer + ioff, 2), NULL, 10) + 60 * hr;
					strncpy(dummy, "", MBP_FILENAMESIZE);
					ioff += 3;
					time_j[3] = strtol(strncpy(dummy, buffer + ioff, 2), NULL, 10);
					time_j[4] = 0;
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;

					strncpy(NorS, "", sizeof(NorS));
					ioff += 7;
					NorS[0] = buffer[ioff];
					ioff += 1;
					strncpy(dummy, "", MBP_FILENAMESIZE);
					mlat = strtod(strncpy(dummy, buffer + ioff, 3), NULL);
					strncpy(dummy, "", MBP_FILENAMESIZE);
					ioff += 3;
					llat = strtod(strncpy(dummy, buffer + ioff, 8), NULL);
					strncpy(EorW, "", sizeof(EorW));
					ioff += 9;
					EorW[0] = buffer[ioff];
					strncpy(dummy, "", MBP_FILENAMESIZE);
					ioff += 1;
					mlon = strtod(strncpy(dummy, buffer + ioff, 4), NULL);
					strncpy(dummy, "", MBP_FILENAMESIZE);
					ioff += 4;
					llon = strtod(strncpy(dummy, buffer + ioff, 8), NULL);
					n_lon[nrecord] = mlon + llon / 60.;
					if (strncmp(EorW, "W", 1) == 0)
						n_lon[nrecord] = -n_lon[nrecord];
					n_lat[nrecord] = mlat + llat / 60.;
					if (strncmp(NorS, "S", 1) == 0)
						n_lat[nrecord] = -n_lat[nrecord];
					n_speed[nrecord] = 0.0;
					nav_ok = true;
				}

				/* deal with nav in real and pseudo NMEA 0183 format */
				else if (merge_nav_format == MB_PR_NAV_FORMAT_NMEAGLL || merge_nav_format == MB_PR_NAV_FORMAT_NMEAGGA) {
					nav_ok = mb_nmea_position(verbose, buffer, merge_nav_format, &nmea_clock_time_d, &nmea_earliest_time_d,
					                          &n_time_d[nrecord], &n_lon[nrecord], &n_lat[nrecord], error) == MB_SUCCESS;
					n_speed[nrecord] = 0.0;
				}

				/* deal with nav in Simrad 90 format */
				else if (merge_nav_format == MB_PR_NAV_FORMAT_SIMRAD90) {
					mb_get_int(&(time_i[2]), buffer + 2, 2);
					mb_get_int(&(time_i[1]), buffer + 4, 2);
					mb_get_int(&(time_i[0]), buffer + 6, 2);
					mb_fix_y2k(verbose, time_i[0], &time_i[0]);
					mb_get_int(&(time_i[3]), buffer + 9, 2);
					mb_get_int(&(time_i[4]), buffer + 11, 2);
					mb_get_int(&(time_i[5]), buffer + 13, 2);
					mb_get_int(&(time_i[6]), buffer + 15, 2);
					time_i[6] = 10000 * time_i[6];
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;

					mb_get_double(&mlat, buffer + 18, 2);
					mb_get_double(&llat, buffer + 20, 7);
					NorS[0] = buffer[27];
					n_lat[nrecord] = mlat + llat / 60.0;
					if (NorS[0] == 'S' || NorS[0] == 's')
						n_lat[nrecord] = -n_lat[nrecord];
					mb_get_double(&mlon, buffer + 29, 3);
					mb_get_double(&llon, buffer + 32, 7);
					EorW[0] = buffer[39];
					n_lon[nrecord] = mlon + llon / 60.0;
					if (EorW[0] == 'W' || EorW[0] == 'w')
						n_lon[nrecord] = -n_lon[nrecord];
					n_speed[nrecord] = 0.0;
					nav_ok = true;
				}

				/* deal with nav in form: yr mon day hour min sec time_d lon lat heading speed sensordepth roll pitch heave */
				else if (merge_nav_format == MB_PR_NAV_FORMAT_FNV) {
					nget = sscanf(buffer, "%d %d %d %d %d %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf", &time_i[0], &time_i[1],
					              &time_i[2], &time_i[3], &time_i[4], &sec, &n_time_d[nrecord], &n_lon[nrecord], &n_lat[nrecord],
					              &heading, &n_speed[nrecord], &sensordepth, &roll, &pitch, &heave);
					if (nget >= 9)
						nav_ok = true;
					if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1])
						nav_ok = false;
				}

				/* deal with nav in r2rnav form:
				    yyyy-mm-ddThh:mm:ss.sssZ decimalLongitude decimalLatitude quality nsat dilution height */
				else if (merge_nav_format == MB_PR_NAV_FORMAT_R2NAV) {
					nget =
					    sscanf(buffer, "%d-%d-%dT%d:%d:%lfZ %lf %lf %d %d %d %d", &time_i[0], &time_i[1], &time_i[2], &time_i[3],
					           &time_i[4], &sec, &n_lon[nrecord], &n_lat[nrecord], &quality, &nsatellite, &dilution, &gpsheight);
					if (nget != 12) {
						quality = 0;
						nsatellite = 0;
						dilution = 0;
						gpsheight = 0;
					}
					time_i[5] = (int)floor(sec);
					time_i[6] = (int)((sec - time_i[5]) * 1000000);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					n_speed[nrecord] = 0.0;
					if (nget >= 8)
						nav_ok = true;
				}

				/* deal with nav in Schmidt Ocean Institute RVDAS form:
				    Timestamp,Header,Roll_deg,Pitch_deg,HeadingTrue_deg,OrientStatus,Latitude_ddeg,Longitude_ddeg,PositionStatus,VelocityFwd_m/s,VelocityStbd_m/s,VelocityDown_m/s,Altitude_m,Altitude_Status,Depth_m,Depth_Used
				    2024-03-02T07:05:39.312291Z,$SPRINT,-2.7356,-1.87866,17.0837,1,-25.21617622,-90.36081369,1,0.004,0.002,-0.005,0.55,1,1076.81,1,
				     */
				else if (merge_nav_format == MB_PR_NAV_FORMAT_RVDAS) {
					int position_status;
					int attitude_status;
					int altitude_status;
					int depth_status;
					double vel_fwd, vel_stbd, vel_down;
					double altitude;
					double depth;
					nget =
					    sscanf(buffer, "%d-%d-%dT%d:%d:%lfZ,$SPRINT,%lf,%lf,%lf,%d,%lf,%lf,%d,%lf,%lf,%lf,%lf,%d,%lf,%d", 
					    	&time_i[0], &time_i[1], &time_i[2], &time_i[3], &time_i[4], &sec, 
					    	&roll, &pitch, &heading, &attitude_status, &n_lat[nrecord], &n_lon[nrecord], &position_status, &vel_fwd, &vel_stbd, &vel_down, &altitude, &altitude_status, &depth, &depth_status);
					time_i[5] = (int)floor(sec);
					time_i[6] = (int)((sec - time_i[5]) * 1000000);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					n_speed[nrecord] = 0.0;
					if (nget == 20)
						nav_ok = true;
				}

				/* make sure longitude is defined according to lonflip */
				if (nav_ok) {
					if (merge_nav_lonflip == -1 && n_lon[nrecord] > 0.0)
						n_lon[nrecord] = n_lon[nrecord] - 360.0;
					else if (merge_nav_lonflip == 0 && n_lon[nrecord] < -180.0)
						n_lon[nrecord] = n_lon[nrecord] + 360.0;
					else if (merge_nav_lonflip == 0 && n_lon[nrecord] > 180.0)
						n_lon[nrecord] = n_lon[nrecord] - 360.0;
					else if (merge_nav_lonflip == 1 && n_lon[nrecord] < 0.0)
						n_lon[nrecord] = n_lon[nrecord] + 360.0;
				}

				/* skip a line with a value that is not a number */
				nav_ok = nav_ok && isfinite(n_time_d[nrecord]) && isfinite(n_lon[nrecord])
				         && isfinite(n_lat[nrecord]) && isfinite(n_speed[nrecord]);

				/* output some debug values */
				if (verbose >= 5 && nav_ok) {
					fprintf(stderr, "\ndbg5  New navigation point read in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       nav[%d]: %f %f %f\n", nrecord, n_time_d[nrecord], n_lon[nrecord], n_lat[nrecord]);
				}
				else if (verbose >= 5) {
					fprintf(stderr, "\ndbg5  Error parsing line in navigation file in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       line: %s\n", buffer);
				}

				/* check for reverses or repeats in time */
				if (nav_ok) {
					if (nrecord == 0)
						nrecord++;
					else if (n_time_d[nrecord] > n_time_d[nrecord - 1])
						nrecord++;
					/* the times of NMEA positions are checked below */
					else if (merge_nav_format == MB_PR_NAV_FORMAT_NMEAGLL || merge_nav_format == MB_PR_NAV_FORMAT_NMEAGGA)
						nrecord++;
					else if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1] && verbose >= 5) {
						fprintf(stderr, "\ndbg5  Navigation time error in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       nav[%d]: %f %f %f\n", nrecord - 1, n_time_d[nrecord - 1], n_lon[nrecord - 1],
						        n_lat[nrecord - 1]);
						fprintf(stderr, "dbg5       nav[%d]: %f %f %f\n", nrecord, n_time_d[nrecord], n_lon[nrecord],
						        n_lat[nrecord]);
					}
				}
				strncpy(buffer, "", sizeof(buffer));
			}

			/* leave out NMEA positions with a wrong time */
			if (merge_nav_format == MB_PR_NAV_FORMAT_NMEAGLL || merge_nav_format == MB_PR_NAV_FORMAT_NMEAGGA)
				status = mb_nmea_select(verbose, &nrecord, n_time_d, n_lon, n_lat, error);

			/* get the good record count */
			*merge_nav_num = nrecord;

			/* close the file */
			fclose(tfp);

			/* get the speed from the positions if the file has none */
			bool speed_ok = false;
			for (int i = 0; i < nrecord && !speed_ok; i++)
				speed_ok = n_speed[i] != 0.0;
			if (!speed_ok)
				mb_navint_track_speed(verbose, nrecord, n_time_d, n_lon, n_lat, n_speed);
		}
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       merge_nav_num:          %d\n", *merge_nav_num);
		fprintf(stderr, "dbg2       merge_nav_alloc:        %d\n", *merge_nav_alloc);
		fprintf(stderr, "dbg2       merge_nav_time_d *:     %p\n", *merge_nav_time_d);
		fprintf(stderr, "dbg2       merge_nav_lon *:        %p\n", *merge_nav_lon);
		fprintf(stderr, "dbg2       merge_nav_lat *:        %p\n", *merge_nav_lat);
		fprintf(stderr, "dbg2       merge_nav_speed *:      %p\n", *merge_nav_speed);
		fprintf(stderr, "dbg2       error:                  %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:                 %d\n", status);
	}

	/* return success */
	return (status);
}

/*--------------------------------------------------------------------*/

int mb_loadsensordepthdata(int verbose, char *merge_sensordepth_file, int merge_sensordepth_format, int *merge_sensordepth_num,
                           int *merge_sensordepth_alloc, double **merge_sensordepth_time_d,
                           double **merge_sensordepth_sensordepth, int *error) {
	char buffer[MBP_FILENAMESIZE], *result;
	int nrecord;
	int nchar, nget;
	size_t size;
	FILE *tfp;
	int time_i[7], time_j[6], ihr;
	double sec;
	double time_d, lon, lat, heading, speed, roll, pitch, heave;
	double *n_time_d;
	double *n_sensordepth;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                          %d\n", verbose);
		fprintf(stderr, "dbg2       merge_sensordepth_file:           %s\n", merge_sensordepth_file);
		fprintf(stderr, "dbg2       merge_sensordepth_format:         %d\n", merge_sensordepth_format);
		fprintf(stderr, "dbg2       merge_sensordepth_num *:          %p\n", merge_sensordepth_num);
		fprintf(stderr, "dbg2       merge_sensordepth_num:            %d\n", *merge_sensordepth_num);
		fprintf(stderr, "dbg2       merge_sensordepth_alloc *:        %p\n", merge_sensordepth_alloc);
		fprintf(stderr, "dbg2       merge_sensordepth_alloc:          %d\n", *merge_sensordepth_alloc);
		fprintf(stderr, "dbg2       merge_sensordepth_time_d **:      %p\n", merge_sensordepth_time_d);
		fprintf(stderr, "dbg2       merge_sensordepth_time_d *:       %p\n", *merge_sensordepth_time_d);
		fprintf(stderr, "dbg2       merge_sensordepth_sensordepth **: %p\n", merge_sensordepth_sensordepth);
		fprintf(stderr, "dbg2       merge_sensordepth_sensordepth *:  %p\n", *merge_sensordepth_sensordepth);
	}

	/* set max number of characters to be read at a time */
	nchar = MBP_FILENAMESIZE - 1;

	int status = MB_SUCCESS;

	/* count the records */
	*error = MB_ERROR_NO_ERROR;
	nrecord = 0;
	if (merge_sensordepth_format == MB_PR_SENSORDEPTH_FORMAT_NAVLAB) {
		/* Kongsberg Navlab binary: count records from file size */
		FILE *bfp;
		if ((bfp = fopen(merge_sensordepth_file, "rb")) != NULL) {
			fseeko(bfp, 0, SEEK_END);
			off_t filesize = ftello(bfp);
			fclose(bfp);
			nrecord = (int)(filesize / (21 * sizeof(double)));
		}
		else {
			*error = MB_ERROR_OPEN_FAIL;
			status = MB_FAILURE;
		}
	}
	else if ((tfp = fopen(merge_sensordepth_file, "r")) != NULL) {
		/* loop over reading the records */
		while ((result = fgets(buffer, nchar, tfp)) == buffer)
			nrecord++;

		/* close the file */
		fclose(tfp);
		tfp = NULL;
	}
	else {
		*error = MB_ERROR_OPEN_FAIL;
		status = MB_FAILURE;
	}

	/* allocate memory if necessary */
	if (status == MB_SUCCESS && *merge_sensordepth_alloc < nrecord) {
		size = nrecord * sizeof(double);
		status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_sensordepth_time_d, error);
		if (status == MB_SUCCESS)
			status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_sensordepth_sensordepth, error);
		if (status == MB_SUCCESS)
			*merge_sensordepth_alloc = nrecord;
		n_time_d = *merge_sensordepth_time_d;
		n_sensordepth = *merge_sensordepth_sensordepth;
	}

	/* read the records */
	if (status == MB_SUCCESS) {
		bool sensordepth_ok;
		nrecord = 0;
		if (merge_sensordepth_format == MB_PR_SENSORDEPTH_FORMAT_NAVLAB) {
			/* Kongsberg Navlab binary format
			 *   [0] time_d (Unix epoch seconds)
			 *   [3] depth (meters, positive down)
			 */
			FILE *bfp;
			if ((bfp = fopen(merge_sensordepth_file, "rb")) == NULL) {
				*error = MB_ERROR_OPEN_FAIL;
				status = MB_FAILURE;
			}
			else {
				bool swap = (mb_swap_check() == MB_YES);
				double brec[21];
				while (fread(brec, sizeof(double), 21, bfp) == 21) {
					if (!swap)
						for (int ii = 0; ii < 21; ii++)
							mb_swap_double(&brec[ii]);
					n_time_d[nrecord]     = brec[0];
					n_sensordepth[nrecord] = brec[3];
					if (verbose >= 5) {
						fprintf(stderr, "\ndbg5  New sensordepth point read in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       sensordepth[%d]: %f %f\n", nrecord,
						        n_time_d[nrecord], n_sensordepth[nrecord]);
					}
					if (nrecord == 0)
						nrecord++;
					else if (n_time_d[nrecord] > n_time_d[nrecord - 1])
						nrecord++;
					else if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1] && verbose >= 5) {
						fprintf(stderr, "\ndbg5  sensordepth time error in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       sensordepth[%d]: %f %f\n", nrecord - 1,
						        n_time_d[nrecord - 1], n_sensordepth[nrecord - 1]);
						fprintf(stderr, "dbg5       sensordepth[%d]: %f %f\n", nrecord,
						        n_time_d[nrecord], n_sensordepth[nrecord]);
					}
				}
				*merge_sensordepth_num = nrecord;
				fclose(bfp);
			}
		}
		else if ((tfp = fopen(merge_sensordepth_file, "r")) == NULL) {
			*error = MB_ERROR_OPEN_FAIL;
			status = MB_FAILURE;
		}
		else {
			/* loop over reading the records - handle the different formats */
			while ((result = fgets(buffer, nchar, tfp)) == buffer) {
				sensordepth_ok = false;

				/* deal with sensordepth in form: time_d sensordepth */
				if (merge_sensordepth_format == MB_PR_SENSORDEPTH_FORMAT_TD) {
					nget = sscanf(buffer, "%lf %lf", &n_time_d[nrecord], &n_sensordepth[nrecord]);
					if (nget == 2)
						sensordepth_ok = true;
				}

				/* deal with sensordepth in form: yr mon day hour min sec sensordepth */
				else if (merge_sensordepth_format == MB_PR_SENSORDEPTH_FORMAT_YMDHMSD) {
					nget = sscanf(buffer, "%d %d %d %d %d %lf %lf", &time_i[0], &time_i[1], &time_i[2], &time_i[3], &time_i[4],
					              &sec, &n_sensordepth[nrecord]);
					time_i[5] = (int)sec;
					time_i[6] = 1000000 * (sec - time_i[5]);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 7)
						sensordepth_ok = true;
				}

				/* deal with sensordepth in form: yr jday hour min sec sensordepth */
				else if (merge_sensordepth_format == MB_PR_SENSORDEPTH_FORMAT_YJHMSD) {
					nget = sscanf(buffer, "%d %d %d %d %lf %lf", &time_j[0], &time_j[1], &ihr, &time_j[2], &sec,
					              &n_sensordepth[nrecord]);
					time_j[2] = time_j[2] + 60 * ihr;
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 6)
						sensordepth_ok = true;
				}

				/* deal with sensordepth in form: yr jday daymin sec sensordepth */
				else if (merge_sensordepth_format == MB_PR_SENSORDEPTH_FORMAT_YJMSD) {
					nget = sscanf(buffer, "%d %d %d %lf %lf", &time_j[0], &time_j[1], &time_j[2], &sec, &n_sensordepth[nrecord]);
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 5)
						sensordepth_ok = true;
				}

				/* deal with sensordepth in form: yr mon day hour min sec time_d lon lat heading speed draft*/
				else if (merge_sensordepth_format == MB_PR_SENSORDEPTH_FORMAT_FBT) {
					nget = sscanf(buffer, "%d %d %d %d %d %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf", &time_i[0], &time_i[1],
					              &time_i[2], &time_i[3], &time_i[4], &sec, &n_time_d[nrecord], &lon, &lat, &heading, &speed,
					              &n_sensordepth[nrecord], &roll, &pitch, &heave);
					if (nget >= 12)
						sensordepth_ok = true;
					if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1])
						sensordepth_ok = false;
				}

				/* deal with nav in Schmidt Ocean Institute RVDAS form:
				    Timestamp,Header,Roll_deg,Pitch_deg,HeadingTrue_deg,OrientStatus,Latitude_ddeg,Longitude_ddeg,PositionStatus,VelocityFwd_m/s,VelocityStbd_m/s,VelocityDown_m/s,Altitude_m,Altitude_Status,Depth_m,Depth_Used
				    2024-03-02T07:05:39.312291Z,$SPRINT,-2.7356,-1.87866,17.0837,1,-25.21617622,-90.36081369,1,0.004,0.002,-0.005,0.55,1,1076.81,1,
				     */
				else if (merge_sensordepth_format == MB_PR_SENSORDEPTH_FORMAT_RVDAS) {
					int position_status;
					int attitude_status;
					int altitude_status;
					int depth_status;
					double vel_fwd, vel_stbd, vel_down;
					double altitude;
					double lon, lat;
					nget =
					    sscanf(buffer, "%d-%d-%dT%d:%d:%lfZ,$SPRINT,%lf,%lf,%lf,%d,%lf,%lf,%d,%lf,%lf,%lf,%lf,%d,%lf,%d", 
					    	&time_i[0], &time_i[1], &time_i[2], &time_i[3], &time_i[4], &sec, 
					    	&roll, &pitch, &heading, &attitude_status, &lat, &lon, &position_status, 
					    	&vel_fwd, &vel_stbd, &vel_down, &altitude, &altitude_status, &n_sensordepth[nrecord], &depth_status);
					time_i[5] = (int)floor(sec);
					time_i[6] = (int)((sec - time_i[5]) * 1000000);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 20)
						sensordepth_ok = true;
				}

				/* skip a line with a value that is not a number */
				sensordepth_ok = sensordepth_ok && isfinite(n_time_d[nrecord]) && isfinite(n_sensordepth[nrecord]);

				/* output some debug values */
				if (verbose >= 5 && sensordepth_ok) {
					fprintf(stderr, "\ndbg5  New sensordepth point read in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       sensordepth[%d]: %f %f\n", nrecord, n_time_d[nrecord], n_sensordepth[nrecord]);
				}
				else if (verbose >= 5) {
					fprintf(stderr, "\ndbg5  Error parsing line in sensordepth file in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       line: %s\n", buffer);
				}

				/* check for reverses or repeats in time */
				if (sensordepth_ok) {
					if (nrecord == 0)
						nrecord++;
					else if (n_time_d[nrecord] > n_time_d[nrecord - 1])
						nrecord++;
					else if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1] && verbose >= 5) {
						fprintf(stderr, "\ndbg5  sensordepth time error in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       sensordepth[%d]: %f %f\n", nrecord - 1, n_time_d[nrecord - 1],
						        n_sensordepth[nrecord - 1]);
						fprintf(stderr, "dbg5       sensordepth[%d]: %f %f\n", nrecord, n_time_d[nrecord],
						        n_sensordepth[nrecord]);
					}
				}
				strncpy(buffer, "", sizeof(buffer));
			}

			/* get the good record count */
			*merge_sensordepth_num = nrecord;

			/* close the file */
			fclose(tfp);
		}
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       merge_sensordepth_num:            %d\n", *merge_sensordepth_num);
		fprintf(stderr, "dbg2       merge_sensordepth_alloc:          %d\n", *merge_sensordepth_alloc);
		fprintf(stderr, "dbg2       merge_sensordepth_time_d *:       %p\n", *merge_sensordepth_time_d);
		fprintf(stderr, "dbg2       merge_sensordepth_sensordepth *:  %p\n", *merge_sensordepth_sensordepth);
		fprintf(stderr, "dbg2       error:                            %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:                           %d\n", status);
	}

	/* return success */
	return (status);
}

/*--------------------------------------------------------------------*/

int mb_loadaltitudedata(int verbose, char *merge_altitude_file, int merge_altitude_format, int *merge_altitude_num,
                        int *merge_altitude_alloc, double **merge_altitude_time_d, double **merge_altitude_altitude, int *error) {
	char buffer[MBP_FILENAMESIZE], *result;
	int nrecord;
	int nchar, nget;
	size_t size;
	FILE *tfp;
	int time_i[7], time_j[6], ihr;
	double sec;
	double time_d;
	double *n_time_d;
	double *n_altitude;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                          %d\n", verbose);
		fprintf(stderr, "dbg2       merge_altitude_file:              %s\n", merge_altitude_file);
		fprintf(stderr, "dbg2       merge_altitude_format:            %d\n", merge_altitude_format);
		fprintf(stderr, "dbg2       merge_altitude_num *:             %p\n", merge_altitude_num);
		fprintf(stderr, "dbg2       merge_altitude_num:               %d\n", *merge_altitude_num);
		fprintf(stderr, "dbg2       merge_altitude_alloc *:           %p\n", merge_altitude_alloc);
		fprintf(stderr, "dbg2       merge_altitude_alloc:             %d\n", *merge_altitude_alloc);
		fprintf(stderr, "dbg2       merge_altitude_time_d **:         %p\n", merge_altitude_time_d);
		fprintf(stderr, "dbg2       merge_altitude_time_d *:          %p\n", *merge_altitude_time_d);
		fprintf(stderr, "dbg2       merge_altitude_altitude **:       %p\n", merge_altitude_altitude);
		fprintf(stderr, "dbg2       merge_altitude_altitude *:        %p\n", *merge_altitude_altitude);
	}

	/* set max number of characters to be read at a time */
	nchar = MBP_FILENAMESIZE - 1;

	int status = MB_SUCCESS;

	/* count the records */
	*error = MB_ERROR_NO_ERROR;
	nrecord = 0;
	if ((tfp = fopen(merge_altitude_file, "r")) != NULL) {
		/* loop over reading the records */
		while ((result = fgets(buffer, nchar, tfp)) == buffer)
			nrecord++;

		/* close the file */
		fclose(tfp);
		tfp = NULL;
	}
	else {
		*error = MB_ERROR_OPEN_FAIL;
		status = MB_FAILURE;
	}

	/* allocate memory if necessary */
	if (status == MB_SUCCESS && *merge_altitude_alloc < nrecord) {
		size = nrecord * sizeof(double);
		status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_altitude_time_d, error);
		if (status == MB_SUCCESS)
			status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_altitude_altitude, error);
		if (status == MB_SUCCESS)
			*merge_altitude_alloc = nrecord;
		n_time_d = *merge_altitude_time_d;
		n_altitude = *merge_altitude_altitude;
	}

	/* read the records */
	if (status == MB_SUCCESS) {
		bool altitude_ok;
		nrecord = 0;
		if ((tfp = fopen(merge_altitude_file, "r")) == NULL) {
			*error = MB_ERROR_OPEN_FAIL;
			status = MB_FAILURE;
		}
		else {
			/* loop over reading the records - handle the different formats */
			while ((result = fgets(buffer, nchar, tfp)) == buffer) {
				altitude_ok = false;

				/* deal with altitude in form: time_d altitude */
				if (merge_altitude_format == MB_PR_ALTITUDE_FORMAT_TA) {
					nget = sscanf(buffer, "%lf %lf", &n_time_d[nrecord], &n_altitude[nrecord]);
					if (nget == 2)
						altitude_ok = true;
				}

				/* deal with altitude in form: yr mon day hour min sec altitude */
				else if (merge_altitude_format == MB_PR_ALTITUDE_FORMAT_YMDHMSA) {
					nget = sscanf(buffer, "%d %d %d %d %d %lf %lf", &time_i[0], &time_i[1], &time_i[2], &time_i[3], &time_i[4],
					              &sec, &n_altitude[nrecord]);
					time_i[5] = (int)sec;
					time_i[6] = 1000000 * (sec - time_i[5]);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 7)
						altitude_ok = true;
				}

				/* deal with altitude in form: yr jday hour min sec altitude */
				else if (merge_altitude_format == MB_PR_ALTITUDE_FORMAT_YJHMSA) {
					nget = sscanf(buffer, "%d %d %d %d %lf %lf", &time_j[0], &time_j[1], &ihr, &time_j[2], &sec,
					              &n_altitude[nrecord]);
					time_j[2] = time_j[2] + 60 * ihr;
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 6)
						altitude_ok = true;
				}

				/* deal with altitude in form: yr jday daymin sec altitude */
				else if (merge_altitude_format == MB_PR_ALTITUDE_FORMAT_YJMSA) {
					nget = sscanf(buffer, "%d %d %d %lf %lf", &time_j[0], &time_j[1], &time_j[2], &sec, &n_altitude[nrecord]);
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 5)
						altitude_ok = true;
				}

				/* skip a line with a value that is not a number */
				altitude_ok = altitude_ok && isfinite(n_time_d[nrecord]) && isfinite(n_altitude[nrecord]);

				/* output some debug values */
				if (verbose >= 5 && altitude_ok) {
					fprintf(stderr, "\ndbg5  New altitude point read in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       altitude[%d]: %f %f\n", nrecord, n_time_d[nrecord], n_altitude[nrecord]);
				}
				else if (verbose >= 5) {
					fprintf(stderr, "\ndbg5  Error parsing line in altitude file in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       line: %s\n", buffer);
				}

				/* check for reverses or repeats in time */
				if (altitude_ok) {
					if (nrecord == 0)
						nrecord++;
					else if (n_time_d[nrecord] > n_time_d[nrecord - 1])
						nrecord++;
					else if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1] && verbose >= 5) {
						fprintf(stderr, "\ndbg5  altitude time error in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       altitude[%d]: %f %f\n", nrecord - 1, n_time_d[nrecord - 1],
						        n_altitude[nrecord - 1]);
						fprintf(stderr, "dbg5       altitude[%d]: %f %f\n", nrecord, n_time_d[nrecord], n_altitude[nrecord]);
					}
				}
				strncpy(buffer, "", sizeof(buffer));
			}

			/* get the good record count */
			*merge_altitude_num = nrecord;

			/* close the file */
			fclose(tfp);
		}
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       merge_altitude_num:               %d\n", *merge_altitude_num);
		fprintf(stderr, "dbg2       merge_altitude_alloc:             %d\n", *merge_altitude_alloc);
		fprintf(stderr, "dbg2       merge_altitude_time_d *:          %p\n", *merge_altitude_time_d);
		fprintf(stderr, "dbg2       merge_altitude_altitude *:        %p\n", *merge_altitude_altitude);
		fprintf(stderr, "dbg2       error:                            %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:                           %d\n", status);
	}

	/* return success */
	return (status);
}

/*--------------------------------------------------------------------*/

int mb_loadheadingdata(int verbose, char *merge_heading_file, int merge_heading_format, int *merge_heading_num,
                       int *merge_heading_alloc, double **merge_heading_time_d, double **merge_heading_heading, int *error) {
	char buffer[MBP_FILENAMESIZE], *result;
	int nrecord;
	int nchar, nget;
	size_t size;
	FILE *tfp;
	int time_i[7], time_j[6], ihr;
	double sec;
	double time_d, lon, lat, sensordepth, speed, roll, pitch, heave;
	double *n_time_d;
	double *n_heading;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                          %d\n", verbose);
		fprintf(stderr, "dbg2       merge_heading_file:               %s\n", merge_heading_file);
		fprintf(stderr, "dbg2       merge_heading_format:             %d\n", merge_heading_format);
		fprintf(stderr, "dbg2       merge_heading_num *:              %p\n", merge_heading_num);
		fprintf(stderr, "dbg2       merge_heading_num:                %d\n", *merge_heading_num);
		fprintf(stderr, "dbg2       merge_heading_alloc *:            %p\n", merge_heading_alloc);
		fprintf(stderr, "dbg2       merge_heading_alloc:              %d\n", *merge_heading_alloc);
		fprintf(stderr, "dbg2       merge_heading_time_d **:          %p\n", merge_heading_time_d);
		fprintf(stderr, "dbg2       merge_heading_time_d *:           %p\n", *merge_heading_time_d);
		fprintf(stderr, "dbg2       merge_heading_heading **:         %p\n", merge_heading_heading);
		fprintf(stderr, "dbg2       merge_heading_heading *:          %p\n", *merge_heading_heading);
	}

	/* set max number of characters to be read at a time */
	nchar = MBP_FILENAMESIZE - 1;

	int status = MB_SUCCESS;

	/* count the records */
	*error = MB_ERROR_NO_ERROR;
	nrecord = 0;
	if (merge_heading_format == MB_PR_HEADING_FORMAT_NAVLAB) {
		/* Kongsberg Navlab binary: count records from file size */
		FILE *bfp;
		if ((bfp = fopen(merge_heading_file, "rb")) != NULL) {
			fseeko(bfp, 0, SEEK_END);
			off_t filesize = ftello(bfp);
			fclose(bfp);
			nrecord = (int)(filesize / (21 * sizeof(double)));
		}
		else {
			*error = MB_ERROR_OPEN_FAIL;
			status = MB_FAILURE;
		}
	}
	else if ((tfp = fopen(merge_heading_file, "r")) != NULL) {
		/* loop over reading the records */
		while ((result = fgets(buffer, nchar, tfp)) == buffer)
			nrecord++;

		/* close the file */
		fclose(tfp);
		tfp = NULL;
	}
	else {
		*error = MB_ERROR_OPEN_FAIL;
		status = MB_FAILURE;
	}

	/* allocate memory if necessary */
	if (status == MB_SUCCESS && *merge_heading_alloc < nrecord) {
		size = nrecord * sizeof(double);
		status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_heading_time_d, error);
		if (status == MB_SUCCESS)
			status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_heading_heading, error);
		if (status == MB_SUCCESS)
			*merge_heading_alloc = nrecord;
		n_time_d = *merge_heading_time_d;
		n_heading = *merge_heading_heading;
	}

	/* read the records */
	if (status == MB_SUCCESS) {
		bool heading_ok;
		nrecord = 0;
		if (merge_heading_format == MB_PR_HEADING_FORMAT_NAVLAB) {
			/* Kongsberg Navlab binary format
			 *   [0] time_d (Unix epoch seconds)
			 *   [6] heading (degrees, 0-360, clockwise from north)
			 */
			FILE *bfp;
			if ((bfp = fopen(merge_heading_file, "rb")) == NULL) {
				*error = MB_ERROR_OPEN_FAIL;
				status = MB_FAILURE;
			}
			else {
				bool swap = (mb_swap_check() == MB_YES);
				double brec[21];
				while (fread(brec, sizeof(double), 21, bfp) == 21) {
					if (!swap)
						for (int ii = 0; ii < 21; ii++)
							mb_swap_double(&brec[ii]);
					n_time_d[nrecord]  = brec[0];
					n_heading[nrecord] = brec[6];
					if (verbose >= 5) {
						fprintf(stderr, "\ndbg5  New heading point read in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       heading[%d]: %f %f\n", nrecord,
						        n_time_d[nrecord], n_heading[nrecord]);
					}
					if (nrecord == 0)
						nrecord++;
					else if (n_time_d[nrecord] > n_time_d[nrecord - 1])
						nrecord++;
					else if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1] && verbose >= 5) {
						fprintf(stderr, "\ndbg5  heading time error in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       heading[%d]: %f %f\n", nrecord - 1,
						        n_time_d[nrecord - 1], n_heading[nrecord - 1]);
						fprintf(stderr, "dbg5       heading[%d]: %f %f\n", nrecord,
						        n_time_d[nrecord], n_heading[nrecord]);
					}
				}
				*merge_heading_num = nrecord;
				fclose(bfp);
			}
		}
		else if ((tfp = fopen(merge_heading_file, "r")) == NULL) {
			*error = MB_ERROR_OPEN_FAIL;
			status = MB_FAILURE;
		}
		else {
			/* loop over reading the records - handle the different formats */
			while ((result = fgets(buffer, nchar, tfp)) == buffer) {
				heading_ok = false;

				/* deal with heading in form: time_d heading */
				if (merge_heading_format == MB_PR_HEADING_FORMAT_TH) {
					nget = sscanf(buffer, "%lf %lf", &n_time_d[nrecord], &n_heading[nrecord]);
					if (nget == 2)
						heading_ok = true;
				}

				/* deal with heading in form: yr mon day hour min sec heading */
				else if (merge_heading_format == MB_PR_HEADING_FORMAT_YMDHMSH) {
					nget = sscanf(buffer, "%d %d %d %d %d %lf %lf", &time_i[0], &time_i[1], &time_i[2], &time_i[3], &time_i[4],
					              &sec, &n_heading[nrecord]);
					time_i[5] = (int)sec;
					time_i[6] = 1000000 * (sec - time_i[5]);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 7)
						heading_ok = true;
				}

				/* deal with heading in form: yr jday hour min sec heading */
				else if (merge_heading_format == MB_PR_HEADING_FORMAT_YJHMSH) {
					nget = sscanf(buffer, "%d %d %d %d %lf %lf", &time_j[0], &time_j[1], &ihr, &time_j[2], &sec,
					              &n_heading[nrecord]);
					time_j[2] = time_j[2] + 60 * ihr;
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 6)
						heading_ok = true;
				}

				/* deal with heading in form: yr jday daymin sec heading */
				else if (merge_heading_format == MB_PR_HEADING_FORMAT_YJMSH) {
					nget = sscanf(buffer, "%d %d %d %lf %lf", &time_j[0], &time_j[1], &time_j[2], &sec, &n_heading[nrecord]);
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 5)
						heading_ok = true;
				}

				/* deal with heading in form: yr mon day hour min sec time_d lon lat heading speed draft*/
				else if (merge_heading_format == MB_PR_HEADING_FORMAT_FBT) {
					nget = sscanf(buffer, "%d %d %d %d %d %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf", &time_i[0], &time_i[1],
					              &time_i[2], &time_i[3], &time_i[4], &sec, &n_time_d[nrecord], &lon, &lat, &n_heading[nrecord],
					              &speed, &sensordepth, &roll, &pitch, &heave);
					if (nget >= 10)
						heading_ok = true;
					if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1])
						heading_ok = false;
				}

				/* deal with nav in Schmidt Ocean Institute RVDAS form:
				    Timestamp,Header,Roll_deg,Pitch_deg,HeadingTrue_deg,OrientStatus,Latitude_ddeg,Longitude_ddeg,PositionStatus,VelocityFwd_m/s,VelocityStbd_m/s,VelocityDown_m/s,Altitude_m,Altitude_Status,Depth_m,Depth_Used
				    2024-03-02T07:05:39.312291Z,$SPRINT,-2.7356,-1.87866,17.0837,1,-25.21617622,-90.36081369,1,0.004,0.002,-0.005,0.55,1,1076.81,1,
				     */
				else if (merge_heading_format == MB_PR_HEADING_FORMAT_RVDAS) {
					int position_status;
					int attitude_status;
					int altitude_status;
					int depth_status;
					double vel_fwd, vel_stbd, vel_down;
					double altitude;
					double lon, lat;
					nget =
					    sscanf(buffer, "%d-%d-%dT%d:%d:%lfZ,$SPRINT,%lf,%lf,%lf,%d,%lf,%lf,%d,%lf,%lf,%lf,%lf,%d,%lf,%d", 
					    	&time_i[0], &time_i[1], &time_i[2], &time_i[3], &time_i[4], &sec, 
					    	&roll, &pitch, &n_heading[nrecord], &attitude_status, &lat, &lon, &position_status, 
					    	&vel_fwd, &vel_stbd, &vel_down, &altitude, &altitude_status, &sensordepth, &depth_status);
					time_i[5] = (int)floor(sec);
					time_i[6] = (int)((sec - time_i[5]) * 1000000);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 20)
						heading_ok = true;
				}

				/* skip a line with a value that is not a number */
				heading_ok = heading_ok && isfinite(n_time_d[nrecord]) && isfinite(n_heading[nrecord]);

				/* output some debug values */
				if (verbose >= 5 && heading_ok) {
					fprintf(stderr, "\ndbg5  New heading point read in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       heading[%d]: %f %f\n", nrecord, n_time_d[nrecord], n_heading[nrecord]);
				}
				else if (verbose >= 5) {
					fprintf(stderr, "\ndbg5  Error parsing line in heading file in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       line: %s\n", buffer);
				}

				/* check for reverses or repeats in time */
				if (heading_ok) {
					if (nrecord == 0)
						nrecord++;
					else if (n_time_d[nrecord] > n_time_d[nrecord - 1])
						nrecord++;
					else if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1] && verbose >= 5) {
						fprintf(stderr, "\ndbg5  heading time error in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       heading[%d]: %f %f\n", nrecord - 1, n_time_d[nrecord - 1],
						        n_heading[nrecord - 1]);
						fprintf(stderr, "dbg5       heading[%d]: %f %f\n", nrecord, n_time_d[nrecord], n_heading[nrecord]);
					}
				}
				strncpy(buffer, "", sizeof(buffer));
			}

			/* get the good record count */
			*merge_heading_num = nrecord;

			/* close the file */
			fclose(tfp);
		}
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       merge_heading_num:                %d\n", *merge_heading_num);
		fprintf(stderr, "dbg2       merge_heading_alloc:              %d\n", *merge_heading_alloc);
		fprintf(stderr, "dbg2       merge_heading_time_d *:           %p\n", *merge_heading_time_d);
		fprintf(stderr, "dbg2       merge_heading_heading *:          %p\n", *merge_heading_heading);
		fprintf(stderr, "dbg2       error:                            %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:                           %d\n", status);
	}

	/* return success */
	return (status);
}

/*--------------------------------------------------------------------*/

int mb_loadattitudedata(int verbose, char *merge_attitude_file, int merge_attitude_format, int *merge_attitude_num,
                        int *merge_attitude_alloc, double **merge_attitude_time_d, double **merge_attitude_roll,
                        double **merge_attitude_pitch, double **merge_attitude_heave, int *error) {
	char buffer[MBP_FILENAMESIZE], *result;
	int nrecord;
	int nchar, nget;
	size_t size;
	FILE *tfp;
	bool attitude_ok;
	int time_i[7], time_j[6], ihr;
	double sec;
	double time_d, lon, lat, sensordepth, heading, speed;
	double *n_time_d;
	double *n_roll;
	double *n_pitch;
	double *n_heave;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                          %d\n", verbose);
		fprintf(stderr, "dbg2       merge_attitude_file:              %s\n", merge_attitude_file);
		fprintf(stderr, "dbg2       merge_attitude_format:            %d\n", merge_attitude_format);
		fprintf(stderr, "dbg2       merge_attitude_num *:             %p\n", merge_attitude_num);
		fprintf(stderr, "dbg2       merge_attitude_num:               %d\n", *merge_attitude_num);
		fprintf(stderr, "dbg2       merge_attitude_alloc *:           %p\n", merge_attitude_alloc);
		fprintf(stderr, "dbg2       merge_attitude_alloc:             %d\n", *merge_attitude_alloc);
		fprintf(stderr, "dbg2       merge_attitude_time_d **:         %p\n", merge_attitude_time_d);
		fprintf(stderr, "dbg2       merge_attitude_time_d *:          %p\n", *merge_attitude_time_d);
		fprintf(stderr, "dbg2       merge_attitude_roll **:           %p\n", merge_attitude_roll);
		fprintf(stderr, "dbg2       merge_attitude_roll *:            %p\n", *merge_attitude_roll);
		fprintf(stderr, "dbg2       merge_attitude_pitch **:          %p\n", merge_attitude_pitch);
		fprintf(stderr, "dbg2       merge_attitude_pitch *:           %p\n", *merge_attitude_pitch);
		fprintf(stderr, "dbg2       merge_attitude_heave **:          %p\n", merge_attitude_heave);
		fprintf(stderr, "dbg2       merge_attitude_heave *:           %p\n", *merge_attitude_heave);
	}

	/* set max number of characters to be read at a time */
	nchar = MBP_FILENAMESIZE - 1;

	int status = MB_SUCCESS;

	/* count the records */
	*error = MB_ERROR_NO_ERROR;
	nrecord = 0;
	if (merge_attitude_format == MB_PR_ATTITUDE_FORMAT_NAVLAB) {
		/* Kongsberg Navlab binary: count records from file size */
		FILE *bfp;
		if ((bfp = fopen(merge_attitude_file, "rb")) != NULL) {
			fseeko(bfp, 0, SEEK_END);
			off_t filesize = ftello(bfp);
			fclose(bfp);
			nrecord = (int)(filesize / (21 * sizeof(double)));
		}
		else {
			*error = MB_ERROR_OPEN_FAIL;
			status = MB_FAILURE;
		}
	}
	else if ((tfp = fopen(merge_attitude_file, "r")) != NULL) {
		/* loop over reading the records */
		while ((result = fgets(buffer, nchar, tfp)) == buffer)
			nrecord++;

		/* close the file */
		fclose(tfp);
		tfp = NULL;
	}
	else {
		*error = MB_ERROR_OPEN_FAIL;
		status = MB_FAILURE;
	}

	/* allocate memory if necessary */
	if (status == MB_SUCCESS && *merge_attitude_alloc < nrecord) {
		size = nrecord * sizeof(double);
		status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_attitude_time_d, error);
		if (status == MB_SUCCESS)
			status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_attitude_roll, error);
		if (status == MB_SUCCESS)
			status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_attitude_pitch, error);
		if (status == MB_SUCCESS)
			status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_attitude_heave, error);
		if (status == MB_SUCCESS)
			*merge_attitude_alloc = nrecord;
		n_time_d = *merge_attitude_time_d;
		n_roll = *merge_attitude_roll;
		n_pitch = *merge_attitude_pitch;
		n_heave = *merge_attitude_heave;
	}

	/* read the records */
	if (status == MB_SUCCESS) {
		nrecord = 0;
		if (merge_attitude_format == MB_PR_ATTITUDE_FORMAT_NAVLAB) {
			/* Kongsberg Navlab binary format
			 *   [0] time_d (Unix epoch seconds)
			 *   [4] roll   (degrees, same values and sign as the roll of the
			 *              Kongsberg kmall attitude written with the same data;
			 *              passed on unchanged as the kmall reader does)
			 *   [5] pitch  (degrees, positive bow up)
			 * Fields [7] and [8] are the north and east velocities, not attitude
			 * Heave not available; set to 0.0
			 */
			FILE *bfp;
			if ((bfp = fopen(merge_attitude_file, "rb")) == NULL) {
				*error = MB_ERROR_OPEN_FAIL;
				status = MB_FAILURE;
			}
			else {
				bool swap = (mb_swap_check() == MB_YES);
				double brec[21];
				while (fread(brec, sizeof(double), 21, bfp) == 21) {
					if (!swap)
						for (int ii = 0; ii < 21; ii++)
							mb_swap_double(&brec[ii]);
					n_time_d[nrecord] = brec[0];
					n_roll[nrecord]   = brec[4];
					n_pitch[nrecord]  = brec[5];
					n_heave[nrecord]  = 0.0;
					if (verbose >= 5) {
						fprintf(stderr, "\ndbg5  New attitude point read in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       attitude[%d]: %f %f %f %f\n", nrecord,
						        n_time_d[nrecord], n_roll[nrecord], n_pitch[nrecord], n_heave[nrecord]);
					}
					if (nrecord == 0)
						nrecord++;
					else if (n_time_d[nrecord] > n_time_d[nrecord - 1])
						nrecord++;
					else if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1] && verbose >= 5) {
						fprintf(stderr, "\ndbg5  attitude time error in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       attitude[%d]: %f %f %f %f\n", nrecord - 1,
						        n_time_d[nrecord - 1], n_roll[nrecord - 1], n_pitch[nrecord - 1], n_heave[nrecord - 1]);
						fprintf(stderr, "dbg5       attitude[%d]: %f %f %f %f\n", nrecord,
						        n_time_d[nrecord], n_roll[nrecord], n_pitch[nrecord], n_heave[nrecord]);
					}
				}
				*merge_attitude_num = nrecord;
				fclose(bfp);
			}
		}
		else if ((tfp = fopen(merge_attitude_file, "r")) == NULL) {
			*error = MB_ERROR_OPEN_FAIL;
			status = MB_FAILURE;
		}
		else {
			/* loop over reading the records - handle the different formats */
			while ((result = fgets(buffer, nchar, tfp)) == buffer) {
				attitude_ok = false;

				/* deal with attitude in form: time_d roll pitch heave */
				if (merge_attitude_format == MB_PR_ATTITUDE_FORMAT_TRPH) {
					nget = sscanf(buffer, "%lf %lf %lf %lf", &n_time_d[nrecord], &n_roll[nrecord], &n_pitch[nrecord],
					              &n_heave[nrecord]);
					if (nget == 4)
						attitude_ok = true;
				}

				/* deal with attitude in form: yr mon day hour min sec roll pitch heave */
				else if (merge_attitude_format == MB_PR_ATTITUDE_FORMAT_YMDHMSRPH) {
					nget = sscanf(buffer, "%d %d %d %d %d %lf %lf %lf %lf", &time_i[0], &time_i[1], &time_i[2], &time_i[3],
					              &time_i[4], &sec, &n_roll[nrecord], &n_pitch[nrecord], &n_heave[nrecord]);
					time_i[5] = (int)sec;
					time_i[6] = 1000000 * (sec - time_i[5]);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 9)
						attitude_ok = true;
				}

				/* deal with attitude in form: yr jday hour min sec roll pitch heave */
				else if (merge_attitude_format == MB_PR_ATTITUDE_FORMAT_YJHMSRPH) {
					nget = sscanf(buffer, "%d %d %d %d %lf %lf %lf %lf", &time_j[0], &time_j[1], &ihr, &time_j[2], &sec,
					              &n_roll[nrecord], &n_pitch[nrecord], &n_heave[nrecord]);
					time_j[2] = time_j[2] + 60 * ihr;
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 8)
						attitude_ok = true;
				}

				/* deal with attitude in form: yr jday daymin sec roll pitch heave */
				else if (merge_attitude_format == MB_PR_ATTITUDE_FORMAT_YJMSRPH) {
					nget = sscanf(buffer, "%d %d %d %lf %lf %lf %lf", &time_j[0], &time_j[1], &time_j[2], &sec, &n_roll[nrecord],
					              &n_pitch[nrecord], &n_heave[nrecord]);
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 7)
						attitude_ok = true;
				}

				/* deal with attitude in form: yr mon day hour min sec time_d lon lat heading speed sensordepth roll pitch heave
				 */
				else if (merge_attitude_format == MB_PR_ATTITUDE_FORMAT_FBT) {
					nget = sscanf(buffer, "%d %d %d %d %d %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf", &time_i[0], &time_i[1],
					              &time_i[2], &time_i[3], &time_i[4], &sec, &n_time_d[nrecord], &lon, &lat, &heading, &speed,
					              &sensordepth, &n_roll[nrecord], &n_pitch[nrecord], &n_heave[nrecord]);
					if (nget >= 15)
						attitude_ok = true;
					if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1])
						attitude_ok = false;
				}

				/* deal with nav in Schmidt Ocean Institute RVDAS form:
				    Timestamp,Header,Roll_deg,Pitch_deg,HeadingTrue_deg,OrientStatus,Latitude_ddeg,Longitude_ddeg,PositionStatus,VelocityFwd_m/s,VelocityStbd_m/s,VelocityDown_m/s,Altitude_m,Altitude_Status,Depth_m,Depth_Used
				    2024-03-02T07:05:39.312291Z,$SPRINT,-2.7356,-1.87866,17.0837,1,-25.21617622,-90.36081369,1,0.004,0.002,-0.005,0.55,1,1076.81,1,
				     */
				else if (merge_attitude_format == MB_PR_ATTITUDE_FORMAT_RVDAS) {
					int position_status;
					int attitude_status;
					int altitude_status;
					int depth_status;
					double vel_fwd, vel_stbd, vel_down;
					double altitude;
					double lon, lat;
					nget =
					    sscanf(buffer, "%d-%d-%dT%d:%d:%lfZ,$SPRINT,%lf,%lf,%lf,%d,%lf,%lf,%d,%lf,%lf,%lf,%lf,%d,%lf,%d", 
					    	&time_i[0], &time_i[1], &time_i[2], &time_i[3], &time_i[4], &sec, 
					    	&n_roll[nrecord], &n_pitch[nrecord], &heading, &attitude_status, &lat, &lon, &position_status, 
					    	&vel_fwd, &vel_stbd, &vel_down, &altitude, &altitude_status, &sensordepth, &depth_status);
					time_i[5] = (int)floor(sec);
					time_i[6] = (int)((sec - time_i[5]) * 1000000);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					n_heave[nrecord] = 0.0;
					if (nget == 20)
						attitude_ok = true;
				}

				/* skip a line with a value that is not a number */
				attitude_ok = attitude_ok && isfinite(n_time_d[nrecord]) && isfinite(n_roll[nrecord])
				         && isfinite(n_pitch[nrecord]) && isfinite(n_heave[nrecord]);

				/* output some debug values */
				if (verbose >= 5 && attitude_ok) {
					fprintf(stderr, "\ndbg5  New attitude point read in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       attitude[%d]: %f %f %f %f\n", nrecord, n_time_d[nrecord], n_roll[nrecord],
					        n_pitch[nrecord], n_heave[nrecord]);
				}
				else if (verbose >= 5) {
					fprintf(stderr, "\ndbg5  Error parsing line in attitude file in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       line: %s\n", buffer);
				}

				/* check for reverses or repeats in time */
				if (attitude_ok) {
					if (nrecord == 0)
						nrecord++;
					else if (n_time_d[nrecord] > n_time_d[nrecord - 1])
						nrecord++;
					else if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1] && verbose >= 5) {
						fprintf(stderr, "\ndbg5  attitude time error in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       attitude[%d]: %f %f %f %f\n", nrecord - 1, n_time_d[nrecord - 1],
						        n_roll[nrecord - 1], n_pitch[nrecord - 1], n_heave[nrecord - 1]);
						fprintf(stderr, "dbg5       attitude[%d]: %f %f %f %f\n", nrecord, n_time_d[nrecord], n_roll[nrecord],
						        n_pitch[nrecord], n_heave[nrecord]);
					}
				}
				strncpy(buffer, "", sizeof(buffer));
			}

			/* get the good record count */
			*merge_attitude_num = nrecord;

			/* close the file */
			fclose(tfp);
		}
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       merge_attitude_num:               %d\n", *merge_attitude_num);
		fprintf(stderr, "dbg2       merge_attitude_alloc:             %d\n", *merge_attitude_alloc);
		fprintf(stderr, "dbg2       merge_attitude_time_d *:          %p\n", *merge_attitude_time_d);
		fprintf(stderr, "dbg2       merge_attitude_roll *:            %p\n", *merge_attitude_roll);
		fprintf(stderr, "dbg2       merge_attitude_pitch *:           %p\n", *merge_attitude_pitch);
		fprintf(stderr, "dbg2       merge_attitude_heave *:           %p\n", *merge_attitude_heave);
		fprintf(stderr, "dbg2       error:                            %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:                           %d\n", status);
	}

	/* return success */
	return (status);
}
/*--------------------------------------------------------------------*/

int mb_loadsoundspeeddata(int verbose, char *merge_soundspeed_file, int merge_soundspeed_format, int *merge_soundspeed_num,
                          int *merge_soundspeed_alloc, double **merge_soundspeed_time_d, double **merge_soundspeed_soundspeed,
                          int *error) {
	char buffer[MBP_FILENAMESIZE], *result;
	int nrecord;
	int nchar, nget;
	size_t size;
	FILE *tfp;
	bool soundspeed_ok;
	int time_i[7], time_j[6], ihr;
	double sec;
	double time_d;
	double *n_time_d;
	double *n_soundspeed;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                          %d\n", verbose);
		fprintf(stderr, "dbg2       merge_soundspeed_file:            %s\n", merge_soundspeed_file);
		fprintf(stderr, "dbg2       merge_soundspeed_format:          %d\n", merge_soundspeed_format);
		fprintf(stderr, "dbg2       merge_soundspeed_num *:           %p\n", merge_soundspeed_num);
		fprintf(stderr, "dbg2       merge_soundspeed_num:             %d\n", *merge_soundspeed_num);
		fprintf(stderr, "dbg2       merge_soundspeed_alloc *:         %p\n", merge_soundspeed_alloc);
		fprintf(stderr, "dbg2       merge_soundspeed_alloc:           %d\n", *merge_soundspeed_alloc);
		fprintf(stderr, "dbg2       merge_soundspeed_time_d **:       %p\n", merge_soundspeed_time_d);
		fprintf(stderr, "dbg2       merge_soundspeed_time_d *:        %p\n", *merge_soundspeed_time_d);
		fprintf(stderr, "dbg2       merge_soundspeed_soundspeed **:   %p\n", merge_soundspeed_soundspeed);
		fprintf(stderr, "dbg2       merge_soundspeed_soundspeed *:    %p\n", *merge_soundspeed_soundspeed);
	}

	/* set max number of characters to be read at a time */
	nchar = MBP_FILENAMESIZE - 1;

	int status = MB_SUCCESS;

	/* count the records */
	*error = MB_ERROR_NO_ERROR;
	nrecord = 0;
	if ((tfp = fopen(merge_soundspeed_file, "r")) != NULL) {
		/* loop over reading the records */
		while ((result = fgets(buffer, nchar, tfp)) == buffer)
			nrecord++;

		/* close the file */
		fclose(tfp);
		tfp = NULL;
	}
	else {
		*error = MB_ERROR_OPEN_FAIL;
		status = MB_FAILURE;
	}

	/* allocate memory if necessary */
	if (status == MB_SUCCESS && *merge_soundspeed_alloc < nrecord) {
		size = nrecord * sizeof(double);
		status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_soundspeed_time_d, error);
		if (status == MB_SUCCESS)
			status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_soundspeed_soundspeed, error);
		if (status == MB_SUCCESS)
			*merge_soundspeed_alloc = nrecord;
		n_time_d = *merge_soundspeed_time_d;
		n_soundspeed = *merge_soundspeed_soundspeed;
	}

	/* read the records */
	if (status == MB_SUCCESS) {
		nrecord = 0;
		if ((tfp = fopen(merge_soundspeed_file, "r")) == NULL) {
			*error = MB_ERROR_OPEN_FAIL;
			status = MB_FAILURE;
		}
		else {
			/* loop over reading the records - handle the different formats */
			while ((result = fgets(buffer, nchar, tfp)) == buffer) {
				soundspeed_ok = false;

				/* deal with soundspeed in form: time_d soundspeed */
				if (merge_soundspeed_format == MB_PR_SOUNDSPEED_FORMAT_TS) {
					nget = sscanf(buffer, "%lf %lf", &n_time_d[nrecord], &n_soundspeed[nrecord]);
					if (nget == 2)
						soundspeed_ok = true;
				}

				/* deal with soundspeed in form: yr mon day hour min sec soundspeed */
				else if (merge_soundspeed_format == MB_PR_SOUNDSPEED_FORMAT_YMDHMSS) {
					nget = sscanf(buffer, "%d %d %d %d %d %lf %lf", &time_i[0], &time_i[1], &time_i[2], &time_i[3], &time_i[4],
					              &sec, &n_soundspeed[nrecord]);
					time_i[5] = (int)sec;
					time_i[6] = 1000000 * (sec - time_i[5]);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 7)
						soundspeed_ok = true;
				}

				/* deal with soundspeed in form: yr jday hour min sec soundspeed */
				else if (merge_soundspeed_format == MB_PR_SOUNDSPEED_FORMAT_YJHMSS) {
					nget = sscanf(buffer, "%d %d %d %d %lf %lf", &time_j[0], &time_j[1], &ihr, &time_j[2], &sec,
					              &n_soundspeed[nrecord]);
					time_j[2] = time_j[2] + 60 * ihr;
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 6)
						soundspeed_ok = true;
				}

				/* deal with soundspeed in form: yr jday daymin sec soundspeed */
				else if (merge_soundspeed_format == MB_PR_SOUNDSPEED_FORMAT_YJMSS) {
					nget = sscanf(buffer, "%d %d %d %lf %lf", &time_j[0], &time_j[1], &time_j[2], &sec, &n_soundspeed[nrecord]);
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 5)
						soundspeed_ok = true;
				}

				/* skip a line with a value that is not a number */
				soundspeed_ok = soundspeed_ok && isfinite(n_time_d[nrecord]) && isfinite(n_soundspeed[nrecord]);

				/* output some debug values */
				if (verbose >= 5 && soundspeed_ok) {
					fprintf(stderr, "\ndbg5  New soundspeed point read in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       soundspeed[%d]: %f %f\n", nrecord, n_time_d[nrecord], n_soundspeed[nrecord]);
				}
				else if (verbose >= 5) {
					fprintf(stderr, "\ndbg5  Error parsing line in soundspeed file in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       line: %s\n", buffer);
				}

				/* check for reverses or repeats in time */
				if (soundspeed_ok) {
					if (nrecord == 0)
						nrecord++;
					else if (n_time_d[nrecord] > n_time_d[nrecord - 1])
						nrecord++;
					else if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1] && verbose >= 5) {
						fprintf(stderr, "\ndbg5  soundspeed time error in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       soundspeed[%d]: %f %f\n", nrecord - 1, n_time_d[nrecord - 1],
						        n_soundspeed[nrecord - 1]);
						fprintf(stderr, "dbg5       soundspeed[%d]: %f %f\n", nrecord, n_time_d[nrecord], n_soundspeed[nrecord]);
					}
				}
				strncpy(buffer, "", sizeof(buffer));
			}

			/* get the good record count */
			*merge_soundspeed_num = nrecord;

			/* close the file */
			fclose(tfp);
		}
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       merge_soundspeed_num:             %d\n", *merge_soundspeed_num);
		fprintf(stderr, "dbg2       merge_soundspeed_alloc:           %d\n", *merge_soundspeed_alloc);
		fprintf(stderr, "dbg2       merge_soundspeed_time_d *:        %p\n", *merge_soundspeed_time_d);
		fprintf(stderr, "dbg2       merge_soundspeed_soundspeed *:    %p\n", *merge_soundspeed_soundspeed);
		fprintf(stderr, "dbg2       error:                            %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:                           %d\n", status);
	}

	/* return success */
	return (status);
}

/*--------------------------------------------------------------------*/

int mb_loadtimeshiftdata(int verbose, char *merge_timeshift_file, int merge_timeshift_format, int *merge_timeshift_num,
                         int *merge_timeshift_alloc, double **merge_timeshift_time_d, double **merge_timeshift_timeshift,
                         int *error) {
	char buffer[MBP_FILENAMESIZE], *result;
	int nrecord;
	int nchar, nget;
	size_t size;
	FILE *tfp;
	bool timeshift_ok;
	int time_i[7], time_j[6], ihr;
	double sec;
	double time_d;
	double *n_time_d;
	double *n_timeshift;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                          %d\n", verbose);
		fprintf(stderr, "dbg2       merge_timeshift_file:             %s\n", merge_timeshift_file);
		fprintf(stderr, "dbg2       merge_timeshift_format:           %d\n", merge_timeshift_format);
		fprintf(stderr, "dbg2       merge_timeshift_num *:            %p\n", merge_timeshift_num);
		fprintf(stderr, "dbg2       merge_timeshift_num:              %d\n", *merge_timeshift_num);
		fprintf(stderr, "dbg2       merge_timeshift_alloc *:          %p\n", merge_timeshift_alloc);
		fprintf(stderr, "dbg2       merge_timeshift_alloc:            %d\n", *merge_timeshift_alloc);
		fprintf(stderr, "dbg2       merge_timeshift_time_d **:        %p\n", merge_timeshift_time_d);
		fprintf(stderr, "dbg2       merge_timeshift_time_d *:         %p\n", *merge_timeshift_time_d);
		fprintf(stderr, "dbg2       merge_timeshift_timeshift **:     %p\n", merge_timeshift_timeshift);
		fprintf(stderr, "dbg2       merge_timeshift_timeshift *:      %p\n", *merge_timeshift_timeshift);
	}

	/* set max number of characters to be read at a time */
	nchar = MBP_FILENAMESIZE - 1;

	int status = MB_SUCCESS;

	/* count the records */
	*error = MB_ERROR_NO_ERROR;
	nrecord = 0;
	if ((tfp = fopen(merge_timeshift_file, "r")) != NULL) {
		/* loop over reading the records */
		while ((result = fgets(buffer, nchar, tfp)) == buffer)
			nrecord++;

		/* close the file */
		fclose(tfp);
		tfp = NULL;
	}
	else {
		*error = MB_ERROR_OPEN_FAIL;
		status = MB_FAILURE;
	}

	/* allocate memory if necessary */
	if (status == MB_SUCCESS && *merge_timeshift_alloc < nrecord) {
		size = nrecord * sizeof(double);
		status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_timeshift_time_d, error);
		if (status == MB_SUCCESS)
			status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)merge_timeshift_timeshift, error);
		if (status == MB_SUCCESS)
			*merge_timeshift_alloc = nrecord;
		n_time_d = *merge_timeshift_time_d;
		n_timeshift = *merge_timeshift_timeshift;
	}

	/* read the records */
	if (status == MB_SUCCESS) {
		nrecord = 0;
		if ((tfp = fopen(merge_timeshift_file, "r")) == NULL) {
			*error = MB_ERROR_OPEN_FAIL;
			status = MB_FAILURE;
		}
		else {
			/* loop over reading the records - handle the different formats */
			while ((result = fgets(buffer, nchar, tfp)) == buffer) {
				timeshift_ok = false;

				/* deal with timeshift in form: time_d timeshift */
				if (merge_timeshift_format == MB_PR_TIMESHIFT_FORMAT_TT) {
					nget = sscanf(buffer, "%lf %lf", &n_time_d[nrecord], &n_timeshift[nrecord]);
					if (nget == 2)
						timeshift_ok = true;
				}

				/* deal with timeshift in form: yr mon day hour min sec timeshift */
				else if (merge_timeshift_format == MB_PR_TIMESHIFT_FORMAT_YMDHMST) {
					nget = sscanf(buffer, "%d %d %d %d %d %lf %lf", &time_i[0], &time_i[1], &time_i[2], &time_i[3], &time_i[4],
					              &sec, &n_timeshift[nrecord]);
					time_i[5] = (int)sec;
					time_i[6] = 1000000 * (sec - time_i[5]);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 7)
						timeshift_ok = true;
				}

				/* deal with timeshift in form: yr jday hour min sec timeshift */
				else if (merge_timeshift_format == MB_PR_TIMESHIFT_FORMAT_YJHMST) {
					nget = sscanf(buffer, "%d %d %d %d %lf %lf", &time_j[0], &time_j[1], &ihr, &time_j[2], &sec,
					              &n_timeshift[nrecord]);
					time_j[2] = time_j[2] + 60 * ihr;
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 6)
						timeshift_ok = true;
				}

				/* deal with timeshift in form: yr jday daymin sec timeshift */
				else if (merge_timeshift_format == MB_PR_TIMESHIFT_FORMAT_YJMST) {
					nget = sscanf(buffer, "%d %d %d %lf %lf", &time_j[0], &time_j[1], &time_j[2], &sec, &n_timeshift[nrecord]);
					time_j[3] = (int)sec;
					time_j[4] = 1000000 * (sec - time_j[3]);
					mb_get_itime(verbose, time_j, time_i);
					mb_get_time(verbose, time_i, &time_d);
					n_time_d[nrecord] = time_d;
					if (nget == 5)
						timeshift_ok = true;
				}

				/* skip a line with a value that is not a number */
				timeshift_ok = timeshift_ok && isfinite(n_time_d[nrecord]) && isfinite(n_timeshift[nrecord]);

				/* output some debug values */
				if (verbose >= 5 && timeshift_ok) {
					fprintf(stderr, "\ndbg5  New timeshift point read in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       timeshift[%d]: %f %f\n", nrecord, n_time_d[nrecord], n_timeshift[nrecord]);
				}
				else if (verbose >= 5) {
					fprintf(stderr, "\ndbg5  Error parsing line in timeshift file in function <%s>\n", __func__);
					fprintf(stderr, "dbg5       line: %s\n", buffer);
				}

				/* check for reverses or repeats in time */
				if (timeshift_ok) {
					if (nrecord == 0)
						nrecord++;
					else if (n_time_d[nrecord] > n_time_d[nrecord - 1])
						nrecord++;
					else if (nrecord > 0 && n_time_d[nrecord] <= n_time_d[nrecord - 1] && verbose >= 5) {
						fprintf(stderr, "\ndbg5  timeshift time error in function <%s>\n", __func__);
						fprintf(stderr, "dbg5       timeshift[%d]: %f %f\n", nrecord - 1, n_time_d[nrecord - 1],
						        n_timeshift[nrecord - 1]);
						fprintf(stderr, "dbg5       timeshift[%d]: %f %f\n", nrecord, n_time_d[nrecord], n_timeshift[nrecord]);
					}
				}
				strncpy(buffer, "", sizeof(buffer));
			}

			/* get the good record count */
			*merge_timeshift_num = nrecord;

			/* close the file */
			fclose(tfp);
		}
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       merge_timeshift_num:              %d\n", *merge_timeshift_num);
		fprintf(stderr, "dbg2       merge_timeshift_alloc:            %d\n", *merge_timeshift_alloc);
		fprintf(stderr, "dbg2       merge_timeshift_time_d *:         %p\n", *merge_timeshift_time_d);
		fprintf(stderr, "dbg2       merge_timeshift_timeshift *:      %p\n", *merge_timeshift_timeshift);
		fprintf(stderr, "dbg2       error:                            %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:                           %d\n", status);
	}

	/* return success */
	return (status);
}

/*--------------------------------------------------------------------*/

int mb_apply_time_latency(int verbose, int data_num, double *data_time_d, int time_latency_mode, double time_latency_static,
                          int time_latency_num, double *time_latency_time_d, double *time_latency_value, int *error) {
	double time_latency;
	int interp_error = MB_ERROR_NO_ERROR;
	int j;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                          %d\n", verbose);
		fprintf(stderr, "dbg2       data_num:                         %d\n", data_num);
		fprintf(stderr, "dbg2       data_time_d:                      %p\n", data_time_d);
		fprintf(stderr, "dbg2       time_latency_mode:                %d\n", time_latency_mode);
		fprintf(stderr, "dbg2       time_latency_static:              %f\n", time_latency_static);
		fprintf(stderr, "dbg2       time_latency_num:                 %d\n", time_latency_num);
		fprintf(stderr, "dbg2       time_latency_time_d:              %p\n", time_latency_time_d);
		fprintf(stderr, "dbg2       time_latency_value:               %p\n", time_latency_value);
		for (int i = 0; i < time_latency_num; i++)
			fprintf(stderr, "dbg2          time_latency[%d]:              %f %f\n", i, time_latency_time_d[i],
			        time_latency_value[i]);
	}

	/* apply time_latency model to time data */
	if (time_latency_mode == MB_SENSOR_TIME_LATENCY_MODEL) {
		j = 0;
		for (int i = 0; i < data_num; i++) {
			/* int interp_status = */ mb_linear_interp(verbose, time_latency_time_d - 1, time_latency_value - 1, time_latency_num,
			                                 data_time_d[i], &time_latency, &j, &interp_error);
			data_time_d[i] -= time_latency;
		}
	}
	else if (time_latency_mode == MB_SENSOR_TIME_LATENCY_STATIC) {
		for (int i = 0; i < data_num; i++) {
			data_time_d[i] -= time_latency_static;
		}
	}

	const int status = MB_SUCCESS;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       error:                            %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:                           %d\n", status);
	}

	/* return success */
	return (status);
}

/*--------------------------------------------------------------------*/
/*	function mb_apply_time_filter smooths a time series. Each value is replaced
 *	by that of a straight line fitted to the samples around it, whose weights
 *	get smaller with their time from it (Gaussian: 1/e at filter_length). If the
 *	samples lie evenly on both sides this is their weighted mean. At the start
 *	and the end of the data the mean of the samples on one side would be that
 *	of another time: the position of a ship would be several metres off.
 *	The data can have gaps, e.g. between the files of a datalist.
 */
int mb_apply_time_filter(int verbose, int data_num, double *data_time_d, double *data_value, double filter_length, int *error) {
	double *data_value_filtered = NULL;

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                          %d\n", verbose);
		fprintf(stderr, "dbg2       data_num:                         %d\n", data_num);
		fprintf(stderr, "dbg2       data_time_d:                      %p\n", data_time_d);
		fprintf(stderr, "dbg2       data_value:                       %p\n", data_value);
		fprintf(stderr, "dbg2       filter_length:                    %f\n", filter_length);
	}

	/* apply a Gaussian time domain filter to the time series provided */
	const size_t size = data_num * sizeof(double);
	int status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)&data_value_filtered, error);
	if (status == MB_SUCCESS) {
		/* the weight of samples farther away than this is almost zero */
		const double time_max = 4.0 * filter_length;
		int j1 = 0;
		int j2 = 0;
		for (int i = 0; i < data_num; i++) {
			while (j1 < i && data_time_d[i] - data_time_d[j1] > time_max)
				j1++;
			j2 = MAX(i, j2);
			while (j2 < data_num - 1 && data_time_d[j2 + 1] - data_time_d[i] <= time_max)
				j2++;
			double sum = 0.0;
			double sum_t = 0.0;
			double sum_tt = 0.0;
			double sum_v = 0.0;
			double sum_tv = 0.0;
			for (int j = j1; j <= j2; j++) {
				const double dtol = (data_time_d[j] - data_time_d[i]) / filter_length;
				const double weight = exp(-dtol * dtol);
				sum += weight;
				sum_t += weight * dtol;
				sum_tt += weight * dtol * dtol;
				sum_v += weight * data_value[j];
				sum_tv += weight * dtol * data_value[j];
			}
			/* a line needs samples at different times */
			const double determinant = sum * sum_tt - sum_t * sum_t;
			if (determinant > 1.0e-9 * sum * sum)
				data_value_filtered[i] = (sum_tt * sum_v - sum_t * sum_tv) / determinant;
			else
				data_value_filtered[i] = sum_v / sum;
		}
		for (int i = 0; i < data_num; i++) {
			data_value[i] = data_value_filtered[i];
		}
		status = mb_freed(verbose, __FILE__, __LINE__, (void **)&data_value_filtered, error);
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       error:                            %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:                           %d\n", status);
	}

	/* return success */
	return (status);
}

/*--------------------------------------------------------------------*/
/*	function mb_apply_time_filter_heading applies the filter of
 *	mb_apply_time_filter() to headings (degrees). The headings are made
 *	continuous for the filter, so that those on both sides of north, such as
 *	359 and 1 degrees, have the mean 0 and not 180 degrees.
 */
int mb_apply_time_filter_heading(int verbose, int data_num, double *data_time_d, double *data_value, double filter_length,
                                 int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                          %d\n", verbose);
		fprintf(stderr, "dbg2       data_num:                         %d\n", data_num);
		fprintf(stderr, "dbg2       data_time_d:                      %p\n", data_time_d);
		fprintf(stderr, "dbg2       data_value:                       %p\n", data_value);
		fprintf(stderr, "dbg2       filter_length:                    %f\n", filter_length);
	}

	for (int i = 1; i < data_num; i++)
		data_value[i] = data_value[i - 1] + remainder(data_value[i] - data_value[i - 1], 360.0);

	const int status = mb_apply_time_filter(verbose, data_num, data_time_d, data_value, filter_length, error);

	for (int i = 0; i < data_num; i++) {
		data_value[i] = fmod(data_value[i], 360.0);
		if (data_value[i] < 0.0)
			data_value[i] += 360.0;
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return value:\n");
		fprintf(stderr, "dbg2       error:                            %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:                           %d\n", status);
	}

	/* return success */
	return (status);
}

/*--------------------------------------------------------------------*/
/*--------------------------------------------------------------------*/
/*	function mb_kmall_samples reads the samples of the '#SKM' (KMbinary) records of
 *	a Kongsberg kmall file. Only the samples of one motion sensor are read, MB_DATA_NAV1
 *	or MB_DATA_NAV2, or the first one in the file if motion_sensor is -1. Samples with one
 *	of the status bits in invalid are skipped, and so are samples not later than the
 *	previous one. The values are as mb_loadkmallnav() describes.
 */
static int mb_kmall_samples(int verbose, const char *nav_file, int motion_sensor, unsigned int invalid, int *nav_num,
                            double **nav_time_d, double **nav_lon, double **nav_lat, double **nav_speed,
                            double **nav_heading, double **nav_roll, double **nav_pitch, double **nav_heave, int *error) {
	/* record layout: 20 byte header, info part, samples (KMbinary: 4 byte "#KMB",
	   2 byte length, 2 byte version, time sec, nanosec, status, lat, lon (double),
	   then floats from the ellipsoid height on) */
	const size_t header_size = 20;
	const size_t sample_bytes_used = 76; /* up to and including velEast */

	int status = MB_SUCCESS;
	*error = MB_ERROR_NO_ERROR;
	*nav_num = 0;
	*nav_time_d = NULL;
	*nav_lon = NULL;
	*nav_lat = NULL;
	*nav_speed = NULL;
	*nav_heading = NULL;
	*nav_roll = NULL;
	*nav_pitch = NULL;
	*nav_heave = NULL;

	FILE *fp = fopen(nav_file, "rb");
	if (fp == NULL) {
		*error = MB_ERROR_OPEN_FAIL;
		status = MB_FAILURE;
	}

	char *buffer = NULL;
	size_t buffer_size = 0;
	int nalloc = 0;
	for (int pass = 0; status == MB_SUCCESS && pass < 2; pass++) {
		/* pass 0 counts the samples, pass 1 allocates the arrays and reads them */
		if (pass == 1) {
			if (nalloc < 1)
				break;
			const size_t size = nalloc * sizeof(double);
			status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)nav_time_d, error);
			if (status == MB_SUCCESS)
				status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)nav_lon, error);
			if (status == MB_SUCCESS)
				status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)nav_lat, error);
			if (status == MB_SUCCESS)
				status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)nav_speed, error);
			if (status == MB_SUCCESS)
				status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)nav_heading, error);
			if (status == MB_SUCCESS)
				status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)nav_roll, error);
			if (status == MB_SUCCESS)
				status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)nav_pitch, error);
			if (status == MB_SUCCESS)
				status = mb_mallocd(verbose, __FILE__, __LINE__, size, (void **)nav_heave, error);
			if (status != MB_SUCCESS)
				break;
			rewind(fp);
		}
		int n = 0;
		char header[20];
		while (fread(header, 1, header_size, fp) == header_size) {
			unsigned int num_bytes = 0;
			mb_get_binary_int(true, &header[0], &num_bytes);
			if (num_bytes < header_size + 4 || num_bytes > 10000000)
				break;
			const size_t body_size = num_bytes - header_size;
			if (strncmp(&header[4], "#SKM", 4) != 0) {
				if (fseek(fp, (long)body_size, SEEK_CUR) != 0)
					break;
				continue;
			}
			if (body_size > buffer_size) {
				status = mb_reallocd(verbose, __FILE__, __LINE__, body_size, (void **)&buffer, error);
				if (status != MB_SUCCESS) {
					buffer_size = 0;
					break;
				}
				buffer_size = body_size;
			}
			if (fread(buffer, 1, body_size, fp) != body_size)
				break;

			/* info part */
			unsigned short num_bytes_info = 0, num_samples = 0, num_bytes_sample = 0;
			mb_get_binary_short(true, &buffer[0], &num_bytes_info);
			mb_get_binary_short(true, &buffer[6], &num_samples);
			mb_get_binary_short(true, &buffer[8], &num_bytes_sample);
			if (num_bytes_info < 12 || num_bytes_sample < sample_bytes_used ||
			    (size_t)num_bytes_info + (size_t)num_samples * num_bytes_sample + 4 > body_size)
				continue;
			const int sensor = buffer[2] == 0 ? MB_DATA_NAV1 : MB_DATA_NAV2;
			if (motion_sensor < 0)
				motion_sensor = sensor;
			if (motion_sensor != sensor)
				continue;

			for (int i = 0; i < num_samples; i++) {
				const char *sample = &buffer[num_bytes_info + i * num_bytes_sample];
				if (strncmp(sample, "#KMB", 4) != 0)
					continue;
				unsigned int time_sec = 0, time_nanosec = 0, sample_status = 0;
				mb_get_binary_int(true, (void *)&sample[8], &time_sec);
				mb_get_binary_int(true, (void *)&sample[12], &time_nanosec);
				mb_get_binary_int(true, (void *)&sample[16], &sample_status);
				if ((sample_status & invalid) != 0)
					continue;
				const double time_d = time_sec + 0.000000001 * time_nanosec;
				if (n > 0 && pass == 1 && time_d <= (*nav_time_d)[n - 1])
					continue;
				if (pass == 1 && n < nalloc) {
					double lat, lon;
					float roll, pitch, heading, heave, vel_north, vel_east;
					mb_get_binary_double(true, (void *)&sample[20], &lat);
					mb_get_binary_double(true, (void *)&sample[28], &lon);
					mb_get_binary_float(true, (void *)&sample[40], &roll);
					mb_get_binary_float(true, (void *)&sample[44], &pitch);
					mb_get_binary_float(true, (void *)&sample[48], &heading);
					mb_get_binary_float(true, (void *)&sample[52], &heave);
					mb_get_binary_float(true, (void *)&sample[68], &vel_north);
					mb_get_binary_float(true, (void *)&sample[72], &vel_east);
					(*nav_time_d)[n] = time_d;
					(*nav_lon)[n] = lon;
					(*nav_lat)[n] = lat;
					(*nav_speed)[n] = 3.6 * sqrt((double)vel_north * vel_north + (double)vel_east * vel_east);
					(*nav_heading)[n] = heading;
					(*nav_roll)[n] = roll;
					(*nav_pitch)[n] = pitch;
					(*nav_heave)[n] = heave;
				}
				n++;
			}
		}
		if (pass == 0)
			nalloc = n;
		else
			*nav_num = n < nalloc ? n : nalloc;
	}

	if (buffer != NULL)
		mb_freed(verbose, __FILE__, __LINE__, (void **)&buffer, error);
	if (fp != NULL)
		fclose(fp);
	if (status == MB_SUCCESS && *nav_num < 1) {
		*error = MB_ERROR_NO_DATA_LOADED;
		status = MB_FAILURE;
	}
	if (status == MB_SUCCESS)
		*error = MB_ERROR_NO_ERROR;
	else {
		int error_free = MB_ERROR_NO_ERROR;
		mb_freed(verbose, __FILE__, __LINE__, (void **)nav_time_d, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)nav_lon, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)nav_lat, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)nav_speed, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)nav_heading, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)nav_roll, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)nav_pitch, &error_free);
		mb_freed(verbose, __FILE__, __LINE__, (void **)nav_heave, &error_free);
		*nav_num = 0;
	}

	return (status);
}
/*--------------------------------------------------------------------*/
/*	function mb_kmall_installation reads the installation parameters (the first '#IIP'
 *	record) of a Kongsberg kmall file. It returns the motion sensors that give the
 *	navigation and the attitude, MB_DATA_NAV1 or MB_DATA_NAV2, and the platform model
 *	with the angular offsets of the latter, to be freed with mb_platform_deall(). The
 *	navigation files written with Kongsberg AUV data have no such record: the motion
 *	sensors are then -1 and the platform model is NULL.
 */
static void mb_kmall_installation(int verbose, const char *nav_file, int *nav_sensor, int *attitude_sensor,
                                  void **platform_ptr) {
	*nav_sensor = -1;
	*attitude_sensor = -1;
	*platform_ptr = NULL;

	FILE *fp = fopen(nav_file, "rb");
	if (fp == NULL)
		return;
	char header[MBSYS_KMBES_HEADER_SIZE];
	while (fread(header, 1, sizeof(header), fp) == sizeof(header)) {
		unsigned int num_bytes = 0;
		mb_get_binary_int(true, &header[0], &num_bytes);
		if (num_bytes < MBSYS_KMBES_IIP_VAR_OFFSET || num_bytes > 10000000)
			break;
		if (strncmp(&header[4], "#IIP", 4) != 0) {
			if (fseek(fp, (long)(num_bytes - sizeof(header)), SEEK_CUR) != 0)
				break;
			continue;
		}

		struct mbsys_kmbes_struct *store = NULL;
		int error = MB_ERROR_NO_ERROR;
		if (mbsys_kmbes_alloc(verbose, NULL, (void **)&store, &error) == MB_SUCCESS) {
			/* three short values come before the text and the repeated length after it */
			size_t size = num_bytes - MBSYS_KMBES_IIP_VAR_OFFSET;
			if (size >= sizeof(store->iip.install_txt))
				size = sizeof(store->iip.install_txt) - 1;
			if (fseek(fp, 6, SEEK_CUR) == 0 && fread(store->iip.install_txt, 1, size, fp) == size) {
				*nav_sensor = mbsys_kmbes_active_navigation_system(store);
				*attitude_sensor = mbsys_kmbes_active_attitude_system(store);
				int kind = MB_DATA_INSTALLATION;
				if (*attitude_sensor >= 0)
					mbsys_kmbes_extract_platform(verbose, NULL, store, &kind, platform_ptr, &error);
			}
			mbsys_kmbes_deall(verbose, NULL, (void **)&store, &error);
		}
		break;
	}
	fclose(fp);
}
/*--------------------------------------------------------------------*/
/*	function mb_loadkmallnav reads the navigation and attitude samples of
 *	the '#SKM' (KMbinary) records of a Kongsberg kmall file, for example the
 *	navigation files written with Kongsberg AUV data (NavLab or real-time solution).
 *	Records ending with a length of 0 instead of the repeated datagram
 *	length are accepted. Samples flagged with invalid position (status bit 0)
 *	are skipped, and so are samples not later than the previous one. The
 *	arrays are allocated here and must be freed by the caller with mb_freed().
 *	Speed is in km/hr from the north and east velocities; heading, roll and
 *	pitch are in degrees; heave is in m and passed on unchanged, as the kmall
 *	reader (format 261) does.
 *	If the file has installation parameters (#IIP), as the files with survey data do,
 *	the navigation and the attitude are those of the motion sensors that the sonar uses,
 *	and the angular offsets of the motion sensor are applied, as mbpreprocess does.
 *	Without them, or if they name no active motion sensor, all values are those of the
 *	first motion sensor in the file.
 *	The positions are those of the reference point of the vessel.
 */
int mb_loadkmallnav(int verbose, char *nav_file, int *nav_num, double **nav_time_d, double **nav_lon, double **nav_lat,
                    double **nav_speed, double **nav_heading, double **nav_roll, double **nav_pitch, double **nav_heave,
                    int *error) {
	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> called\n", __func__);
		fprintf(stderr, "dbg2  Input arguments:\n");
		fprintf(stderr, "dbg2       verbose:                %d\n", verbose);
		fprintf(stderr, "dbg2       nav_file:               %s\n", nav_file);
	}

	int nav_sensor, attitude_sensor;
	void *platform = NULL;
	mb_kmall_installation(verbose, nav_file, &nav_sensor, &attitude_sensor, &platform);

	const unsigned int invalid_position = 0x01;
	const int status = mb_kmall_samples(verbose, nav_file, nav_sensor, invalid_position, nav_num, nav_time_d, nav_lon,
	                                    nav_lat, nav_speed, nav_heading, nav_roll, nav_pitch, nav_heave, error);

	/* get the attitude from its own motion sensor if that is not the one of the navigation */
	int error_attitude = MB_ERROR_NO_ERROR;
	if (status == MB_SUCCESS && attitude_sensor != nav_sensor) {
		const unsigned int invalid_attitude = 0x02 | 0x04 | 0x08; /* roll and pitch, heading, heave */
		int num = 0;
		double *time_d = NULL, *lon = NULL, *lat = NULL, *speed = NULL;
		double *heading = NULL, *roll = NULL, *pitch = NULL, *heave = NULL;
		if (mb_kmall_samples(verbose, nav_file, attitude_sensor, invalid_attitude, &num, &time_d, &lon, &lat, &speed,
		                     &heading, &roll, &pitch, &heave, &error_attitude) == MB_SUCCESS) {
			int j = 0;
			for (int i = 0; i < *nav_num; i++) {
				const double t = (*nav_time_d)[i];
				mb_linear_interp_heading(verbose, time_d - 1, heading - 1, num, t, &(*nav_heading)[i], &j, &error_attitude);
				mb_linear_interp(verbose, time_d - 1, roll - 1, num, t, &(*nav_roll)[i], &j, &error_attitude);
				mb_linear_interp(verbose, time_d - 1, pitch - 1, num, t, &(*nav_pitch)[i], &j, &error_attitude);
				mb_linear_interp(verbose, time_d - 1, heave - 1, num, t, &(*nav_heave)[i], &j, &error_attitude);
			}
			mb_freed(verbose, __FILE__, __LINE__, (void **)&time_d, &error_attitude);
			mb_freed(verbose, __FILE__, __LINE__, (void **)&lon, &error_attitude);
			mb_freed(verbose, __FILE__, __LINE__, (void **)&lat, &error_attitude);
			mb_freed(verbose, __FILE__, __LINE__, (void **)&speed, &error_attitude);
			mb_freed(verbose, __FILE__, __LINE__, (void **)&heading, &error_attitude);
			mb_freed(verbose, __FILE__, __LINE__, (void **)&roll, &error_attitude);
			mb_freed(verbose, __FILE__, __LINE__, (void **)&pitch, &error_attitude);
			mb_freed(verbose, __FILE__, __LINE__, (void **)&heave, &error_attitude);
		}
	}

	/* apply the angular offsets of the motion sensor */
	if (platform != NULL) {
		for (int i = 0; i < *nav_num; i++)
			mb_platform_orientation(verbose, platform, (*nav_heading)[i], (*nav_roll)[i], (*nav_pitch)[i], &(*nav_heading)[i],
			                        &(*nav_roll)[i], &(*nav_pitch)[i], &error_attitude);
		mb_platform_deall(verbose, &platform, &error_attitude);
	}

	if (verbose >= 2) {
		fprintf(stderr, "\ndbg2  MBIO function <%s> completed\n", __func__);
		fprintf(stderr, "dbg2  Return values:\n");
		fprintf(stderr, "dbg2       nav_num:      %d\n", *nav_num);
		fprintf(stderr, "dbg2       error:        %d\n", *error);
		fprintf(stderr, "dbg2  Return status:\n");
		fprintf(stderr, "dbg2       status:       %d\n", status);
	}

	return (status);
}
/*--------------------------------------------------------------------*/
