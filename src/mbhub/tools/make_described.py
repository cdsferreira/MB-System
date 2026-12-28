#!/usr/bin/env python3
#------------------------------------------------------------------------------
#    The MB-system:  make_described.py   26 December 2026
#
#    Copyright (c) 2026 by
#    Christian dos Santos Ferreira
#      MARUM
#      University of Bremen
#      Bremen Germany
#    David W. Caress (caress@mbari.org)
#      Monterey Bay Aquarium Research Institute
#      Moss Landing, California, USA
#    Dale N. Chayes
#      Center for Coastal and Ocean Mapping
#      University of New Hampshire
#      Durham, New Hampshire, USA
#
#    MB-System was created by Caress and Chayes in 1992 at the
#      Lamont-Doherty Earth Observatory
#      Columbia University
#      Palisades, NY 10964
#
#    See README.md file for copying and redistribution conditions.
#------------------------------------------------------------------------------
"""Writes catalogue/described/*.json for the commands listed here, from the rules found in
the sources and man pages of MB-System. The commands in OWN have files written by hand."""
import json, os

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "catalogue", "described")
OWN = {"bash", "mbdatalist", "mbgrid", "mbm_grdplot", "mbm_makedatalist", "mbmakeplatform", "mbpreprocess", "mbprocess"}


def pin(name, type, file=None, **more):
    p = {"name": name, "type": type}
    if file is not None:
        p["file"] = file
    p.update(more)
    return p


def side(name, type, file, **more):  # not shown in the node unless connected
    return pin(name, type, file, main=False, **more)


def swath(key="input:datalist.mb-1", **more):
    return pin("Swath data", "datalist", "{%s}" % key, reads_listed_files=True, **more)


def beside(name, type, suffix, **more):
    return pin(name, type, beside=suffix, **more)


PAR = beside("Parameter files", "parameters", ".par", main=False)
EDITS = beside("Edits", "edits", ".esf")
EDITED = [".esf", ".par"]
D = {}
# their results are averages or solutions for a whole survey (in OWN mbmakeplatform and mbpreprocess as well)
WHOLE_SURVEY = {"mbareaclean", "mbbackangle", "mbbackpattern", "mbgpstide", "mbm_rollerror", "mbnavadjust", "mbnavadjust-qt",
                "mbnavadjustmerge", "mbrolltimelag", "mbsvpbest"}


def add(names, title, common, inputs, outputs=(), **more):
    for n in names.split():
        D[n] = dict(command=n, title=title, common=common.split(), inputs=list(inputs), outputs=list(outputs), **more)


# ---- editing and cleaning
add("mbareaclean", "Clean by area", "input median-filter plane-fit std-dev-filter bin-size bounds verbose",
    [swath(beside=EDITED)], [EDITS, PAR])
add("mbclean", "Clean bathymetry", "input spike-max deviation-max depth-range fraction-range range-min max-slope zap-beams cube-spacing cube-flag cube-prediction verbose",
    [swath(beside=EDITED), side("Predicted grid", "grid", "{cube-prediction}", part=r"^(?!median)(.+)$")], [EDITS, PAR])
add("mbvoxelclean", "Clean by density", "input voxel-size occupy-threshold neighborhood range-minimum range-maximum verbose",
    [swath(beside=EDITED)], [EDITS, PAR])
add("mbedit mbedit-qt", "Edit pings", "input format browse run-mbprocess verbose", [swath("input", beside=EDITED)], [EDITS, PAR])
D["mbedit-qt"]["inputs"].append(side("Reference grid", "grid", "{reference}"))
add("mbeditviz mbeditviz-qt", "Edit in 3D", "input format simple-mean-grid verbose", [swath("input", beside=EDITED)], [EDITS, PAR])
add("mbnavedit mbnavedit-qt", "Edit navigation", "input format browse run-mbprocess verbose",
    [swath("input", beside=[".nve", ".par"])], [beside("Edited navigation", "navigation", ".nve"), PAR])
add("mbvelocitytool mbvelocitytool-qt", "Edit sound speed", "input display-svp-file edit-svp-file verbose",
    [swath("input"), pin("Profile to edit", "svp", "{edit-svp-file}"), side("Profile to show", "svp", "{display-svp-file}")],
    [beside("Sound speed profile", "svp", ".svp"), PAR])
