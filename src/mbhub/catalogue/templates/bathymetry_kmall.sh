#: title: Bathymetry map (Kongsberg .kmall files)
#: about: From raw .kmall files to a cleaned bathymetry map. The sensor positions come from the files themselves, so no platform file is needed. Start it in the folder with the raw files.
#: fits: .kmall
#: ask: SPACING? | Cell size of the grid in meters (empty: chosen by mbgrid) | | number
#: ask: MAP | Name of the map | bathymetry
#!/bin/bash
# Lists the raw files; -P leaves out processed files
mbm_makedatalist -S.kmall -P -Odatalist_raw.mb-1
# Makes the files that are processed from here on
mbpreprocess --input=datalist_raw.mb-1
# Lists the files made above; -P leaves out the processed files of an earlier run
mbm_makedatalist -S.mb261 -P -Odatalist.mb-1
# Creates the ancillary files and the datalist of the processed files
mbdatalist --input=datalist.mb-1 --make-ancilliary --datalistp
# Flags slopes steeper than 45 degrees, and depths far from those around them
mbclean --input=datalist.mb-1 --max-slope=1 --fraction-range=0.5/1.5
mbprocess --input=datalist.mb-1
mbgrid --input=datalistp.mb-1 --data-type=2[[ --spacing=@SPACING@/@SPACING@/meters]] --output=@MAP@
mbm_grdplot -I@MAP@.grd -G2 -C -O@MAP@_map
bash @MAP@_map.cmd
