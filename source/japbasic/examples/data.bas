10 DATA "Apples", 12, "Pears", 7, "Plums", 19
20 FOR I = 1 TO 3
30 READ NAME$, COUNT
40 PRINT NAME$; ": "; STRING$(COUNT, "#"); " "; COUNT
50 NEXT I
