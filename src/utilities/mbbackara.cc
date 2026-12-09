/*--------------------------------------------------------------------
 *    The MB-system:	mbbackara.cc	12/9/2026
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
 *    MB-System was created by Caress and Chayes in 1992 at the
 *      Lamont-Doherty Earth Observatory
 *      Columbia University
 *      Palisades, NY 10964
 *
 *    See README.md file for copying and redistribution conditions.
 *--------------------------------------------------------------------*/
/*
 * MBBACKARA computes the Angular Range Analysis (ARA) parameters of
 * Fonseca and Mayer (2007) for each seafloor patch of an angular response
 * file written by mbbackangle --response. A patch is one window of the file
 * (a stack of consecutive pings) on one side of the swath. Per patch, with
 * angles from the vertical: in the near range (0-25 degrees by default) the
 * mean, slope, intercept at 10 degrees and mean angle; in the far range
 * (25-55) the mean, slope, intercept at 40 degrees and mean angle; in the
 * outer range (55-85) the mean; the slope and intercept of the line through
 * (near angle, near mean) and (far angle, far mean); and the orthogonal
 * distance of that (intercept, slope) pair from the trend line of all
 * patches.
 */

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <getopt.h>
#include <string>
#include <vector>

#include "mb_define.h"
#include "mb_status.h"

constexpr char program_name[] = "mbbackara";
constexpr char help_message[] =
    "mbbackara computes the Angular Range Analysis (ARA) parameters of each\n"
    "seafloor patch (one window and side) of angular response files written by\n"
    "mbbackangle --response: mean, slope, intercept and mean angle in the near\n"
    "and far ranges, the outer mean, and the orthogonal distance from the trend\n"
    "line of all patches in the intercept-slope plane.";
constexpr char usage_message[] =
    "mbbackara\n"
    "\t--average=db|linear {-Mdb|linear}\n"
    "\t--data-kind=kind {-Akind}\n"
    "\t--help {-H}\n"
    "\t--input=file {-Ifile}\n"
    "\t--intercepts=near/far {-Cnear/far}\n"
    "\t--min-count=count {-Ncount}\n"
    "\t--output=file {-Ofile}\n"
    "\t--points=prefix {-Pprefix}\n"
    "\t--ranges=near/far/outer/max {-Rnear/far/outer/max}\n"
    "\t--trend=all|robust {-Tall|robust}\n"
    "\t--verbose {-V}\n";

/* most input files (--input may be repeated) */
constexpr int MBBA_INPUT_MAX = 1000;

/* the robust trend line leaves out patches beyond this many standard deviations */
constexpr double MBBA_TREND_CLIP = 2.5;
constexpr int MBBA_TREND_ITERATIONS = 20;

/* the parameters of a patch, in output order */
enum {
	ARA_NEAR_MEAN,
	ARA_NEAR_SLOPE,
	ARA_NEAR_INTERCEPT,
	ARA_NEAR_ANGLE,
	ARA_FAR_MEAN,
	ARA_FAR_SLOPE,
	ARA_FAR_INTERCEPT,
	ARA_FAR_ANGLE,
	ARA_OUTER_MEAN,
	ARA_TOTAL_SLOPE,
	ARA_TOTAL_INTERCEPT,
	ARA_ORTHOGONAL_DISTANCE,
	ARA_NPARAMETERS
};
static const char *ara_names[ARA_NPARAMETERS] = {
    "near_mean", "near_slope", "near_intercept", "near_angle",      "far_mean",        "far_slope",
    "far_intercept", "far_angle", "outer_mean",   "total_slope", "total_intercept", "orthogonal_distance"};

/* one angle bin of a window */
struct mbba_bin {
	double angle; /* degrees, negative to port */
	int count;
	double linear; /* mean of the linear intensities (dB) */
	double mean;   /* mean in dB */
};

/* one window of an angular response file */
struct mbba_window {
	std::string label;
	std::string data;
	std::string file;
	double time_d = NAN;
	double lon = NAN;
	double lat = NAN;
	double depth = NAN;
	double slope = NAN;
	std::string level_state;
	bool side_set[2] = {false, false};
	double side_lon[2] = {NAN, NAN};
	double side_lat[2] = {NAN, NAN};
	double side_depth[2] = {NAN, NAN};
	double side_xtrack[2] = {NAN, NAN};
	std::vector<struct mbba_bin> bins;
};

