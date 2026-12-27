#: title: Edit soundings by hand and update the map
#: about: Opens the 3D editor for the files of a datalist. When its window is closed, the edits are applied and the map is made again. For files that are preprocessed already.
#: fits: preprocessed
#: ask: DATALIST | Datalist of the files to edit | datalist.mb-1
#: ask: SPACING? | Cell size of the grid in meters (empty: chosen by mbgrid) | | number
#: ask: MAP | Name of the map | bathymetry_edited
#!/bin/bash
# The run goes on when the window is closed
mbeditviz-qt --input=@DATALIST@
mbprocess --input=@DATALIST@
mbdatalist --input=@DATALIST@ --datalistp
mbgrid --input=@DATALIST:processed@ --data-type=2[[ --spacing=@SPACING@/@SPACING@/meters]] --output=@MAP@
mbm_grdplot -I@MAP@.grd -G2 -C -O@MAP@_map
bash @MAP@_map.cmd