D["mbvelocitytool-qt"]["outputs"].append(side("Saved profile", "svp", "{save-edit-svp}"))
add("mbgetesf", "Extract edits", "input output format mode verbose", [pin("Swath file", "swath", "{input}")],
    [pin("Edits", "edits", "{output|>}")])
add("mbdumpesf", "List edits", "input output verbose", [pin("Edits", "edits", "{input}")], [pin("Edits", "edits", "{output}"), pin("Listing", "text", "{>}")])
add("mbhistory", "Versions of edits", "input list show diff restore tag prune", [swath("input", beside=[".esf"])],
    [beside("Restored edits", "edits", ".esf", when=["restore", "restore-tag", "restore-date"])])
add("mbset", "Set processing", "input parameter look-for-files explicit verbose",
    [swath(beside=[".par", ".esf", ".nve", ".svp", ".tde", ".gps.tde", ".aga", ".sga"]),
     side("Amplitude correction", "amplitude table", "{parameter[AMPCORRFILE:]}"),
     side("Sidescan correction", "sidescan table", "{parameter[SSCORRFILE:]}"),
     side("Topography grid", "grid", "{parameter[AMPSSCORRTOPOFILE:]}"),
     side("Beam pattern", "beam pattern", "{parameter[BSPATTERNFILE:]}"),
     side("Sound speed profile", "svp", "{parameter[SVPFILE:]}"),
     side("Tide", "tide", "{parameter[TIDEFILE:]}"),
     side("Navigation", "navigation", "{parameter[NAVFILE:]}"),
     side("Adjusted navigation", "navigation", "{parameter[NAVADJFILE:]}"),
     side("Edits", "edits", "{parameter[EDITSAVEFILE:]}"),
     side("Static corrections", "statics", "{parameter[STATICFILE:]}")],
    [beside("Parameter files", "parameters", ".par")])

# ---- backscatter
add("mbbackangle", "Backscatter by angle", "input data-kind topography-grid beam-pattern-mode angle-bins pings-average output-grid verbose",
    [swath(), pin("Topography grid", "grid", "{topography-grid}")],
    [pin("Amplitude table", "amplitude table", "{input:datalist.mb-1}_tot.aga", when=["data-kind=1", "!data-kind"], unless="response-only"),
     pin("Sidescan table", "sidescan table", "{input:datalist.mb-1}_tot.sga", when=["data-kind=2", "!data-kind"], unless="response-only"),
     beside("Amplitude tables", "amplitude tables", ".aga", when=["data-kind=1", "!data-kind"], unless="response-only", main=False),
     beside("Sidescan tables", "sidescan tables", ".sga", when=["data-kind=2", "!data-kind"], unless="response-only", main=False),
     PAR, pin("Angular response", "response", "{response}")])
add("mbbackara", "Acoustic themes", "input output data-kind themes theme-grid theme-response correction points verbose",
    [pin("Angular response", "response", "{input}"), side("Response for correction", "response", "{correction-response}")],
    [pin("Parameters", "text", "{output}", **{"else": "{input}.ara"}), pin("Theme grid", "grid", "{theme-grid}"),
     side("Theme responses", "response", "{theme-response}"), side("Theme correction", "theme correction", "{correction}")], repeatable=True)
add("mbbackclass", "Classify seafloor", "samples level-grid theme-grid label-column grain-columns area output combine verbose",
    [pin("Samples", "text", "{samples}"), pin("Backscatter grid", "grid", "{level-grid}"), side("Theme grid", "grid", "{theme-grid}"),
     side("Class names", "text", "{class-map}"), side("Training areas", "text", "{training-areas}")],
    [pin("Class map", "grid", "{output:mbbackclass}_level.grd", when="level-grid", unless="area"),
     side("Class map of themes", "grid", "{output:mbbackclass}_theme.grd", when="theme-grid", unless="area"),
     side("Combined class map", "grid", "{output:mbbackclass}_combined.grd", when="combine", unless="area"),
     side("Color table", "palette", "{output:mbbackclass}.cpt")], repeatable=True)
add("mbbackpattern", "Beam pattern", "input output angle-bin min-count verbose", [swath()],
    [pin("Beam pattern table", "beam pattern", "{output}", **{"else": "{input:datalist.mb-1}.bsp"})])
