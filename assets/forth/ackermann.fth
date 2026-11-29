\ ackermann.fth — classical Ackermann function
\ A(m,n) = n+1                when m = 0
\        = A(m-1, 1)          when n = 0
\        = A(m-1, A(m, n-1))  otherwise
\ CALLCNT counts entries. RECURSE is the ANS spelling of MYSELF.
\ Each recursive call takes one return-stack frame. This file only
\ defines the word. A(3,n) for n > 5 overflows the default 256-frame
\ return stack; the POSIX test runs it on a large heap.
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
