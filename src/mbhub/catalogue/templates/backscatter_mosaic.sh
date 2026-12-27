#: title: Backscatter mosaic
#: about: Corrects the sidescan for the change with the grazing angle, using the slopes of a topography grid, then processes, smooths, mosaics and plots it. For files that are preprocessed already; clean the bathymetry first.
#: fits: preprocessed
#: ask: DATALIST | Datalist of the files | datalist.mb-1
#: ask: SPACING? | Cell size of the mosaic in meters (empty: chosen by mbmosaic) | | number
#: ask: MAP | Name of the mosaic | backscatter
#!/bin/bash
# Lists the processed files, and grids the topography for the seafloor slopes
mbprocess --input=@DATALIST@
mbdatalist --input=@DATALIST@ --datalistp
mbgrid --input=@DATALIST:processed@ --data-type=2 --output=@MAP@_topography
# Tables of the mean sidescan by grazing angle
mbbackangle --input=@DATALIST@ --data-kind=2 --topography-grid=@MAP@_topography.grd
mbset --input=@DATALIST@ --parameter=SSCORRFILE:@DATALIST@_tot.sga
mbset --input=@DATALIST@ --parameter=AMPSSCORRTOPOFILE:@MAP@_topography.grd
mbprocess --input=@DATALIST@
# Smooths the sidescan; -A4F below mosaics the smoothed values
mbfilter --input=@DATALIST:processed@ --data-kind=2 --smooth-filter=2/5/3
mbmosaic --input=@DATALIST:processed@ --data-type=4F[[ --grid-spacing=@SPACING@/@SPACING@/meters]] --output=@MAP@
mbm_grdplot -I@MAP@.grd -G1 -W1/4 -S -O@MAP@_map
bash @MAP@_map.cmd