add("mbfilter", "Filter backscatter", "input data-kind smooth-filter contrast-filter hipass-filter threshold verbose", [swath()],
    [beside("Filtered amplitude", "filtered", ".ffa", when="data-kind=1"),
     beside("Filtered bathymetry", "filtered", ".ffb", when="data-kind=0"),
     beside("Filtered sidescan", "filtered", ".ffs", unless=["data-kind=1", "data-kind=0"])])
add("mbsslayout", "Lay out sidescan", "input platform-file topo-grid-file swath-width line-route output-name1 output-name2 verbose",
    [swath("input"), side("Platform", "platform", "{platform-file}"), pin("Topography grid", "grid", "{topo-grid-file}"),
     side("Route", "route", "{line-route}"), side("Line times", "text", "{line-time-list}"), side("Line positions", "text", "{line-position-list}"),
     side("Navigation", "navigation", "{nav-file}"), side("Sensor depth", "text", "{sensordepth-file}"), side("Altitude", "text", "{altitude-file}"),
     side("Heading", "text", "{heading-file}"), side("Attitude", "text", "{attitude-file}"), side("Sound speed", "text", "{soundspeed-file}")])

# ---- gridding and plotting
add("mbmosaic", "Mosaic backscatter", "input output data-type grid-spacing bounds priority-source topography-grid use-nan extra-grids verbose",
    [swath(beside=[".ffa", ".ffs"]), side("Topography grid", "grid", "{topography-grid}")],
    [pin("Mosaic", "grid", "{output:grid}.grd", unless=["grid-format=1", "grid-format=2"]),
     pin("Mosaic", "text", "{output:grid}.asc", when=["grid-format=1", "grid-format=2"]),
     side("Plot script", "script", "{output:grid}.grd.cmd", yields="{output:grid}.grd.ps", unless=["grid-format=1", "grid-format=2"]),
     side("Counts", "grid", "{output:grid}_num.grd", when="extra-grids", unless="!priority-range"),
     side("Standard deviation", "grid", "{output:grid}_sd.grd", when="extra-grids", unless="!priority-range")],
    new=[{"option": "data-type", "value": "4"}, {"option": "output", "value": "sidescan"}])
D["mbmosaic"]["titles"] = [{"option": "data-type", "value": v, "title": t} for v, t in
                          (("3", "Mosaic amplitude"), ("3F", "Mosaic amplitude"), ("4", "Mosaic sidescan"), ("4F", "Mosaic sidescan"))]


def macro(name, title, common, inputs, script="{O|I}.cmd", yields="{O|I}.ps", type="plot"):
    add(name, title, common, inputs,
        [pin("Plot script", "script", script, yields=yields), side("Image" if type == "image" else "Plot", type, yields, when="X")])


GRID = pin("Grid", "grid", "{I}")
SHADE = side("Shading grid", "grid", "{K}")
macro("mbm_grd3dplot", "Prepare 3D plot", "I O G E A D K L V X", [GRID, SHADE, side("Draped grid", "grid", "{N}")])
macro("mbm_grdtiff", "Prepare GeoTIFF", "I O G A D K W Z V X", [GRID, SHADE], "{O|I}_tiff.cmd", "{O|I}.tif", "image")
macro("mbm_plot", "Prepare swath plot", "I O F G C N S L R V X", [pin("Swath data", "datalist", "{I:datalist.mb-1}", reads_listed_files=True, beside=[".ffa", ".ffs"])],
      "{O|I:datalist.mb-1}.cmd", "{O|I:datalist.mb-1}.ps")
XY = pin("Data", "text", "{I}", part=r"([^:]+)$")
macro("mbm_xyplot", "Prepare xy plot", "I O J R S L N V X", [XY])
macro("mbm_histplot", "Prepare histogram", "I O C J L R V X", [XY])
for n in ("mbm_xyplot", "mbm_histplot"):  # the file may follow symbol and color
    D[n]["outputs"] = [pin("Plot script", "script", "{O}", **{"else": "{I}", "strip": "^.*:", "suffix": ".cmd", "makes": [".cmd", ".ps"]}),
                       side("Plot", "plot", "{O}", when="X", **{"else": "{I}", "strip": "^.*:", "suffix": ".ps"})]


