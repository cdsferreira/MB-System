#: title: Overview of a survey
#: about: Statistics of the files of a datalist, a plot of the tracks and one of the depths. Changes nothing in the data.
#: fits: datalist
#: ask: DATALIST | Datalist of the files | datalist.mb-1
#!/bin/bash
mbinfo --input=@DATALIST@ > survey_statistics.txt
# Tracks with the names of the files
mbm_plot -I@DATALIST@ -NF -Osurvey_tracks
bash survey_tracks.cmd
# Depths in colour
mbm_plot -I@DATALIST@ -G1 -Osurvey_depths
bash survey_depths.cmd
