; LENGTHS adds up lines, polylines, arcs and circles, layer by layer. For profiles, edge banding, skirting.
; Load it with APPLOAD, then type LENGTHS. Part of Design Studio, Apache-2.0.
(defun c:lengths (/ ss i e layer len found all)
  (if (setq ss (ssget '((0 . "LINE,LWPOLYLINE,ARC,CIRCLE,ELLIPSE,SPLINE"))))
    (progn
      (setq i 0 all 0.0)
      (repeat (sslength ss)
        (setq e (ssname ss i)
              i (1+ i)
              layer (cdr (assoc 8 (entget e)))
              len (vlax-curve-getDistAtParam e (vlax-curve-getEndParam e))
              all (+ all len))
        (if (assoc layer found)
          (setq found (subst (cons layer (+ len (cdr (assoc layer found)))) (assoc layer found) found))
          (setq found (cons (cons layer len) found))))
      (foreach f (vl-sort found '(lambda (a b) (< (car a) (car b))))
        (princ (strcat "\n" (car f) ": " (rtos (cdr f)))))
      (princ (strcat "\nTogether: " (rtos all) " in " (itoa (sslength ss)) " objects."))))
  (princ))
