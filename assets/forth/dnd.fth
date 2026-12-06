\ ──────────────────────────────────────────────────────────────────
\ dnd.fth — Automated Multi-Volume Cabinet & Stacked File Copy Demo
\ Usage:
\   $ forthc dnd.fth
\   $ forth dnd.fbc
\
\ Features:
\   - Relies only on /SYS and /ANDERS (auto-uses /MSX if mounted)
\   - Places Cabinet instances using Golden Section (phi ~ 1.618)
\   - Multi-selects balanced Big (>= 32 KiB) & Small (< 32 KiB) files
\   - Overlapping batches keep Haiku Stacked File Operations visible
\   - Periodically reclaims space & runs console FS integrity checks
\   - Press 'q' / 'Q' / ESC to exit cleanly
\ ──────────────────────────────────────────────────────────────────

32768 CONSTANT BIG-THRESH
10240 CONSTANT LOW-FREE-KB
0     CONSTANT RUN-INFINITE   \ set to 1 to run infinitely until Ctrl+C / 'q' / ESC
12    CONSTANT MAX-ROUNDS

VARIABLE SEED
VARIABLE HAS-MSX
VARIABLE RUNNING
VARIABLE ROUND-NO
VARIABLE WND-A
VARIABLE WND-B
VARIABLE WND-C
VARIABLE BIG-N
VARIABLE SMALL-N
VARIABLE SEL-TOTAL
VARIABLE COPY-ERRS
VARIABLE DST-ID

123456789 SEED !
0 HAS-MSX !
1 RUNNING !
0 ROUND-NO !
0 WND-A !
0 WND-B !
0 WND-C !
0 COPY-ERRS !

\ Compact 32-bit LCG PRNG
: RAND ( -- u )
  SEED @ 1103515245 * 12345 + DUP SEED !
  16 RSHIFT 32767 AND
;

: RAND-MOD ( n -- 0..n-1 )
  DUP 1 < IF DROP 0 EXIT THEN
  RAND SWAP MOD
;

\ Check quit keys ('q', 'Q', ESC, Ctrl+C)
: CHECK-QUIT ( -- )
  KEY? IF
    KEY
    DUP 113 = OVER 81 = OR OVER 27 = OR SWAP 3 = OR IF
      0 RUNNING !
    THEN
  THEN
;

\ Golden Section (phi = 1.618) desktop placement slots on 1024x768
\ Usable area: x=96..1008 (912px), y=36..748 (712px)
\   61.8% width  = 548px, 38.2% width  = 352px (12px gap)
\   61.8% height = 434px, 38.2% height = 266px (12px gap)
: PLACE-PHI ( wnd slot -- )
  3 AND
  DUP 0 = IF DROP  96  36 548 434 CAB-PLACE EXIT THEN
  DUP 1 = IF DROP 656  36 352 434 CAB-PLACE EXIT THEN
  DUP 2 = IF DROP  96 482 548 266 CAB-PLACE EXIT THEN
  DROP            656 482 352 266 CAB-PLACE
;

\ Map source slot index -> directory path string
: SRC-DIR ( id -- addr u )
  DUP 0 = IF DROP S" /SYS" EXIT THEN
  DUP 1 = IF DROP S" /ANDERS/foundations/logic" EXIT THEN
  DUP 2 = IF DROP S" /ANDERS/foundations/mltt" EXIT THEN
  DUP 3 = IF DROP S" /MSX/msx" EXIT THEN
  DROP            S" /MSX/tbios"
;

\ Map destination volume index -> staging directory path string
: DST-DIR ( id -- addr u )
  DUP 0 = IF DROP S" /SYS/dnd_tmp" EXIT THEN
  DUP 1 = IF DROP S" /ANDERS/dnd_tmp" EXIT THEN
  DROP            S" /MSX/dnd_tmp"
;

\ Pick random source directory ID (0..2 without /MSX, 0..4 with /MSX)
: PICK-SRC ( -- id )
  HAS-MSX @ IF 5 ELSE 3 THEN RAND-MOD
;

\ Pick random destination volume ID with guaranteed free space (>= 9 MiB)
: PICK-DST ( -- id )
  HAS-MSX @ IF
    S" /MSX" VOL-INFO DROP 9216 >= IF
      3 RAND-MOD EXIT
    THEN
  THEN
  2 RAND-MOD
;

\ Balanced Multi-Selection: pick up to 2 big files & 3 small files
: SELECT-MIXED ( wnd -- count )
  DUP CAB-SEL-CLEAR
  0 BIG-N !
  0 SMALL-N !
  0 SEL-TOTAL !
  DUP CAB-COUNT
  DUP 1 < IF DROP DROP 0 EXIT THEN
  DUP RAND-MOD ( wnd n start )
  OVER 0 DO
    ( wnd n start )
    DUP I + 2 PICK MOD ( wnd n start idx )
    >R 2 PICK R@ CAB-ITEM-SIZE ( wnd n start sz )
    DUP 0 > IF
      DUP BIG-THRESH >= IF
        BIG-N @ 2 < IF
          3 PICK R@ CAB-SEL-ADD
          BIG-N @ 1 + BIG-N !
          SEL-TOTAL @ 1 + SEL-TOTAL !
        THEN
      ELSE
        SMALL-N @ 3 < IF
          3 PICK R@ CAB-SEL-ADD
          SMALL-N @ 1 + SMALL-N !
          SEL-TOTAL @ 1 + SEL-TOTAL !
        THEN
      THEN
    THEN
    DROP R> DROP
  LOOP
  DROP DROP DROP
  SEL-TOTAL @
;

