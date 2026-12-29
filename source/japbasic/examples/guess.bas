10 PRINT "I am thinking of a number between 1 and 100."
20 LET TARGET = INT(RND * 100) + 1
30 LET TRIES = 0
40 LET GUESS = 0
50 WHILE GUESS <> TARGET
60 INPUT "Your guess"; GUESS
70 TRIES = TRIES + 1
80 IF GUESS < TARGET THEN PRINT "Too low."
90 IF GUESS > TARGET THEN PRINT "Too high."
100 WEND
110 PRINT "Correct! You needed "; TRIES; " tries."
