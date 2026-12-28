; SHELVES draws an open shelf unit in elevation: sides, top, bottom and evenly spaced shelves.
; Load it with APPLOAD, then type SHELVES. Part of Design Studio, Apache-2.0.
(setq *shelf-board* 18.0)                                  ; thickness of the board, kept for the next time

(defun shelf:box (x y w h)
  (command "_.RECTANG" (list x y) (list (+ x w) (+ y h))))

(defun c:shelves (/ p w h n b x y gap i echo)
  (setq echo (getvar "CMDECHO"))
  (setvar "CMDECHO" 0)
  (initget 1)
  (setq p (getpoint "\nLower left corner: "))
  (initget 7)
  (setq w (getdist p "\nWidth: "))
  (initget 7)
  (setq h (getdist p "\nHeight: "))
  (initget 6)
  (setq b (getreal (strcat "\nBoard thickness <" (rtos *shelf-board* 2 2) ">: ")))
  (if b (setq *shelf-board* b) (setq b *shelf-board*))
  (initget 4)
  (if (null (setq n (getint "\nNumber of shelves <3>: "))) (setq n 3))
  (setq x (car p) y (cadr p))
  (shelf:box x y b h)                                      ; the two sides
  (shelf:box (- (+ x w) b) y b h)
  (shelf:box (+ x b) y (- w b b) b)                        ; bottom and top
  (shelf:box (+ x b) (- (+ y h) b) (- w b b) b)
  (setq gap (/ (- h (* b (+ n 2))) (float (1+ n))) i 1)
  (repeat n
    (shelf:box (+ x b) (+ y b (* i gap) (* (1- i) b)) (- w b b) b)
    (setq i (1+ i)))
  (setvar "CMDECHO" echo)
  (princ (strcat "\n" (itoa (+ n 4)) " boards, " (rtos gap 2 1) " clear between them."))
  (princ))