\ Close any open demo Cabinet windows
: CLOSE-CABS ( -- )
  WND-A @ IF WND-A @ WND-CLOSE 0 WND-A ! THEN
  WND-B @ IF WND-B @ WND-CLOSE 0 WND-B ! THEN
  WND-C @ IF WND-C @ WND-CLOSE 0 WND-C ! THEN
;

\ Print single volume stats + integrity check
: CHECK-ONE-VOL ( addr u -- )
  2DUP TYPE ." : free="
  2DUP VOL-INFO SWAP . ." /" . ." KiB  fsck="
  VOL-CHECK DUP 0 = IF
    DROP ." [OK]" CR
  ELSE
    ." [ERR=" . ." ]" CR
  THEN
;

\ Run console filesystem integrity check on all mounted volumes
: CHECK-ALL-VOLS ( -- )
  ." [DND] ── Filesystem Integrity Check ──" CR
  S" /SYS"    CHECK-ONE-VOL
  S" /ANDERS" CHECK-ONE-VOL
  HAS-MSX @ IF
    S" /MSX"  CHECK-ONE-VOL
  THEN
;

\ Clean staging dir on volume if low on space or forced
: MAYBE-CLEAN-VOL ( vol-a vol-u dir-a dir-u force -- )
  >R 2SWAP VOL-INFO DROP ( dir-a dir-u free-kb )
  LOW-FREE-KB < R> OR IF
    2DUP ." [DND] Cleaning " TYPE ."  -> removed "
    VOL-CLEAN . ." items" CR
  ELSE
    2DROP
  THEN
;

: CLEAN-STAGING ( force -- )
  >R
  S" /SYS"    S" /SYS/dnd_tmp"    R@ MAYBE-CLEAN-VOL
  S" /ANDERS" S" /ANDERS/dnd_tmp" R@ MAYBE-CLEAN-VOL
  HAS-MSX @ IF
    S" /MSX"  S" /MSX/dnd_tmp"    R@ MAYBE-CLEAN-VOL
  THEN
  R> DROP
;

\ Wait for active stacked file copies to finish while animating UI
: WAIT-COPIES ( -- )
  BEGIN
    RUNNING @
  WHILE
    CHECK-QUIT
    COPY-STATUS ( active errs )
    COPY-ERRS !
    0 = IF EXIT THEN
    160 MS
  REPEAT
;

\ Run one automated Golden-Section Cabinet + Multi-Select Copy round
: RUN-ROUND ( r -- )
  ." [DND] Round " DUP . CR
  DUP >R

  \ 0. Reclaim space before round if any volume is below 10 MiB free
  0 CLEAN-STAGING

  \ 1. Open Source Cabinet A & B and Destination Cabinet C at rotated phi slots
  PICK-SRC SRC-DIR CAB-OPEN DUP WND-A !
  DUP IF R@ 0 + PLACE-PHI ELSE DROP THEN

  PICK-SRC SRC-DIR CAB-OPEN DUP WND-B !
  DUP IF R@ 1 + PLACE-PHI ELSE DROP THEN

  PICK-DST DST-ID !
  DST-ID @ DST-DIR CAB-OPEN DUP WND-C !
  DUP IF R@ 2 + PLACE-PHI ELSE DROP THEN

  \ 2. Select balanced Big + Small files in BOTH Cabinets before enqueuing
  WND-A @ IF
    WND-A @ SELECT-MIXED DUP 0 > IF
      ." [DND]   Cab-A selected " . ." items (big=" BIG-N @ . ." small=" SMALL-N @ . ." )" CR
    ELSE
      DROP
    THEN
  THEN

  WND-B @ IF
    WND-B @ SELECT-MIXED DUP 0 > IF
      ." [DND]   Cab-B selected " . ." items (big=" BIG-N @ . ." small=" SMALL-N @ . ." )" CR
    ELSE
      DROP
    THEN
  THEN
  \ 3. Enqueue overlapping multi-select copies for stacked Haiku File Operations dialog
  WND-A @ IF
    WND-A @ DST-ID @ DST-DIR CAB-COPY-SEL DROP
  THEN
  WND-B @ IF
    WND-B @ PICK-DST DST-DIR CAB-COPY-SEL DROP
  THEN

  \ 4. Wait for stacked operations to complete
  WAIT-COPIES
  COPY-ERRS @ 0 > IF
    ." [DND]   Copy errors reported: " COPY-ERRS @ . CR
  THEN

  \ 5. Reclaim space if low or every 2 rounds, then verify FS integrity
  R@ 1 AND 1 = CLEAN-STAGING
  CHECK-ALL-VOLS

  CLOSE-CABS
  R> DROP
  DROP
;

: DND-DEMO ( -- )
  ." ======================================================" CR
  ."  B-System Automated Cabinet & File Copy Demo (phi)" CR
  ."  Press Ctrl+C, 'q', or ESC to stop." CR
  ." ======================================================" CR

  \ Probe mounted volumes & clean any leftover staging files from interrupted runs
  S" /MSX" VOL-INFO SWAP DROP 0 > IF 1 ELSE 0 THEN HAS-MSX !
  1 CLEAN-STAGING
  CHECK-ALL-VOLS

  1 RUNNING !
  0 ROUND-NO !
  BEGIN
    RUNNING @ RUN-INFINITE ROUND-NO @ MAX-ROUNDS < OR AND
  WHILE
    CHECK-QUIT
    RUNNING @ IF
      ROUND-NO @ RUN-ROUND
      ROUND-NO @ 1 + ROUND-NO !
    THEN
  REPEAT

  \ Final cleanup & integrity verification
  1 CLEAN-STAGING
  CHECK-ALL-VOLS
  CLOSE-CABS
  ." [DND] Demo complete." CR
;

DND-DEMO