def pymacro(name, title, common, inputs, source="{input}", strip=r"^.*/|\.[^./]*$", ending="", result=".{format:pdf}", type="plot"):
    """The plot is named after the input, without folder and ending, and made in the current folder."""
    named = {"else": source, "strip": strip}
    add(name, title, common, inputs,
        [pin("Plot script", "script", "{output}", suffix=ending + ".sh", makes=[ending + ".sh", result], **named),
         side("Image" if type == "image" else "Plot", type, "{output}", suffix=result, when="execute", **named)])


PSHADE = side("Shading grid", "grid", "{intensity-file}")
pymacro("mbpy_grdplot", "Prepare grid plot", "input output format color-mode contour title execute verbose",
        [pin("Grid", "grid", "{input}"), PSHADE, side("Grid for contours", "grid", "{contour-file}"),
         side("Navigation of", "datalist", "{nav-file}", part="^([^:,]+)")])
pymacro("mbpy_grd3dplot", "Prepare 3D plot", "input output format view exaggeration color-mode title execute verbose",
        [pin("Grid", "grid", "{input}"), PSHADE, side("Draped grid", "grid", "{drape-file}")])
pymacro("mbpy_histplot", "Prepare histogram", "input output format cell-width title execute verbose", [pin("Data", "text", "{input}")])
pymacro("mbpy_xyplot", "Prepare xy plot", "input output format symbol pen title execute verbose", [pin("Data", "text", "{input}", part="^([^:]+)")], strip=r"^.*/|:.*$|\.[^./:]*(:.*)?$")
D["mbpy_xyplot"]["repeatable"] = True
pymacro("mbpy_plot", "Prepare swath plot", "input output format color-mode contour navigation title execute verbose",
        [swath(beside=[".ffa", ".ffs"])], "{input:datalist.mb-1}")
pymacro("mbpy_grdtiff", "Prepare GeoTIFF", "input output color-mode magnitude azimuth execute verbose",
        [pin("Grid", "grid", "{input}"), PSHADE], ending="_tiff", result=".tif", type="image")
add("mbgrdviz mbgrdviz-qt", "View grids", "grid-file overlay-file verbose",
    [pin("Grid", "grid", "{grid-file}"), pin("Overlay", "grid", "{overlay-file}")])
add("mbm_grdcut", "Cut out grid", "I O R V", [GRID], [pin("Grid", "grid", "{O}")])
add("mbm_grdinfo", "Grid statistics", "I R V", [GRID], [pin("Listing", "text", "{>}")])
add("mbm_arc2grd", "ArcGIS to grid", "I O J V", [pin("ArcGIS grid", "arcgrid", "{I}")], [pin("Grid", "grid", "{O}")])
add("mbm_grd2arc", "Grid to ArcGIS", "I O N V", [GRID], [pin("ArcGIS grid", "arcgrid", "{O}")])
add("mbgrd2octree", "Grid to octree", "input output bounds verbose", [pin("Grid", "grid", "{input|I}")],
    [pin("Octree", "model", "{output|O}", suffix=".bo")])
add("mbgrdtilemaker", "Grid to tiles", "input output tile-dimension tile-spacing verbose", [pin("Grid", "grid", "{input|I}")],
    [pin("Tile list", "text", "{output|O}/tiles.csv")])
add("mbtiff2png", "GeoTIFF to PNG", "input world output transparency-white transparency-black verbose",
    [pin("Image", "image", "{input}"), side("World file", "text", "{world}")],
    [pin("Image", "image", "{output}", suffix=".png", **{"else": "{input}", "strip": r"\.tiff?$"})])

# ---- lists and statistics of swath files
LIST = pin("Listing", "text", "{>}")
add("mbinfo", "Swath statistics", "input output-file output-format quick good-nav bounds verbose", [swath("input")],
    [LIST, side("Statistics", "text", "{input}.inf", when="output-file", unless=["output-format=1", "output-format=2"]),
     side("Statistics", "text", "{input}_inf.json", when="output-file", unless="!output-format=1"),
     side("Statistics", "text", "{input}_inf.xml", when="output-file", unless="!output-format=2")])
add("mblist", "List soundings", "input output-format output-file decimate dump-mode check-mode bounds verbose",
    [swath(), side("Secondary file", "text", "{secondary-file}")], [pin("Listing", "text", "{output-file|>}")], new_output="soundings.txt")
