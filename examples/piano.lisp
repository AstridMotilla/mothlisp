; A piano that paints what you play.
; Run (PIANO), play with a s d f g h j k, quit with q.

(DEFINE KEYS '((97 262 4 0) (115 294 6 1) (100 330 14 2) (102 349 2 3)
               (103 392 3 4) (104 440 1 5) (106 494 5 6) (107 523 13 7)))

(DEFINE FIND (LAMBDA (K L)
  (IF L (IF (= K (CAR (CAR L))) (CAR L) (FIND K (CDR L))) NIL)))

(DEFINE HLINE (LAMBDA (X Y W C)
  (IF (> W 0) (PROGN (PIXEL X Y C) (HLINE (+ X 1) Y (- W 1) C)) T)))

(DEFINE RECT (LAMBDA (X Y W H C)
  (IF (> H 0) (PROGN (HLINE X Y W C) (RECT X (+ Y 1) W (- H 1) C)) T)))

(DEFINE NOTE (LAMBDA (N Y)
  (PROGN (BEEP (NTH 1 N))
         (RECT (* 40 (NTH 3 N)) Y 36 5 (NTH 2 N))
         (WAIT 3) (HUSH))))

(DEFINE PLAY (LAMBDA (Y)
  (LET ((K (KEY)))
    (IF (= K 113) (PROGN (HUSH) (TEXT) 'BYE)
      (LET ((N (FIND K KEYS)))
        (IF N (PROGN (NOTE N Y) (PLAY (IF (> Y 190) 0 (+ Y 6)))) (PLAY Y)))))))

(DEFINE PIANO (LAMBDA () (PROGN (GRAPHICS) (PLAY 0))))