/* one patch: a window on one side */
struct mbba_patch {
	const struct mbba_window *window;
	int side; /* 0 port, 1 starboard */
	double lon;
	double lat;
	double depth;
	double xtrack;
	double value[ARA_NPARAMETERS];
};

/*--------------------------------------------------------------------*/
/* read the windows of one angular response file */
static bool mbba_read(const char *path, std::vector<struct mbba_window> &windows, int *nfiles_old) {
	FILE *fp = fopen(path, "r");
	if (fp == nullptr)
		return (false);
	char line[MB_PATH_MAXLINE];
	bool in_window = false;
	bool format_seen = false;
	struct mbba_window window;
	while (fgets(line, sizeof(line), fp) != nullptr) {
		if (strncmp(line, "## Angular response file format:", 32) == 0) {
			format_seen = true;
			double version = 0.0;
			if (sscanf(line + 32, "%lf", &version) == 1 && version < 1.05)
				(*nfiles_old)++;
			continue;
		}
		if (strncmp(line, "##", 2) == 0)
			continue;
		if (strncmp(line, "# window:", 9) == 0) {
			window = mbba_window();
			char label[64] = "";
			sscanf(line + 9, "%63s", label);
			window.label = label;
			in_window = true;
			continue;
		}
		if (!in_window)
			continue;
		if (line[0] == '#' && (line[1] == '\n' || line[1] == '\r' || line[1] == '\0')) {
			if (window.label != "total")
				windows.push_back(window);
			in_window = false;
			continue;
		}
		char value[MB_PATH_MAXLINE];
		if (strncmp(line, "# data:", 7) == 0) {
			if (sscanf(line + 7, " %1023[^\n]", value) == 1)
				window.data = value;
		}
		else if (strncmp(line, "# file:", 7) == 0) {
			if (sscanf(line + 7, "%1023s", value) == 1)
				window.file = value;
		}
		else if (strncmp(line, "# time:", 7) == 0) {
			char date[32], clock[32];
			sscanf(line + 7, "%31s %31s %lf", date, clock, &window.time_d);
		}
		else if (strncmp(line, "# position:", 11) == 0) {
			sscanf(line + 11, "%lf %lf", &window.lon, &window.lat);
		}
		else if (strncmp(line, "# depth:", 8) == 0) {
			sscanf(line + 8, "%lf", &window.depth);
		}
		else if (strncmp(line, "# slope:", 8) == 0) {
			sscanf(line + 8, "%lf", &window.slope);
		}
		else if (strncmp(line, "# level_state:", 14) == 0) {
			if (sscanf(line + 14, " %1023[^\n]", value) == 1)
				window.level_state = value;
		}
		else if (strncmp(line, "# side:", 7) == 0) {
			char side[16];
			double lon, lat, depth, xtrack;
			if (sscanf(line + 7, "%15s %lf %lf %lf %lf", side, &lon, &lat, &depth, &xtrack) == 5) {
				const int k = strcmp(side, "port") == 0 ? 0 : 1;
				window.side_set[k] = true;
				window.side_lon[k] = lon;
				window.side_lat[k] = lat;
				window.side_depth[k] = depth;
				window.side_xtrack[k] = xtrack;
			}
		}
		else if (line[0] != '#') {
			struct mbba_bin bin;
			double sd;
			if (sscanf(line, "%lf %d %lf %lf %lf", &bin.angle, &bin.count, &bin.linear, &bin.mean, &sd) == 5)
				window.bins.push_back(bin);
		}
	}
	fclose(fp);
	return (format_seen);
}

/*--------------------------------------------------------------------*/
/* count-weighted mean, least-squares slope and mean angle of the bins of one side
   in the range [angle_min, angle_max) of the angle from the vertical */
