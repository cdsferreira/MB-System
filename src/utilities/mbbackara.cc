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
 *
 * With --themes it groups the patches into acoustic themes of similar angular
 * response after Fonseca and Calder (2007): k-means clustering of the z-scores
 * of the parameters. It writes the mean angular response of each theme, in the
 * layout of the angular response file, and optionally a grid of the theme of
 * the nearest patch (Thiessen polygons).
 */

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <getopt.h>
#include <map>
#include <string>
#include <vector>

#include "mb_aux.h"
#include "mb_define.h"
#include "mb_status.h"

constexpr char program_name[] = "mbbackara";
constexpr char help_message[] =
    "mbbackara computes the Angular Range Analysis (ARA) parameters of each\n"
    "seafloor patch (one window and side) of angular response files written by\n"
    "mbbackangle --response: mean, slope, intercept and mean angle in the near\n"
    "and far ranges, the outer mean, and the orthogonal distance from the trend\n"
    "line of all patches in the intercept-slope plane. With --themes it groups\n"
    "the patches into acoustic themes by k-means clustering of the parameters and\n"
    "writes the mean angular response of each theme and a theme grid.";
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
    "\t--theme-cell=metres {-Dmetres}\n"
    "\t--theme-distance=metres {-Lmetres}\n"
    "\t--theme-grid=file {-Gfile}\n"
    "\t--theme-response=file {-Efile}\n"
    "\t--themes=k {-Kk}\n"
    "\t--trend=all|robust {-Tall|robust}\n"
    "\t--verbose {-V}\n";

/* most input files (--input may be repeated) */
constexpr int MBBA_INPUT_MAX = 1000;

/* the robust trend line leaves out patches beyond this many standard deviations */
constexpr double MBBA_TREND_CLIP = 2.5;
constexpr int MBBA_TREND_ITERATIONS = 20;

/* k-means: starts with k-means++ seeding, iterations per start, largest k of the scan */
constexpr int MBBA_KMEANS_STARTS = 20;
constexpr int MBBA_KMEANS_ITERATIONS = 300;
constexpr int MBBA_KSCAN_MAX = 12;
constexpr int MBBA_THEMES_MAX = 50;

/* most patches for the nearest-patch statistics (pairwise distances) */
constexpr size_t MBBA_NEAREST_MAX = 50000;

/* most cells of the theme grid */
constexpr double MBBA_GRID_CELLS_MAX = 1.0e8;

/* metres per degree of latitude */
constexpr double MBBA_M_PER_DEG = 111320.0;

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
	double sd;     /* standard deviation in dB */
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
	int side;  /* 0 port, 1 starboard */
	int theme; /* 1 to k with --themes, else 0 */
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
			if (sscanf(line, "%lf %d %lf %lf %lf", &bin.angle, &bin.count, &bin.linear, &bin.mean, &bin.sd) == 5)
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
/* deterministic random numbers in [0, 1) (64-bit linear congruential generator), so
   that the themes are the same on every run and platform */
static double mbba_random(unsigned long long *state) {
	*state = *state * 6364136223846793005ULL + 1442695040888963407ULL;
	return ((double)(*state >> 11) / 9007199254740992.0);
}

/* k-means of n points of dimension d (row-major z), best of several starts with
   k-means++ seeding; returns the sum of squared distances to the centres */
