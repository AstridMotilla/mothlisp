; hello.lisp: a tiny program to practise on.
;
; Put the cursor on one of the lines below and press Ctrl+E: the
; answer shows at the bottom of the screen. Change something, Ctrl+E
; again. Press F5 to save and run the file, then type (demo) in the
; Workbench.
;
; (Every .lisp file is loaded when MOTHLISP starts, so a file like this
; should only define things; the noisy part waits inside DEMO.)

(define greet (lambda (name) (list 'hello name)))

(greet 'moth)

(define square (lambda (x) (* x x)))

(map square '(1 2 3 4 5))

(define stars (lambda (n)
  (if (> n 0)
      (progn (princ '*) (stars (- n 1)))
      (print 'done))))

(define tune (lambda (notes)
  (if notes
      (progn (beep (car notes)) (wait 4) (tune (cdr notes)))
      (hush))))

(define demo (lambda ()
  (progn (print (greet 'moth))
         (stars 10)
         (tune '(262 330 392 523))
         'bye)))