static bool mbba_range(const struct mbba_window &window, int side, bool linear, double angle_min, double angle_max,
                       int min_count, double *mean, double *slope, double *offset, double *mean_angle) {
	double sw = 0.0, sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0, slin = 0.0;
	int nbins = 0;
	for (const struct mbba_bin &bin : window.bins) {
		if (bin.count <= 0 || bin.angle == 0.0 || (bin.angle < 0.0) != (side == 0))
			continue;
		const double x = fabs(bin.angle);
		const double y = linear ? bin.linear : bin.mean;
		if (x < angle_min || x >= angle_max || !std::isfinite(y))
			continue;
		const double w = bin.count;
		sw += w;
		sx += w * x;
		sy += w * y;
		sxx += w * x * x;
		sxy += w * x * y;
		slin += w * pow(10.0, 0.1 * bin.linear);
		nbins++;
	}
	if (sw < min_count || nbins < 1)
		return (false);
	*mean = linear ? 10.0 * log10(slin / sw) : sy / sw;
	*mean_angle = sx / sw;
	const double d = sw * sxx - sx * sx;
	if (nbins >= 3 && d > 0.0) {
		*slope = (sw * sxy - sx * sy) / d;
		*offset = (sy - *slope * sx) / sw;
	}
	else {
		*slope = NAN;
		*offset = NAN;
	}
	return (true);
}

/*--------------------------------------------------------------------*/
/* least-squares line y = a x + b over the patches in use */
static bool mbba_fit(const std::vector<struct mbba_patch> &patches, const std::vector<bool> &use, double *a, double *b) {
	double n = 0.0, sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
	for (size_t i = 0; i < patches.size(); i++)
		if (use[i]) {
			const double x = patches[i].value[ARA_TOTAL_INTERCEPT];
			const double y = patches[i].value[ARA_TOTAL_SLOPE];
			n += 1.0;
			sx += x;
			sy += y;
			sxx += x * x;
			sxy += x * y;
		}
	const double d = n * sxx - sx * sx;
	if (n < 3.0 || d <= 0.0)
		return (false);
	*a = (n * sxy - sx * sy) / d;
	*b = (sy - *a * sx) / n;
	return (true);
}

/*--------------------------------------------------------------------*/