static double mbba_kmeans(const std::vector<double> &z, int n, int d, int k, std::vector<int> &label,
                          std::vector<double> &centre) {
	unsigned long long state = 1;
	double best = -1.0;
	std::vector<int> lab(n, 0);
	std::vector<double> cen((size_t)k * d), dist(n);
	for (int start = 0; start < MBBA_KMEANS_STARTS; start++) {
		/* k-means++ seeding */
		int first = (int)(mbba_random(&state) * n);
		for (int j = 0; j < d; j++)
			cen[j] = z[(size_t)first * d + j];
		for (int c = 1; c < k; c++) {
			double sum = 0.0;
			for (int i = 0; i < n; i++) {
				double dmin = -1.0;
				for (int cc = 0; cc < c; cc++) {
					double dd = 0.0;
					for (int j = 0; j < d; j++) {
						const double v = z[(size_t)i * d + j] - cen[(size_t)cc * d + j];
						dd += v * v;
					}
					if (dmin < 0.0 || dd < dmin)
						dmin = dd;
				}
				dist[i] = dmin;
				sum += dmin;
			}
			double target = mbba_random(&state) * sum;
			int pick = n - 1;
			for (int i = 0; i < n; i++) {
				target -= dist[i];
				if (target < 0.0) {
					pick = i;
					break;
				}
			}
			for (int j = 0; j < d; j++)
				cen[(size_t)c * d + j] = z[(size_t)pick * d + j];
		}

		/* Lloyd iterations */
		double inertia = 0.0;
		for (int iteration = 0; iteration < MBBA_KMEANS_ITERATIONS; iteration++) {
			bool changed = iteration == 0;
			inertia = 0.0;
			for (int i = 0; i < n; i++) {
				int cmin = 0;
				double dmin = -1.0;
				for (int c = 0; c < k; c++) {
					double dd = 0.0;
					for (int j = 0; j < d; j++) {
						const double v = z[(size_t)i * d + j] - cen[(size_t)c * d + j];
						dd += v * v;
					}
					if (dmin < 0.0 || dd < dmin) {
						dmin = dd;
						cmin = c;
					}
				}
				if (lab[i] != cmin)
					changed = true;
				lab[i] = cmin;
				inertia += dmin;
			}
			if (!changed)
				break;
			std::vector<double> sum((size_t)k * d, 0.0);
			std::vector<int> count(k, 0);
			for (int i = 0; i < n; i++) {
				count[lab[i]]++;
				for (int j = 0; j < d; j++)
					sum[(size_t)lab[i] * d + j] += z[(size_t)i * d + j];
			}
			for (int c = 0; c < k; c++)
				if (count[c] > 0)
					for (int j = 0; j < d; j++)
						cen[(size_t)c * d + j] = sum[(size_t)c * d + j] / count[c];
		}
		if (best < 0.0 || inertia < best) {
			best = inertia;
			label = lab;
			centre = cen;
		}
	}
	return (best);
}

/* local east and north coordinates (m) of a position about a reference latitude */
static void mbba_local(double lon, double lat, double lon0, double coslat0, double *x, double *y) {
	*x = (lon - lon0) * MBBA_M_PER_DEG * coslat0;
	*y = lat * MBBA_M_PER_DEG;
}