add("mbnavlist", "List navigation", "input output-format decimate nav-channel bounds verbose", [swath()],
    [pin("Navigation", "navigation", "{>}")], new_output="navigation.txt")
add("mbctdlist", "List CTD data", "input output-format decimate verbose", [swath()], [LIST], new_output="ctd.txt")
add("mbhistogram", "Histogram", "input data-type bins value-range gaussian intervals verbose", [swath("input")], [LIST], new_output="histogram.txt")
add("mbm_rollerror", "Roll error", "I F W", [pin("Swath file", "swath", "{I}")])
add("mbm_stat", "Beam statistics", "I V", [pin("Output of mbinfo", "text", "{I}")], [LIST])
add("mbformat", "List formats", "input format list-ids", [side("Swath file", "swath", "{input}", must_exist=False)], [LIST])
add("mbm_utm", "Convert UTM", "I O E Q V", [pin("Positions", "text", "{I}")], [pin("Positions", "text", "{O|>}")])
add("mbroutetime", "Times on route", "input route-file output range-threshold verbose", [swath(), pin("Route", "route", "{route-file}")],
    [pin("Waypoint times", "text", "{output}", **{"else": "{input:datalist.mb-1}_wpttime_d.txt"})])
add("mbrolltimelag", "Roll time lag", "input output lag-range npings nav-channel verbose", [swath()],
    [pin("Time lags", "text", "{output}_timelagest.txt", **{"else": "{input:datalist.mb-1}", "strip": r"\.mb-?[0-9]+$", "suffix": "_timelagest.txt"})])
add("mbswath2las", "Export to LAS", "input output projection use-amplitude write-prj bounds verbose", [swath()],
    [pin("Point cloud", "pointcloud", "{output}"), beside("Point clouds", "pointcloud", ".las", unless="output", strip=r"\.mb[0-9]+$")])
add("mbmakedatalist", "List swath files", "input suffix output format ignore-processed verbose",
    [pin("Swath files", "swath", content="suffix", option="suffix")],
    [pin("Datalist", "datalist", "{output:datalist.mb-1}", content="suffix", option="suffix")], new=[{"option": "suffix", "value": ".all"}])
add("mbm_multidatalist", "Create ancillary files", "I N X V", [swath("I:datalist.mb-1")])
add("mbm_multiprocess", "Process swath data", "I X V",
    [pin("Swath data", "datalist", "{I:datalist.mb-1}", reads_listed_files=True, beside=[".par", ".esf", ".nve", ".svp", ".tde", ".gps.tde", ".aga", ".sga"])],
    [pin("Processed files", "swath", content="processed")])
add("mbcopy", "Copy or convert", "input output format merge-file ping-average bounds verbose",
    [pin("Swath file", "swath", "{input|<}"), side("Data to merge", "swath", "{merge-file}"), side("Comments", "text", "{comment-file}")],
    [pin("Swath file", "swath", "{output|>}")])
add("mbm_copy mbm_multicopy", "Copy or convert files", "I F C V", [swath("I:datalist.mb-1")])

# ---- tide, sound speed, navigation
add("mbotps", "Predict tides", "input use-mbprocess skip-existing otps-model tide-position start-time end-time tide-output tide-station-file verbose",
    [swath("input", when="!tide-position", beside=[".par"]), side("Tide station", "tide", "{tide-station-file}")],
    [beside("Tide files", "tide", ".tde", when="input"), pin("Tide", "tide", "{tide-output:tide_model.txt}", unless="input"),
     beside("Parameter files", "parameters", ".par", when="use-mbprocess", main=False)])
add("mbgpstide", "Tides from GPS", "input output setparameters interval geoid offset verbose", [swath(beside=[".par"])],
    [pin("Tide", "tide", "{output}"), beside("Tide files", "tide", ".gps.tde", unless="output"),
     beside("Parameter files", "parameters", ".par", when="setparameters", main=False)])
add("mblevitus", "Mean sound speed", "location output-file verbose", [], [pin("Sound speed profile", "svp", "{output-file:velocity}")])
add("mbm_makesvp", "Profile from swath data", "I O M D A V", [swath("I:datalist.mb-1")], [pin("Sound speed profile", "svp", "{O|>}")],
    new=[{"option": "O", "value": "profile.svp"}])