int main(int argc, char **argv) {
	int verbose = 0;
	int data_kind = 1;
	bool linear = false;
	double range[4] = {0.0, 25.0, 55.0, 85.0};
	double intercept_angle[2] = {10.0, 40.0};
	int min_count = 50;
	bool robust = false;
	mb_path output_file = "";
	mb_path points_prefix = "";
	std::vector<std::string> input_files;

	static struct option options[] = {{"average", required_argument, nullptr, 0},
	                                  {"data-kind", required_argument, nullptr, 0},
	                                  {"help", no_argument, nullptr, 0},
	                                  {"input", required_argument, nullptr, 0},
	                                  {"intercepts", required_argument, nullptr, 0},
	                                  {"min-count", required_argument, nullptr, 0},
	                                  {"output", required_argument, nullptr, 0},
	                                  {"points", required_argument, nullptr, 0},
	                                  {"ranges", required_argument, nullptr, 0},
	                                  {"trend", required_argument, nullptr, 0},
	                                  {"verbose", no_argument, nullptr, 0},
	                                  {nullptr, 0, nullptr, 0}};
	bool help = false;
	bool errflg = false;
	int c;
	int option_index;
	while ((c = getopt_long(argc, argv, "A:a:C:c:HhI:i:M:m:N:n:O:o:P:p:R:r:T:t:Vv", options, &option_index)) != -1) {
		const char *name = c == 0 ? options[option_index].name : nullptr;
		if ((name != nullptr && strcmp(name, "average") == 0) || c == 'M' || c == 'm') {
			if (strcmp(optarg, "linear") == 0)
				linear = true;
			else if (strcmp(optarg, "db") == 0)
				linear = false;
			else
				errflg = true;
		}
		else if ((name != nullptr && strcmp(name, "data-kind") == 0) || c == 'A' || c == 'a') {
			if (sscanf(optarg, "%d", &data_kind) != 1 || (data_kind != 1 && data_kind != 2))
				errflg = true;
		}
		else if ((name != nullptr && strcmp(name, "help") == 0) || c == 'H' || c == 'h')
			help = true;
		else if ((name != nullptr && strcmp(name, "input") == 0) || c == 'I' || c == 'i') {
			if (input_files.size() < MBBA_INPUT_MAX)
				input_files.push_back(std::string(optarg).substr(0, MB_PATH_MAXLINE - 1));
			else
				errflg = true;
		}
		else if ((name != nullptr && strcmp(name, "intercepts") == 0) || c == 'C' || c == 'c') {
			if (sscanf(optarg, "%lf/%lf", &intercept_angle[0], &intercept_angle[1]) != 2)
				errflg = true;
		}
		else if ((name != nullptr && strcmp(name, "min-count") == 0) || c == 'N' || c == 'n')
			sscanf(optarg, "%d", &min_count);
		else if ((name != nullptr && strcmp(name, "output") == 0) || c == 'O' || c == 'o')
			snprintf(output_file, sizeof(output_file), "%s", optarg);
		else if ((name != nullptr && strcmp(name, "points") == 0) || c == 'P' || c == 'p')
			snprintf(points_prefix, sizeof(points_prefix), "%s", optarg);
		else if ((name != nullptr && strcmp(name, "ranges") == 0) || c == 'R' || c == 'r') {
			if (sscanf(optarg, "%lf/%lf/%lf/%lf", &range[0], &range[1], &range[2], &range[3]) != 4)
				errflg = true;
		}
		else if ((name != nullptr && strcmp(name, "trend") == 0) || c == 'T' || c == 't') {
			if (strcmp(optarg, "robust") == 0)
				robust = true;
			else if (strcmp(optarg, "all") == 0)
				robust = false;
			else
				errflg = true;
		}
		else if ((name != nullptr && strcmp(name, "verbose") == 0) || c == 'V' || c == 'v')
			verbose++;
		else
			errflg = true;
	}
	if (!(range[0] >= 0.0 && range[0] < range[1] && range[1] < range[2] && range[2] < range[3] && range[3] <= 90.0))
		errflg = true;
	if (min_count < 1)
		errflg = true;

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
		exit(MB_ERROR_NO_ERROR);
	}
	if (input_files.empty()) {
		fprintf(stderr, "\nNo angular response file given (--input)\n");
		fprintf(stderr, "\nusage: %s\n", usage_message);
		fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
		exit(MB_ERROR_BAD_USAGE);
	}
	if (strlen(output_file) == 0)
		snprintf(output_file, sizeof(output_file), "%s.ara", input_files[0].c_str());

	/* read the windows */
	std::vector<struct mbba_window> windows;
	int nfiles_old = 0;
	for (const std::string &input : input_files)
		if (!mbba_read(input.c_str(), windows, &nfiles_old)) {
			fprintf(stderr, "\nUnable to read angular response file %s\n", input.c_str());
			fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
			exit(MB_ERROR_OPEN_FAIL);
		}
	if (nfiles_old > 0)
		fprintf(stderr,
		        "Warning: %d input file(s) lack the side positions (format 1.0): patch positions are placed\n"
		        "at the window position, offset across track by the depth times tan(30 deg)\n",
		        nfiles_old);

	/* the patches */
	const char *data_name = data_kind == 1 ? "beam amplitude" : "sidescan";
	std::vector<struct mbba_patch> patches;
	int nwindows = 0;
	int nskipped = 0;
	int nstate_unreduced = 0;
	for (const struct mbba_window &window : windows) {
		if (window.data != data_name)
			continue;
		nwindows++;
		if (window.level_state.find("0x") == 0) {
			const int state = (int)strtol(window.level_state.c_str(), nullptr, 16);
			/* values not reduced to backscattering strength (MB_RADIO_AREA unset) */
			if ((state & 0x02) == 0)
				nstate_unreduced++;
		}
		for (int side = 0; side < 2; side++) {
			struct mbba_patch patch;
			patch.window = &window;
			patch.side = side;
			double offset[2];
			const bool near_ok = mbba_range(window, side, linear, range[0], range[1], min_count, &patch.value[ARA_NEAR_MEAN],
			                                &patch.value[ARA_NEAR_SLOPE], &offset[0], &patch.value[ARA_NEAR_ANGLE]);
			const bool far_ok = mbba_range(window, side, linear, range[1], range[2], min_count, &patch.value[ARA_FAR_MEAN],
			                               &patch.value[ARA_FAR_SLOPE], &offset[1], &patch.value[ARA_FAR_ANGLE]);
			if (!near_ok || !far_ok || !(patch.value[ARA_FAR_ANGLE] > patch.value[ARA_NEAR_ANGLE])) {
				nskipped++;
				continue;
			}
			patch.value[ARA_NEAR_INTERCEPT] = offset[0] + patch.value[ARA_NEAR_SLOPE] * intercept_angle[0];
			patch.value[ARA_FAR_INTERCEPT] = offset[1] + patch.value[ARA_FAR_SLOPE] * intercept_angle[1];
			double outer_slope, outer_offset, outer_angle;
			if (!mbba_range(window, side, linear, range[2], range[3], min_count, &patch.value[ARA_OUTER_MEAN], &outer_slope,
			                &outer_offset, &outer_angle))
				patch.value[ARA_OUTER_MEAN] = NAN;
			patch.value[ARA_TOTAL_SLOPE] = (patch.value[ARA_FAR_MEAN] - patch.value[ARA_NEAR_MEAN]) /
			                               (patch.value[ARA_FAR_ANGLE] - patch.value[ARA_NEAR_ANGLE]);
			patch.value[ARA_TOTAL_INTERCEPT] =
			    patch.value[ARA_NEAR_MEAN] - patch.value[ARA_TOTAL_SLOPE] * patch.value[ARA_NEAR_ANGLE];
			patch.value[ARA_ORTHOGONAL_DISTANCE] = NAN;

			/* position: the mean position of the side's values, else across track of the window */
			if (window.side_set[side]) {
				patch.lon = window.side_lon[side];
				patch.lat = window.side_lat[side];
				patch.depth = window.side_depth[side];
				patch.xtrack = window.side_xtrack[side];
			}
			else {
				patch.lon = window.lon;
				patch.lat = window.lat;
				patch.depth = window.depth;
				patch.xtrack = std::isfinite(window.depth) ? (side == 0 ? -1.0 : 1.0) * window.depth * tan(DTR * 30.0) : 0.0;
			}
			patches.push_back(patch);
		}
	}
	if (patches.empty()) {
		fprintf(stderr, "\nNo %s patches with enough values in the near and far ranges (%d windows read)\n", data_name,
		        nwindows);
		fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
		exit(MB_ERROR_NOT_ENOUGH_DATA);
	}
	if (nstate_unreduced > 0)
		fprintf(stderr,
		        "Warning: %d of %d windows hold values not reduced to backscattering strength (level state\n"
		        "without MB_RADIO_AREA); ARA parameters are meant for BL3 values (BSLEVELMODE 1, BSLEVELLAMBERT 1)\n",
		        nstate_unreduced, nwindows);

	/* the trend line of total slope against total intercept, and the orthogonal distances */
	std::vector<bool> use(patches.size(), true);
	double trend_a = NAN, trend_b = NAN;
	int ntrend = (int)patches.size();
	bool trend_ok = mbba_fit(patches, use, &trend_a, &trend_b);
	for (int iteration = 0; robust && trend_ok && iteration < MBBA_TREND_ITERATIONS; iteration++) {
		double s2 = 0.0;
		int n = 0;
		for (size_t i = 0; i < patches.size(); i++)
			if (use[i]) {
				const double r = patches[i].value[ARA_TOTAL_SLOPE] - (trend_a * patches[i].value[ARA_TOTAL_INTERCEPT] + trend_b);
				s2 += r * r;
				n++;
			}
		const double sd = sqrt(s2 / n);
		bool changed = false;
		ntrend = 0;
		for (size_t i = 0; i < patches.size(); i++) {
			const double r = patches[i].value[ARA_TOTAL_SLOPE] - (trend_a * patches[i].value[ARA_TOTAL_INTERCEPT] + trend_b);
			const bool keep = fabs(r) <= MBBA_TREND_CLIP * sd;
			if (keep != use[i])
				changed = true;
			use[i] = keep;
			if (keep)
				ntrend++;
		}
		if (!changed)
			break;
		trend_ok = mbba_fit(patches, use, &trend_a, &trend_b);
	}
	if (trend_ok)
		for (struct mbba_patch &patch : patches)
			patch.value[ARA_ORTHOGONAL_DISTANCE] =
			    (patch.value[ARA_TOTAL_SLOPE] - (trend_a * patch.value[ARA_TOTAL_INTERCEPT] + trend_b)) /
			    sqrt(1.0 + trend_a * trend_a);
	else
		fprintf(stderr, "Warning: too few patches for the trend line; orthogonal distances are not computed\n");

	/* the patch table */
	FILE *ofp = fopen(output_file, "w");
	if (ofp == nullptr) {
		fprintf(stderr, "\nUnable to open output file %s\n", output_file);
		fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
		exit(MB_ERROR_OPEN_FAIL);
	}
	fprintf(ofp, "## Angular Range Analysis parameters generated by program %s\n", program_name);
	fprintf(ofp, "## MB-system Version %s\n", MB_VERSION);
	fprintf(ofp, "## ARA file format: 1.0\n");
	for (const std::string &input : input_files)
		fprintf(ofp, "## Input:                %s\n", input.c_str());
	fprintf(ofp, "## Data:                 %s\n", data_name);
	fprintf(ofp, "## Ranges (deg from the vertical): near %g-%g, far %g-%g, outer %g-%g\n", range[0], range[1], range[1],
	        range[2], range[2], range[3]);
	fprintf(ofp, "## Intercept angles:     near %g, far %g deg\n", intercept_angle[0], intercept_angle[1]);
	fprintf(ofp, "## Averaging:            %s\n",
	        linear ? "linear (10 log10 of the mean of 10^(value/10))" : "dB (mean of the values in dB)");
	fprintf(ofp, "## Minimum count:        %d values per range\n", min_count);
	if (trend_ok)
		fprintf(ofp, "## Trend line:           total_slope = %.6f * total_intercept + %.6f (%s, %d of %d patches)\n",
		        trend_a, trend_b, robust ? "robust" : "all patches", ntrend, (int)patches.size());
	fprintf(ofp, "## Patches:              %d (%d windows, %d sides left out for too few values)\n", (int)patches.size(),
	        nwindows, nskipped);
	fprintf(ofp, "## Angles are from the vertical (degrees); means and intercepts in dB; slopes in dB/degree.\n");
	fprintf(ofp, "## total_slope and total_intercept (at 0 deg) describe the line through (near_angle, near_mean)\n");
	fprintf(ofp, "## and (far_angle, far_mean); orthogonal_distance is the signed distance of (total_intercept,\n");
	fprintf(ofp, "## total_slope) from the trend line, positive above it.\n");
	fprintf(ofp, "# lon lat side time_d depth acrosstrack seafloor_slope level_state file window");
	for (int k = 0; k < ARA_NPARAMETERS; k++)
		fprintf(ofp, " %s", ara_names[k]);
	fprintf(ofp, "\n");
	for (const struct mbba_patch &patch : patches) {
		const struct mbba_window &window = *patch.window;
		std::string state = window.level_state.empty() ? "unknown" : window.level_state;
		for (char &ch : state)
			if (ch == ' ')
				ch = '_';
		fprintf(ofp, "%.8f %.8f %s %.6f %.2f %.2f %.3f %s %s %s", patch.lon, patch.lat, patch.side == 0 ? "port" : "starboard",
		        window.time_d, patch.depth, patch.xtrack, window.slope, state.c_str(),
		        window.file.empty() ? "unknown" : window.file.c_str(), window.label.c_str());
		for (int k = 0; k < ARA_NPARAMETERS; k++)
			fprintf(ofp, " %.4f", patch.value[k]);
		fprintf(ofp, "\n");
	}
	fclose(ofp);

	/* one lon lat value file per parameter */
	if (strlen(points_prefix) > 0)
		for (int k = 0; k < ARA_NPARAMETERS; k++) {
			mb_path points_file;
			snprintf(points_file, sizeof(points_file), "%s_%s.xyz", points_prefix, ara_names[k]);
			FILE *pfp = fopen(points_file, "w");
			if (pfp == nullptr) {
				fprintf(stderr, "\nUnable to open output file %s\n", points_file);
				fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
				exit(MB_ERROR_OPEN_FAIL);
			}
			for (const struct mbba_patch &patch : patches)
				if (std::isfinite(patch.value[k]))
					fprintf(pfp, "%.8f %.8f %.4f\n", patch.lon, patch.lat, patch.value[k]);
			fclose(pfp);
		}

	if (verbose > 0) {
		fprintf(stderr, "\n%d %s windows read, %d patches, %d sides left out\n", nwindows, data_name, (int)patches.size(),
		        nskipped);
		if (trend_ok)
			fprintf(stderr, "Trend line: total_slope = %.6f * total_intercept + %.6f (%d patches)\n", trend_a, trend_b,
			        ntrend);
		fprintf(stderr, "ARA parameters written to %s\n", output_file);
	}

	exit(MB_ERROR_NO_ERROR);
}
/*--------------------------------------------------------------------*/
