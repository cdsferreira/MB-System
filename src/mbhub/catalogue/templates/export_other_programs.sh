#: title: Export for other programs
#: about: Writes the soundings as text (longitude, latitude, depth) and as a LAS point cloud, and a grid of them as a GeoTIFF image for a GIS.
#: fits: processed
#: ask: DATALIST | Datalist of the files | datalistp.mb-1
#: ask: SPACING? | Cell size of the grid in meters (empty: chosen by mbgrid) | | number
#: ask: NAME | Name of the files | export
#!/bin/bash
# Every sounding: longitude, latitude, depth
mblist --input=@DATALIST@ --beam-range=A --output-format=XYZ > @NAME@.xyz
mbswath2las --input=@DATALIST@ --output=@NAME@.las
mbgrid --input=@DATALIST@ --data-type=2[[ --spacing=@SPACING@/@SPACING@/meters]] --output=@NAME@
mbm_grdtiff -I@NAME@.grd -G2 -O@NAME@
bash @NAME@_tiff.cmd
