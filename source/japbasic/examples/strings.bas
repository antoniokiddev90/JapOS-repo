10 LET S$ = "JapBasic"
20 PRINT S$; " has "; LEN(S$); " letters"
30 PRINT LEFT$(S$, 3); " / "; RIGHT$(S$, 5); " / "; MID$(S$, 4, 5)
40 PRINT UPPER$(S$); " "; LOWER$(S$)
50 PRINT "VAL: "; VAL("42.5") + 1
60 PRINT CHR$(74); CHR$(97); CHR$(112)
70 PRINT "Position of Basic: "; INSTR(S$, "Basic")
