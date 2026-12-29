10 PRINT "Sine wave:"
20 FOR X = 0 TO 60
30 LET Y = INT((SIN(X / 6) + 1) * 20)
40 PRINT SPC(Y); "*"
50 NEXT X
