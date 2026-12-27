#: title: Sub-bottom section
#: about: Statistics, trace headers and a plotted section of one SEG-Y file. The section is drawn by shot number: where a file gives every trace the same number (some Parasound files do), it shows one trace only, and mbsegygrid needs --distance-plot.
#: fits: .sgy .segy .seg .SGY .SEGY .SEG
#: ask: FILE | SEG-Y file | line.sgy
#: ask: NAME | Name of the section | section
#!/bin/bash
mbsegyinfo --input=@FILE@ > @NAME@_statistics.txt
# Time, shot number and position of the traces
mbsegylist --input=@FILE@ --output-format=TSXY > @NAME@_traces.txt
mbsegygrid --input=@FILE@ --output=@NAME@
bash @NAME@.grd.cmd
