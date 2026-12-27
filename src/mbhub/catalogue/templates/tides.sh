#: title: Tide correction
#: about: Predicts the tide along the tracks with the OTPS tide model, applies it and lists the processed files. Needs OTPS and its tide model on this computer. For files that are preprocessed already.
#: fits: preprocessed
#: ask: DATALIST | Datalist of the files to correct | datalist.mb-1
#!/bin/bash
# Writes a tide file beside each swath file and enters it in the parameter file
mbotps --input=@DATALIST@ --use-mbprocess
mbprocess --input=@DATALIST@
mbdatalist --input=@DATALIST@ --datalistp
