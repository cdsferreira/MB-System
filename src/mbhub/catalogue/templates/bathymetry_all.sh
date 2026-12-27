#: title: Bathymetry map (Kongsberg .all files)
#: about: From raw files to a cleaned bathymetry map: lists the raw files, makes the platform file, preprocesses, flags the worst soundings, processes, grids and plots. Start it in the folder with the raw files.
#: fits: .all .ALL
#: ask: SUFFIX | Ending of the raw files | .all | suffix
#: ask: SPACING? | Cell size of the grid in meters (empty: chosen by mbgrid) | | number
#: ask: MAP | Name of the map | bathymetry
#!/bin/bash
# Lists the raw files; -P leaves out processed files
mbm_makedatalist -S@SUFFIX@ -P -Odatalist_raw.mb-1
# Takes the sensor positions from the raw files
mbmakeplatform --swath=datalist_raw.mb-1 --platform-type-surface-vessel --output=platform.plf
# Makes the files that are processed from here on
mbpreprocess --input=datalist_raw.mb-1 --platform-file=platform.plf
# Lists the files made above; -P leaves out the processed files of an earlier run
mbm_makedatalist -S@SUFFIX:preprocessed@ -P -Odatalist.mb-1
# Creates the ancillary files and the datalist of the processed files
mbdatalist --input=datalist.mb-1 --make-ancilliary --datalistp
# Flags slopes steeper than 45 degrees, and depths far from those around them
mbclean --input=datalist.mb-1 --max-slope=1 --fraction-range=0.5/1.5
mbprocess --input=datalist.mb-1
mbgrid --input=datalistp.mb-1 --data-type=2[[ --spacing=@SPACING@/@SPACING@/meters]] --output=@MAP@
mbm_grdplot -I@MAP@.grd -G2 -C -O@MAP@_map
bash @MAP@_map.cmd
