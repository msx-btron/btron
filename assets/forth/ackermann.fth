\ ackermann.fth — classical Ackermann function
\ A(m,n) = n+1                when m = 0
\        = A(m-1, 1)          when n = 0
\        = A(m-1, A(m, n-1))  otherwise
\ CALLCNT counts entries. RECURSE is the ANS spelling of MYSELF.
\ Each recursive call takes one return-stack frame.
\ ACK. prints m n u calls. The table stops at A(3,4): that is 126
\ return frames and fits the default 256-frame stack. A(3,6) does not.
\ No line is a single word: forthc treats the last one-word line as a launch.

VARIABLE CALLCNT

: ACKERMANN ( m n -- u )
  1 CALLCNT +! OVER 0= IF
    SWAP DROP 1 +
  ELSE DUP 0= IF
    DROP 1 - 1 RECURSE
  ELSE 2DUP 1 - RECURSE
    -ROT DROP 1 - SWAP RECURSE
  THEN THEN ;

: ACK. ( m n -- )
  0 CALLCNT ! 2DUP ACKERMANN
  ROT . SWAP . . CALLCNT @ .
  CR ;

0 0 ACK.
0 1 ACK.
1 0 ACK.
1 1 ACK.
2 1 ACK.
2 2 ACK.
2 4 ACK.
3 0 ACK.
3 1 ACK.
3 2 ACK.
3 3 ACK.
3 4 ACK.