/* sums of one angle bin of a theme response */
struct mbba_sums {
	double angle;
	long count;
	double sum_db;
	double sum_db2;
	double sum_lin;
};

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
	int nthemes = 0;
	mb_path theme_grid_file = "";
	mb_path theme_response_file = "";
	double theme_cell = 0.0;
	double theme_distance = 0.0;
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
	                                  {"theme-cell", required_argument, nullptr, 0},
	                                  {"theme-distance", required_argument, nullptr, 0},
	                                  {"theme-grid", required_argument, nullptr, 0},
	                                  {"theme-response", required_argument, nullptr, 0},
	                                  {"themes", required_argument, nullptr, 0},
	                                  {"trend", required_argument, nullptr, 0},
	                                  {"verbose", no_argument, nullptr, 0},
	                                  {nullptr, 0, nullptr, 0}};
	bool help = false;
	bool errflg = false;
	int c;
	int option_index;
	while ((c = getopt_long(argc, argv, "A:a:C:c:D:d:E:e:G:g:HhI:i:K:k:L:l:M:m:N:n:O:o:P:p:R:r:T:t:Vv", options, &option_index)) != -1) {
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
		else if ((name != nullptr && strcmp(name, "theme-cell") == 0) || c == 'D' || c == 'd') {
			if (sscanf(optarg, "%lf", &theme_cell) != 1 || theme_cell <= 0.0)
				errflg = true;
		}
		else if ((name != nullptr && strcmp(name, "theme-distance") == 0) || c == 'L' || c == 'l') {
			if (sscanf(optarg, "%lf", &theme_distance) != 1 || theme_distance <= 0.0)
				errflg = true;
		}
		else if ((name != nullptr && strcmp(name, "theme-grid") == 0) || c == 'G' || c == 'g')
			snprintf(theme_grid_file, sizeof(theme_grid_file), "%s", optarg);
		else if ((name != nullptr && strcmp(name, "theme-response") == 0) || c == 'E' || c == 'e')
			snprintf(theme_response_file, sizeof(theme_response_file), "%s", optarg);
		else if ((name != nullptr && strcmp(name, "themes") == 0) || c == 'K' || c == 'k') {
			if (sscanf(optarg, "%d", &nthemes) != 1 || nthemes < 2 || nthemes > MBBA_THEMES_MAX)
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
	if (nthemes > 0 && strlen(theme_response_file) == 0)
		snprintf(theme_response_file, sizeof(theme_response_file), "%s_themes.bar", output_file);
	if (nthemes == 0 && (strlen(theme_grid_file) > 0 || strlen(theme_response_file) > 0)) {
		fprintf(stderr, "\nOptions --theme-grid and --theme-response need --themes=k\n");
		fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
		exit(MB_ERROR_BAD_USAGE);
	}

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
			patch.theme = 0;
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

	/* acoustic themes: k-means of the z-scores of the parameters (all but the total slope
	   and intercept, which the orthogonal distance summarises); a missing outer mean
	   takes the mean of the others (z-score 0) */
	const int nfeatures = ARA_NPARAMETERS - 2;
	int feature[ARA_NPARAMETERS - 2];
	{
		int j = 0;
		for (int k = 0; k < ARA_NPARAMETERS; k++)
			if (k != ARA_TOTAL_SLOPE && k != ARA_TOTAL_INTERCEPT)
				feature[j++] = k;
	}
	const int npatches = (int)patches.size();
	std::vector<double> centre;
	std::vector<double> kscan_inertia;
	std::vector<int> theme_order;
	double coherence = NAN, coherence_chance = NAN, spacing = NAN;
	if (nthemes > 0) {
		if (npatches <= nthemes) {
			fprintf(stderr, "\nToo few patches (%d) for %d themes\n", npatches, nthemes);
			fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
			exit(MB_ERROR_NOT_ENOUGH_DATA);
		}
		std::vector<double> z((size_t)npatches * nfeatures);
		for (int j = 0; j < nfeatures; j++) {
			double sum = 0.0, sum2 = 0.0;
			int n = 0;
			for (const struct mbba_patch &patch : patches)
				if (std::isfinite(patch.value[feature[j]])) {
					sum += patch.value[feature[j]];
					sum2 += patch.value[feature[j]] * patch.value[feature[j]];
					n++;
				}
			const double mean = n > 0 ? sum / n : 0.0;
			const double sd = n > 0 ? sqrt(MAX(sum2 / n - mean * mean, 0.0)) : 0.0;
			for (int i = 0; i < npatches; i++) {
				const double v = patches[i].value[feature[j]];
				z[(size_t)i * nfeatures + j] = std::isfinite(v) && sd > 0.0 ? (v - mean) / sd : 0.0;
			}
		}

		/* the scan of k, for the choice of k */
		for (int k = 2; k <= MIN(MBBA_KSCAN_MAX, npatches - 1); k++) {
			std::vector<int> label;
			std::vector<double> cen;
			kscan_inertia.push_back(mbba_kmeans(z, npatches, nfeatures, k, label, cen));
		}

		/* the themes, numbered by increasing far mean */
		std::vector<int> label;
		mbba_kmeans(z, npatches, nfeatures, nthemes, label, centre);
		const int jfar = 4; /* feature index of far_mean */
		for (int c = 0; c < nthemes; c++)
			theme_order.push_back(c);
		for (int a = 1; a < nthemes; a++)
			for (int b = a; b > 0 && centre[(size_t)theme_order[b] * nfeatures + jfar] <
			                             centre[(size_t)theme_order[b - 1] * nfeatures + jfar];
			     b--) {
				const int t = theme_order[b];
				theme_order[b] = theme_order[b - 1];
				theme_order[b - 1] = t;
			}
		std::vector<int> number(nthemes);
		for (int c = 0; c < nthemes; c++)
			number[theme_order[c]] = c + 1;
		for (int i = 0; i < npatches; i++)
			patches[i].theme = number[label[i]];

		/* spatial coherence: the share of patches whose nearest other patch has the same
		   theme, against the share expected by chance; and the median patch spacing */
		if ((size_t)npatches <= MBBA_NEAREST_MAX) {
			double lat0 = 0.0;
			for (const struct mbba_patch &patch : patches)
				lat0 += patch.lat;
			lat0 /= npatches;
			const double coslat0 = cos(DTR * lat0);
			std::vector<double> x(npatches), y(npatches), nearest(npatches);
			for (int i = 0; i < npatches; i++)
				mbba_local(patches[i].lon, patches[i].lat, patches[0].lon, coslat0, &x[i], &y[i]);
			int same = 0;
			for (int i = 0; i < npatches; i++) {
				double dmin = -1.0;
				int imin = i;
				for (int j = 0; j < npatches; j++)
					if (j != i) {
						const double dd = (x[i] - x[j]) * (x[i] - x[j]) + (y[i] - y[j]) * (y[i] - y[j]);
						if (dmin < 0.0 || dd < dmin) {
							dmin = dd;
							imin = j;
						}
					}
				nearest[i] = sqrt(dmin);
				if (patches[imin].theme == patches[i].theme)
					same++;
			}
			coherence = (double)same / npatches;
			std::vector<int> size(nthemes + 1, 0);
			for (const struct mbba_patch &patch : patches)
				size[patch.theme]++;
			coherence_chance = 0.0;
			for (int c = 1; c <= nthemes; c++)
				coherence_chance += ((double)size[c] / npatches) * ((double)size[c] / npatches);
			std::vector<double> sorted = nearest;
			std::sort(sorted.begin(), sorted.end());
			spacing = sorted[npatches / 2];
		}
	}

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
	if (nthemes > 0) {
		fprintf(ofp, "## Themes:               %d (k-means of the z-scores of", nthemes);
		for (int j = 0; j < nfeatures; j++)
			fprintf(ofp, " %s", ara_names[feature[j]]);
		fprintf(ofp, "; numbered by increasing far_mean)\n");
		fprintf(ofp, "## k-scan (k, sum of squared distances to the theme centres, share of the total variance):\n");
		const double total = (double)npatches * nfeatures;
		for (size_t i = 0; i < kscan_inertia.size(); i++)
			fprintf(ofp, "##   %2d %12.2f %6.3f\n", (int)i + 2, kscan_inertia[i], kscan_inertia[i] / total);
		for (int c = 0; c < nthemes; c++) {
			int size = 0;
			for (const struct mbba_patch &patch : patches)
				if (patch.theme == c + 1)
					size++;
			fprintf(ofp, "## theme %d: %d patches; z-score means:", c + 1, size);
			for (int j = 0; j < nfeatures; j++)
				fprintf(ofp, " %.3f", centre[(size_t)theme_order[c] * nfeatures + j]);
			fprintf(ofp, "\n");
		}
		if (std::isfinite(coherence))
			fprintf(ofp, "## Nearest patch in the same theme: %.3f (by chance %.3f); median patch spacing %.1f m\n",
			        coherence, coherence_chance, spacing);
	}
	fprintf(ofp, "## Angles are from the vertical (degrees); means and intercepts in dB; slopes in dB/degree.\n");
	fprintf(ofp, "## total_slope and total_intercept (at 0 deg) describe the line through (near_angle, near_mean)\n");
	fprintf(ofp, "## and (far_angle, far_mean); orthogonal_distance is the signed distance of (total_intercept,\n");
	fprintf(ofp, "## total_slope) from the trend line, positive above it.\n");
	fprintf(ofp, "# lon lat side time_d depth acrosstrack seafloor_slope level_state file window");
	for (int k = 0; k < ARA_NPARAMETERS; k++)
		fprintf(ofp, " %s", ara_names[k]);
	if (nthemes > 0)
		fprintf(ofp, " theme");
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
		if (nthemes > 0)
			fprintf(ofp, " %d", patch.theme);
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

	/* the mean angular response of each theme, in the layout of the angular response
	   file: the bins of each patch's side summed over the patches of the theme */
	if (nthemes > 0) {
		FILE *tfp = fopen(theme_response_file, "w");
		if (tfp == nullptr) {
			fprintf(stderr, "\nUnable to open output file %s\n", theme_response_file);
			fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
			exit(MB_ERROR_OPEN_FAIL);
		}
		fprintf(tfp, "## Backscatter angular response of acoustic themes generated by program %s\n", program_name);
		fprintf(tfp, "## MB-system Version %s\n", MB_VERSION);
		fprintf(tfp, "## Angular response file format: 1.1\n");
		fprintf(tfp, "## ARA file:               %s\n", output_file);
		fprintf(tfp, "## Data:                   %s\n", data_name);
		fprintf(tfp, "## Each window is one theme (\"theme<n>\"): the values of all patches of the theme,\n");
		fprintf(tfp, "## each patch contributing the bins of its side; \"# patches\" gives their number per\n");
		fprintf(tfp, "## side, \"# side\" the mean position of the patch centres. Bin lines as in the input.\n");
		for (int c = 1; c <= nthemes; c++) {
			std::map<long, struct mbba_sums> sums;
			int nside[2] = {0, 0};
			double side_lon[2] = {0.0, 0.0}, side_lat[2] = {0.0, 0.0}, side_depth[2] = {0.0, 0.0},
			       side_xtrack[2] = {0.0, 0.0};
			std::string state;
			bool state_mixed = false;
			for (const struct mbba_patch &patch : patches) {
				if (patch.theme != c)
					continue;
				const int k = patch.side;
				nside[k]++;
				side_lon[k] += patch.lon;
				side_lat[k] += patch.lat;
				side_depth[k] += patch.depth;
				side_xtrack[k] += patch.xtrack;
				if (state.empty())
					state = patch.window->level_state;
				else if (patch.window->level_state != state)
					state_mixed = true;
				for (const struct mbba_bin &bin : patch.window->bins) {
					if (bin.count <= 0 || bin.angle == 0.0 || (bin.angle < 0.0) != (k == 0))
						continue;
					const long key = lround(100.0 * bin.angle);
					struct mbba_sums &sum = sums[key];
					sum.angle = bin.angle;
					sum.count += bin.count;
					sum.sum_db += bin.count * bin.mean;
					sum.sum_db2 += bin.count * (bin.sd * bin.sd + bin.mean * bin.mean);
					sum.sum_lin += bin.count * pow(10.0, 0.1 * bin.linear);
				}
			}
			const int n = nside[0] + nside[1];
			if (n == 0)
				continue;
			fprintf(tfp, "# window: theme%d\n", c);
			fprintf(tfp, "# data: %s\n", data_name);
			fprintf(tfp, "# file: %s\n", output_file);
			fprintf(tfp, "# patches: %d %d\n", nside[0], nside[1]);
			fprintf(tfp, "# position: %.8f %.8f\n", (side_lon[0] + side_lon[1]) / n, (side_lat[0] + side_lat[1]) / n);
			fprintf(tfp, "# depth: %.2f\n", (side_depth[0] + side_depth[1]) / n);
			fprintf(tfp, "# level_state: %s%s\n", state.empty() ? "unknown" : state.c_str(), state_mixed ? " mixed" : "");
			for (int k = 0; k < 2; k++)
				if (nside[k] > 0)
					fprintf(tfp, "# side: %s %.8f %.8f %.2f %.2f %d\n", k == 0 ? "port" : "starboard", side_lon[k] / nside[k],
					        side_lat[k] / nside[k], side_depth[k] / nside[k], side_xtrack[k] / nside[k], nside[k]);
			for (const auto &entry : sums) {
				const struct mbba_sums &sum = entry.second;
				const double mean = sum.sum_db / sum.count;
				fprintf(tfp, "%7.2f %8ld %9.3f %9.3f %8.3f\n", sum.angle, sum.count, 10.0 * log10(sum.sum_lin / sum.count),
				        mean, sqrt(MAX(sum.sum_db2 / sum.count - mean * mean, 0.0)));
			}
			fprintf(tfp, "#\n");
		}
		fclose(tfp);
	}

	/* the theme grid: each cell takes the theme of the nearest patch centre within the
	   theme distance (Thiessen polygons), a geographic grid */
	if (nthemes > 0 && strlen(theme_grid_file) > 0) {
		if (!std::isfinite(spacing) && (theme_cell <= 0.0 || theme_distance <= 0.0)) {
			fprintf(stderr, "\nToo many patches to estimate their spacing: give --theme-cell and --theme-distance\n");
			fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
			exit(MB_ERROR_BAD_USAGE);
		}
		if (theme_distance <= 0.0)
			theme_distance = 2.0 * spacing;
		if (theme_cell <= 0.0)
			theme_cell = MAX(spacing / 5.0, 1.0);
		double lon_min = patches[0].lon, lon_max = patches[0].lon, lat_min = patches[0].lat, lat_max = patches[0].lat;
		for (const struct mbba_patch &patch : patches) {
			lon_min = MIN(lon_min, patch.lon);
			lon_max = MAX(lon_max, patch.lon);
			lat_min = MIN(lat_min, patch.lat);
			lat_max = MAX(lat_max, patch.lat);
		}
		const double lat0 = 0.5 * (lat_min + lat_max);
		const double coslat0 = cos(DTR * lat0);
		const double dy = theme_cell / MBBA_M_PER_DEG;
		const double dx = theme_cell / (MBBA_M_PER_DEG * coslat0);
		const double xmin = dx * floor((lon_min - theme_distance / (MBBA_M_PER_DEG * coslat0)) / dx);
		const double ymin = dy * floor((lat_min - theme_distance / MBBA_M_PER_DEG) / dy);
		const int n_columns = (int)ceil((lon_max + theme_distance / (MBBA_M_PER_DEG * coslat0) - xmin) / dx) + 1;
		const int n_rows = (int)ceil((lat_max + theme_distance / MBBA_M_PER_DEG - ymin) / dy) + 1;
		if ((double)n_columns * n_rows > MBBA_GRID_CELLS_MAX) {
			fprintf(stderr, "\nThe theme grid would have %d x %d cells: give a larger --theme-cell\n", n_columns, n_rows);
			fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
			exit(MB_ERROR_BAD_USAGE);
		}
		const double xmax = xmin + (n_columns - 1) * dx;
		const double ymax = ymin + (n_rows - 1) * dy;

		/* patches in buckets of the theme distance, in local metres */
		std::vector<double> px(npatches), py(npatches);
		for (int i = 0; i < npatches; i++)
			mbba_local(patches[i].lon, patches[i].lat, xmin, coslat0, &px[i], &py[i]);
		double y_origin = ymin * MBBA_M_PER_DEG;
		const int nbx = (int)((xmax - xmin) * MBBA_M_PER_DEG * coslat0 / theme_distance) + 1;
		const int nby = (int)((ymax - ymin) * MBBA_M_PER_DEG / theme_distance) + 1;
		std::vector<std::vector<int>> bucket((size_t)nbx * nby);
		for (int i = 0; i < npatches; i++) {
			const int bx = MIN(MAX((int)(px[i] / theme_distance), 0), nbx - 1);
			const int by = MIN(MAX((int)((py[i] - y_origin) / theme_distance), 0), nby - 1);
			bucket[(size_t)bx * nby + by].push_back(i);
		}
		float *grid = nullptr;
		int grid_error = MB_ERROR_NO_ERROR;
		if (mb_mallocd(verbose, __FILE__, __LINE__, (size_t)n_columns * n_rows * sizeof(float), (void **)&grid, &grid_error) !=
		    MB_SUCCESS) {
			fprintf(stderr, "\nUnable to allocate memory for the theme grid\n");
			fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
			exit(grid_error);
		}
		const float nodata = (float)MB_DEFAULT_GRID_NODATA;
		const double d2max = theme_distance * theme_distance;
		for (int i = 0; i < n_columns; i++)
			for (int j = 0; j < n_rows; j++) {
				double gx, gy;
				mbba_local(xmin + i * dx, ymin + j * dy, xmin, coslat0, &gx, &gy);
				const int bx = MIN(MAX((int)(gx / theme_distance), 0), nbx - 1);
				const int by = MIN(MAX((int)((gy - y_origin) / theme_distance), 0), nby - 1);
				double dmin = -1.0;
				int theme = 0;
				for (int ii = MAX(bx - 1, 0); ii <= MIN(bx + 1, nbx - 1); ii++)
					for (int jj = MAX(by - 1, 0); jj <= MIN(by + 1, nby - 1); jj++)
						for (int p : bucket[(size_t)ii * nby + jj]) {
							const double dd = (gx - px[p]) * (gx - px[p]) + (gy - py[p]) * (gy - py[p]);
							if (dd <= d2max && (dmin < 0.0 || dd < dmin)) {
								dmin = dd;
								theme = patches[p].theme;
							}
						}
				grid[(size_t)i * n_rows + j] = theme > 0 ? (float)theme : nodata;
			}
		mb_path projection = "Geographic";
		if (mb_write_gmt_grd(verbose, theme_grid_file, grid, nodata, n_columns, n_rows, xmin, xmax, ymin, ymax, 1.0,
		                     (double)nthemes, dx, dy, "Longitude (degrees)", "Latitude (degrees)", "Theme",
		                     "Acoustic themes (nearest ARA patch)", projection, argc, argv, &grid_error) != MB_SUCCESS) {
			fprintf(stderr, "\nUnable to write the theme grid %s\n", theme_grid_file);
			mb_freed(verbose, __FILE__, __LINE__, (void **)&grid, &grid_error);
			fprintf(stderr, "\nProgram <%s> Terminated\n", program_name);
			exit(grid_error);
		}
		mb_freed(verbose, __FILE__, __LINE__, (void **)&grid, &grid_error);
		if (verbose > 0)
			fprintf(stderr, "Theme grid %s: %d x %d cells of %.1f m, patches up to %.1f m away\n", theme_grid_file, n_columns,
			        n_rows, theme_cell, theme_distance);
	}

	if (verbose > 0) {
		fprintf(stderr, "\n%d %s windows read, %d patches, %d sides left out\n", nwindows, data_name, (int)patches.size(),
		        nskipped);
		if (trend_ok)
			fprintf(stderr, "Trend line: total_slope = %.6f * total_intercept + %.6f (%d patches)\n", trend_a, trend_b,
			        ntrend);
		fprintf(stderr, "ARA parameters written to %s\n", output_file);
		if (nthemes > 0) {
			fprintf(stderr, "%d themes; theme responses written to %s\n", nthemes, theme_response_file);
			if (std::isfinite(coherence))
				fprintf(stderr, "Nearest patch in the same theme: %.3f (by chance %.3f); median patch spacing %.1f m\n",
				        coherence, coherence_chance, spacing);
		}
	}

	exit(MB_ERROR_NO_ERROR);
}
/*--------------------------------------------------------------------*/