add("mbsvplist", "List sound speed", "input output counts duplicates process verbose", [swath(beside=[".par"])],
    [LIST, beside("Parameter files", "parameters", ".par", when="process", main=False)])
add("mbsvpselect", "Choose sound speed", "input svplist method verbose", [swath(beside=[".par"]), pin("List of profiles", "text", "{svplist:svplist.mb-1}")],
    [beside("Parameter files", "parameters", ".par")])
add("mbsvpbest", "Compare sound speed", "input svpfolder outputfolder period resolution selection apply-best plots verbose", [swath(beside=[".par"])],
    [pin("Results", "folder", "{outputfolder:svpprofiles}"), beside("Parameter files", "parameters", ".par", when="apply-best", main=False)])
add("mbsvpextract", "Extract sound speed", "input outputfolder svpfolder period resolution woa-version verbose",
    [pin("Sites or route", "route", "{input|sites|route}")], [pin("Profiles", "folder", "{outputfolder}")])
add("mbfnv2navlab", "Fnv to NavLab", "input output verbose", [pin("Navigation", "navigation", "{input|<}")], [pin("NavLab file", "navlab", "{output|>}")])
add("mbnavlab2fnv", "NavLab to fnv", "input output verbose", [pin("NavLab file", "navlab", "{input|<}")], [pin("Navigation", "navigation", "{output|>}")])
add("mbphins2fnv", "PHINS to fnv", "input output date verbose", [pin("PHINS file", "phins", "{input}")],
    [pin("Navigation", "navigation", "{output}", **{"else": "{input}.fnv"})])
add("mbusbl2fnv", "USBL to fnv", "input output verbose", [pin("USBL file", "text", "{input|<}")], [pin("Navigation", "navigation", "{output|>}")])
add("mbauvloglist", "List AUV log", "input output-field nav-file altitude-file print-header verbose",
    [pin("AUV log", "auvlog", "{input}"), side("Navigation", "navigation", "{nav-file}"), side("Altitude", "text", "{altitude-file}")], [LIST],
    repeatable=True, new_output="auvlog.txt")
add("mbminirovnav", "MiniROV navigation", "input-nav-file input-ctd-file output utm-zone interval verbose",
    [pin("Navigation log", "text", "{input-nav-file}"), side("CTD log", "text", "{input-ctd-file}"),
     side("DVL log", "text", "{input-dvl-file}"), side("ROV log", "text", "{input-rov-file}")], [pin("Navigation", "navigation", "{output}")])
add("mbnavadjust mbnavadjust-qt", "Adjust navigation", "input verbose", [pin("Project", "project", "{input}")])
add("mbnavadjustmerge", "Change a project", "input output create-project import find-crossings autopick invert-navigation apply-navigation verbose",
    [pin("Project", "project", "{input}", when="!create-project"),
     pin("Swath data", "datalist", "{import|import-as-survey}", part=r"^(.*?)(?::-?\d+)?$", main=False, reads_listed_files=True),
     side("Ties", "ties", "{import-tie-list}")],
    [pin("Project", "project", "{output|create-project}", certain=False), side("Ties", "ties", "{export-tie-list}")], repeatable=True)

# ---- sub-bottom
add("mbextractsegy", "Extract SEG-Y", "input output route start-line time-list sample-format verbose",
    [swath(), side("Route", "route", "{route}"), side("Times", "text", "{time-list}")],
    # other_env.segy or other.segy, as the data are; without --output sbp_0001_env.segy
    [pin("SEG-Y files", "segy", "{output}*.segy"),
     pin("SEG-Y files", "segy", "", unless="output", suffix="_*.segy", strip="^[^/]*/?", **{"else": "{start-line}"}),
     pin("SEG-Y files", "segy", "sbp_*.segy", unless=["output", "start-line"])])
SEGY = pin("SEG-Y file", "segy", "{input}")
add("mbsegygrid", "Grid SEG-Y", "input output trace-mode time-sweep decimation gain agc filter verbose", [SEGY],
    [pin("Grid", "grid", "{output}", suffix=".grd"), side("Plot script", "script", "{output}.grd.cmd", yields="{output}.grd.ps")])
add("mbsegypsd", "SEG-Y spectra", "input output fft-length time-sweep trace-range verbose", [SEGY],
    [pin("Grid", "grid", "{output}.grd"), side("Mean spectrum", "text", "{output}_psd.txt")])
add("mbsegyinfo", "SEG-Y statistics", "input output-file verbose", [SEGY], [LIST, side("Statistics", "text", "{input}.sinf", when="output-file")])
add("mbsegylist", "List SEG-Y headers", "input output-format decimate verbose", [SEGY], [LIST], new_output="segy.txt")
add("mb7k2jstar", "Reson to Jstar", "input output extract-mode route-file bottom-pick verbose",
    [swath("input"), side("Route", "route", "{route-file}")], [pin("Jstar file", "swath", "{output}")])
add("mbwcdview", "View water column", "input ping swath curtain export verbose", [pin("Swath or sub-bottom file", "swath", "{input}"), side("Navigation", "navigation", "{nav}")],
    [side("Image", "image", "{export}"), side("Curtain image", "image", "{export-curtain}")])

# ---- no files
add("mbabsorption", "Sound absorption", "sound-speed depth frequency ph salinity temperature", [], [LIST])
add("mbconfig", "Version and folders", "version prefix levitus otps", [], [LIST])
add("mbdefaults", "Set defaults", "lonflip time-gap project verbose", [], [LIST])
add("mbmapscale", "Map scale", "latitude alvinxy verbose", [], [LIST])
add("mbtime", "Convert time", "epoch-time calendar-time verbose", [], [LIST])

# ---- photographs
IMAGES = pin("List of images", "imagelist", "{input:imagelist.mb-1}")
CAMERA = [side("Camera calibration", "calibration", "{calibration-file}"), side("Platform", "platform", "{platform-file}"),
          side("Navigation", "navigation", "{navigation-file}"), side("Tide", "tide", "{tide-file}")]
QUALITY = side("Image quality", "text", "{image-quality-file}")
TOPO = side("Topography grid", "grid", "{topography-grid}")
CORR = side("Image correction", "imagecorrection", "{correction-file}")
add("mbgetphotocorrection", "Image correction table", "input output platform-file calibration-file topography-grid threads verbose",
    [IMAGES] + CAMERA + [QUALITY, TOPO], [pin("Image correction", "imagecorrection", "{output|correction-file:imagelist_cameracorrection.yml}")])
add("mbphotomosaic", "Photo mosaic", "input output image-spacing projection bounds correction-file platform-file calibration-file threads verbose",
    [IMAGES] + CAMERA + [QUALITY, TOPO, CORR], [pin("Image", "image", "{output|image-file}")])
add("mbphotogrammetry", "Photogrammetry", "input output platform-file calibration-file trim bin-size algorithm threads verbose",
    [IMAGES] + CAMERA + [QUALITY, side("Survey line", "route", "{survey-line-file}")],
    [pin("Soundings", "swath", "{output}.mb251", unless=["survey-line-file", "output-number-pairs"])])
add("mbphoto2tiles", "Images to 3D tiles", "input glb surface-tileset topography-grid correction-file platform-file threads verbose",
    [pin("List of images", "imagelist", "{input}")] + CAMERA + [TOPO, CORR, side("Soundings", "datalist", "{surface-soundings}")],
    [pin("3D model", "model", "{glb:images.glb}", unless="no-glb"), side("Tileset", "folder", "{surface-tileset}")])
add("mbimagelist", "List images", "input files imagelist left right parameters verbose", [pin("List of images", "imagelist", "{input:imagelist.mb-2}")],
    [pin("List of images", "imagelist", "{>}", when="imagelist"), pin("Listing", "text", "{>}", unless="imagelist")])
add("mbimagecorrect", "Correct image", "input output histogram-equalization gamma-correction clahe-correction verbose",
    [pin("Image", "image", "{input}")], [pin("Image", "image", "{output}")])
add("mbpy_3dtiles", "Prepare 3D tiles", "input output subdir grid datalist execute verbose", [], [pin("Script", "script", "{output:3dtiles}.sh", certain=False)])

if __name__ == "__main__":
    assert not OWN & set(D)
    for name, d in sorted(D.items()):
        if name in WHOLE_SURVEY:
            d = {"command": d["command"], "title": d["title"], "whole_survey": True, **d}
        with open(os.path.join(OUT, name + ".json"), "w") as f:
            json.dump(d, f, indent=1)
            f.write("\n")
    print(len(D), "descriptions written")
