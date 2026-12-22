// AutoLISP routines: the language, and what they do in a drawing.
#include <doctest.h>

#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/lisp.hpp>

#include <algorithm>
#include <cmath>
#include <string>

using namespace ak::draft;

namespace {
struct Desk {
  MemDb db;
  std::string log;
  Session s{db, [this](const std::string& t) { log += t + "\n"; }};
  Desk() { Tables t = db.tables(); t.linetypes = standardLinetypes(true); LayoutDef l; t.layouts = {l}; db.setTables(t); db.file = "/job/plan.dwg"; }
  std::string operator()(const std::string& code) { log.clear(); s.text(code); while (!log.empty() && log.back() == '\n') log.pop_back(); return log; }
  void load(const std::string& code, const std::string& file = "/job/tools.lsp") { log.clear(); Scripts::instance().load(s, file, code); }
  std::vector<Entity> all() const { std::vector<Entity> v; for (Id i : db.order()) v.push_back(*db.get(i)); return v; }
};
}  // namespace

TEST_CASE("draft lisp: the language") {
  Desk d;
  const std::pair<const char*, const char*> sums[] = {
      {"(+ 1 2)", "3"}, {"(+ 1 2.5)", "3.5"}, {"(/ 7 2)", "3"}, {"(/ 7 2.0)", "3.5"}, {"(- 5)", "-5"}, {"(* 2 3 4)", "24"}, {"(rem 7 3)", "1"}, {"(1+ 4)", "5"}, {"(max 1 2.0)", "2.0"}, {"(sqrt 16)", "4.0"}, {"(expt 2 10)", "1024"}, {"(fix 3.9)", "3"},
      {"(logand 7 5)", "5"}, {"(atan 1 1)", "0.785398"}, {"(boole 6 5 3)", "6"}, {"(lsh 1 4)", "16"}, {"pi", ""}, {"(list 1 2.0 \"a\\\"b\" 'c)", "(1 2.0 \"a\\\"b\" C)"},
      {"(cons 1 2)", "(1 . 2)"}, {"'(1 2 . 3)", "(1 2 . 3)"}, {"(cadr '(1 2 3))", "2"}, {"(caddr '(1 2 3))", "3"}, {"(cddr '(1 2 3))", "(3)"}, {"(assoc 8 '((0 . \"LINE\") (8 . \"0\")))", "(8 . \"0\")"}, {"(cdr (assoc 10 '((10 1.0 2.0))))", "(1.0 2.0)"},
      {"(append '(1) '(2 3) nil '(4))", "(1 2 3 4)"}, {"(reverse '(1 2 3))", "(3 2 1)"}, {"(nth 1 '(a b c))", "B"}, {"(last '(1 2 3))", "3"}, {"(length '(1 2 3))", "3"}, {"(member 2 '(1 2 3))", "(2 3)"}, {"(subst 9 2 '(1 2 3))", "(1 9 3)"},
      {"(mapcar '+ '(1 2 3) '(10 20 30))", "(11 22 33)"}, {"(mapcar '(lambda (x) (* x x)) '(1 2 3))", "(1 4 9)"}, {"(mapcar (function (lambda (x / y) (setq y x) (+ y 1))) '(1 2))", "(2 3)"}, {"(apply '+ '(1 2 3))", "6"},
      {"(strcat \"a\" \"b\")", "\"ab\""}, {"(substr \"drafting\" 2 3)", "\"raf\""}, {"(strcase \"Ab\")", "\"AB\""}, {"(strlen \"abc\")", "3"}, {"(atof \"2.5x\")", "2.5"}, {"(itoa 12)", "\"12\""}, {"(rtos 2.5 2 3)", "\"2.5\""}, {"(rtos 66.5 4 2)", "\"5'-6 1/2\\\"\""},
      {"(angtos (/ pi 4) 0 2)", "\"45\""}, {"(wcmatch \"WALL-EXT\" \"WALL*,DOOR*\")", "T"}, {"(wcmatch \"A12\" \"@##\")", "T"}, {"(wcmatch \"A12\" \"~A*\")", "nil"}, {"(wcmatch \"b\" \"[a-c]\")", "T"}, {"(ascii \"A\")", "65"}, {"(chr 66)", "\"B\""},
      {"(if nil 1 2)", "2"}, {"(cond (nil 1) ((= 1 1) 5) (t 6))", "5"}, {"(and 1 nil)", "nil"}, {"(or nil 2)", "T"}, {"(progn 1 2 3)", "3"}, {"(= 1 1.0)", "T"}, {"(= \"a\" \"a\")", "T"}, {"(/= 1 2)", "T"}, {"(< 1 2 3)", "T"}, {"(equal '(1 2) '(1 2))", "T"}, {"(equal 1.0 1.01 0.1)", "T"}, {"(eq '(1) '(1))", "nil"},
      {"(type 1)", "INT"}, {"(type \"a\")", "STR"}, {"(type car)", "SUBR"}, {"(numberp 1.5)", "T"}, {"(vl-sort '(3 1 2 1) '<)", "(1 2 3)"}, {"(vl-sort-i '(30 10 20) '<)", "(1 2 0)"}, {"(vl-remove 2 '(1 2 3 2))", "(1 3)"}, {"(vl-position 'b '(a b c))", "1"}, {"(vl-string-search \"ft\" \"draft\")", "3"}, {"(vl-string-subst \"X\" \"a\" \"banana\")", "\"bXnana\""}, {"(vl-every 'numberp '(1 2))", "T"}, {"(vl-string-trim \" \" \"  a \")", "\"a\""},
      {"(distance '(0 0) '(3 4))", "5.0"}, {"(polar '(0 0) 0 5)", "(5.0 0.0 0.0)"}, {"(angle '(0 0) '(0 5))", "1.5708"}, {"(inters '(0 0) '(10 10) '(0 10) '(10 0))", "(5.0 5.0 0.0)"}, {"(inters '(0 0) '(1 1) '(0 10) '(10 0))", "nil"}, {"(read \"(a 1)\")", "(A 1)"}, {"(eval (list '+ 1 2))", "3"},
      {"((lambda (a b) (- a b)) 5 3)", "2"}, {"(vl-catch-all-error-p (vl-catch-all-apply '/ '(1 0)))", "T"}, {"(boundp 'nosuch)", "nil"}, {"(progn (princ \"hi\") (princ))", "hi"}, {"(cvunit 1 \"inch\" \"mm\")", "25.4"}, {"(getvar \"dwgname\")", "\"plan.dwg\""}, {"; nothing", ""}, {"(progn ;| a\n b |; 4)", "4"}};
  for (auto& [code, is] : sums) if (code[0] == '(' || code[0] == '\'') { INFO(code); if (code[0] == '(') CHECK(d(code) == is); else CHECK(d(std::string("(progn ") + code + ")") == is); }
  CHECK(d("(setq a 1 b (+ a 1))") == "2");
  CHECK(d("!b") == "2");
  CHECK(d("(defun fact (n) (if (<= n 1) 1 (* n (fact (1- n)))))") == "FACT");
  CHECK(d("(fact 10)") == "3628800");
  // Local names get their old values back.
  d("(setq x 7)"), d("(defun f (x / y) (setq y x x 0) y)");
  CHECK(d("(f 3)") == "3");
  CHECK(d("!x") == "7");
  CHECK(d("(progn (setq i 0) (while (< i 5) (setq i (1+ i))) i)") == "5");
  CHECK(d("(progn (setq s 0) (foreach k '(1 2 3) (setq s (+ s k))) (repeat 3 (setq s (* 2 s))) s)") == "48");
  CHECK(d("(progn (setq big nil) (repeat 200000 (setq big (cons 1 big))) (length big))") == "200000");
  d("(setq big nil)");
  // What goes wrong is said.
  CHECK(d("(nosuch 1)") == "; error: no function definition: NOSUCH");
  CHECK(d("(+ 1 \"a\")") == "; error: bad argument type: numberp: \"a\"");
  CHECK(d("(/ 1 0)") == "; error: divide by zero");
  CHECK(d("(car 5)") == "; error: bad argument type: listp 5");
  CHECK(d("(list 1 2").find("closing bracket") != std::string::npos);
  CHECK(d("(defun g () (g))") == "G");
  CHECK(d("(g)") == "; error: the routine calls itself too often");
  CHECK(!d.s.busy());
  CHECK(d("(progn (setq *error* (lambda (m) (princ (strcat \"caught \" m)) (princ))) (car 5))") == "caught bad argument type: listp 5");
  d("(setq *error* nil)");
}

TEST_CASE("draft lisp: a routine that asks and draws") {
  Desk d;
  d.load(R"((defun c:shelf (/ p w h n i gap old)
  (setq old (getvar "OSMODE") )
  (setvar "CMDECHO" 0)
  (setvar "osmode" 0)
  (if (not (tblsearch "LAYER" "Shelf")) (command "_.-LAYER" "_M" "Shelf" "_C" "3" "" ""))
  (initget 1)
  (setq p (getpoint "\nLower left corner: "))
  (initget 7)
  (setq w (getdist p "\nWidth: "))
  (setq h (getdist p "\nHeight <2100>: "))
  (if (null h) (setq h 2100.0))
  (initget 6)
  (setq n (cond ((getint "\nNumber of shelves <4>: ")) (4)))
  (command "_.RECTANG" p (list (+ (car p) w) (+ (cadr p) h)))
  (setq gap (/ h (float (1+ n))) i 1)
  (repeat n
    (command "_.LINE" (list (car p) (+ (cadr p) (* i gap))) (list (+ (car p) w) (+ (cadr p) (* i gap))) "")
    (setq i (1+ i)))
  (setvar "OSMODE" old)
  (princ (strcat "\n" (itoa n) " shelves drawn."))
  (princ)))");
  INFO(d.log);
  auto& f = Scripts::instance().files;
  REQUIRE(!f.empty());
  CHECK(f.back().commands == std::vector<std::string>{"SHELF"});
  CHECK(f.back().trouble.empty());
  REQUIRE(Commands::instance().find("shelf"));
  d.s.text("shelf");
  REQUIRE(d.s.ask());
  CHECK(d.s.prompt() == "Lower left corner:");
  d.s.text("");                                             // the bit in INITGET wants a point
  REQUIRE(d.s.ask());
  d.s.text("100,50");
  CHECK(d.s.prompt() == "Width:");
  d.s.point({1000, 50});                                    // shown with the mouse
  CHECK(d.s.prompt() == "Height <2100>:");
  d.s.text("");
  d.s.text("0");                                            // not allowed
  d.s.text("3");
  INFO(d.log);
  CHECK(!d.s.busy());
  auto e = d.all();
  REQUIRE(e.size() == 4);
  CHECK(e[0].type == EType::Polyline);
  CHECK(length(e[0]) == doctest::Approx(2 * (900 + 2100)));
  CHECK(e[1].p(0).y == doctest::Approx(50 + 525));
  CHECK(e[3].p(1).x == doctest::Approx(1000));
  CHECK(e[3].props.layer == "Shelf");
  REQUIRE(d.db.tables().layer("Shelf"));
  CHECK(d.db.tables().layer("Shelf")->color == 3);
  CHECK(d.log.find("3 shelves drawn.") != std::string::npos);
  // All of it is one step to undo.
  CHECK(d.db.undo());
  CHECK(d.db.order().empty());
  CHECK(!d.db.tables().layer("Shelf"));
  CHECK(d.db.redo());
  CHECK(d.db.order().size() == 4);
  // Escape in the middle ends it, and the next one starts afresh.
  d.s.text("SHELF");
  d.s.text("0,0");
  d.s.escape();
  CHECK(!d.s.busy());
  CHECK(d.db.order().size() == 4);
  CHECK(d("(+ 1 1)") == "2");
  // Loading it again replaces it; forgetting takes the command away.
  d.load("(defun c:shelf () (princ \"new\") (princ))");
  CHECK(f.size() == 1);
  CHECK(d("shelf") == "new");
  Scripts::instance().forget(0);
  CHECK(!Commands::instance().find("shelf"));
  CHECK(Commands::instance().find("line"));
  CHECK(Commands::instance().find("l")->name == "LINE");
}

TEST_CASE("draft lisp: objects, selections and commands with pause") {
  Desk d;
  d.s.script("LINE 0,0 30,40 ;");
  d.s.script("CIRCLE 100,100 10");
  d.s.script("LINE 0,0 0,10 ;");
  CHECK(d("(progn (setq ss (ssget \"X\" '((0 . \"LINE\"))) tot 0 i 0) (repeat (sslength ss) (setq e (entget (ssname ss i)) tot (+ tot (distance (cdr (assoc 10 e)) (cdr (assoc 11 e)))) i (1+ i))) tot)") == "60.0");
  CHECK(d("(sslength (ssget \"X\" '((-4 . \"<OR\") (0 . \"CIRCLE\") (-4 . \"<AND\") (0 . \"LINE\") (-4 . \">=,*,*\") (11 1.0 0.0 0.0) (-4 . \"AND>\") (-4 . \"OR>\"))))") == "2");
  CHECK(d("(ssget \"X\" '((8 . \"Walls\")))") == "nil");
  CHECK(d("(sslength (ssget \"X\" '((-4 . \"<NOT\") (0 . \"CIR*\") (-4 . \"NOT>\"))))") == "2");
  CHECK(d("(sslength (ssget \"_C\" '(-1 -1) '(1 1)))") == "2");
  CHECK(d("(vlax-curve-getDistAtParam (entlast) (vlax-curve-getEndParam (entlast)))") == "10.0");
  CHECK(d("(vla-get-area (vlax-ename->vla-object (ssname (ssget \"X\" '((0 . \"CIRCLE\"))) 0)))") == "314.159");
  // Change one through its list.
  d("(progn (setq e (entget (ssname (ssget \"X\" '((0 . \"CIRCLE\"))) 0))) (entmod (subst (cons 40 25.0) (assoc 40 e) (append e '((62 . 1))))) (princ))");
  CHECK(d.all()[1].radius == 25);
  CHECK(d.all()[1].props.color == 1);
  d("(vla-put-layer (entlast) \"Beams\")");
  CHECK(d.all()[2].props.layer == "Beams");
  CHECK(d.db.tables().layer("Beams"));
  // Make some.
  d("(entmake '((0 . \"LWPOLYLINE\") (100 . \"AcDbEntity\") (100 . \"AcDbPolyline\") (90 . 3) (70 . 1) (10 0.0 0.0) (10 50.0 0.0) (42 . 1.0) (10 50.0 50.0)))");
  REQUIRE(d.all().size() == 4);
  CHECK(d.all()[3].closed);
  CHECK(d.all()[3].v[1].bulge == 1);
  d("(progn (entmake '((0 . \"TEXT\") (10 5.0 5.0 0.0) (11 20.0 5.0 0.0) (40 . 3.0) (1 . \"Sill%%d\") (72 . 1) (73 . 2))) (princ))");
  CHECK(d.all()[4].text == "Sill\xC2\xB0");
  CHECK(d.all()[4].attach == 5);
  CHECK(d.all()[4].p().x == 20);
  CHECK(d("(cdr (assoc 1 (entget (entlast))))") == "\"Sill\xC2\xB0\"");
  d("(progn (entmake '((0 . \"BLOCK\") (2 . \"Tag\") (70 . 0) (10 0.0 0.0 0.0))) (entmake '((0 . \"CIRCLE\") (10 0.0 0.0 0.0) (40 . 4.0))) (entmake '((0 . \"ATTDEF\") (10 0.0 0.0 0.0) (40 . 2.0) (1 . \"-\") (2 . \"NO\") (3 . \"Number\") (70 . 0))) (entmake '((0 . \"ENDBLK\"))) (princ))");
  REQUIRE(d.db.tables().block("Tag"));
  CHECK(d.db.tables().block("Tag")->entities.size() == 2);
  d("(command \"_.-INSERT\" \"Tag\" '(200 200) 1 1 0 \"D12\")");
  INFO(d.log);
  REQUIRE(d.all().size() == 6);
  CHECK(d.all()[5].type == EType::Insert);
  CHECK(d("(cdr (assoc 1 (entget (entnext (entlast)))))") == "\"D12\"");
  CHECK(d("(cdr (assoc 0 (entget (entnext (entnext (entlast))))))") == "\"SEQEND\"");
  d("(progn (setq a (entget (entnext (entlast)))) (entmod (subst '(1 . \"D13\") (assoc 1 a) a)) (princ))");
  CHECK(d.all()[5].attribs[0].value == "D13");
  // Numbered names, the way lists of doors are made.
  CHECK(d("(progn (setq n 0) (tblnext \"BLOCK\" T) (tblnext \"BLOCK\"))") == "nil");
  // Commands that take a selection set, one that asks the person in between, and one left open.
  d("(command \"_.MOVE\" (ssget \"X\" '((0 . \"CIRCLE\"))) \"\" '(0 0) '(10 0))");
  CHECK(d.all()[1].p().x == 110);
  d("(progn (command \"_.CIRCLE\" pause 7) (princ))");
  REQUIRE(d.s.ask());
  CHECK(d.s.prompt().find("center point") != std::string::npos);
  d.s.point({300, 300});
  CHECK(!d.s.busy());
  CHECK(d.all().back().radius == 7);
  d("(command \"_.LINE\" '(0 0) '(5 5))");
  REQUIRE(d.s.ask());
  d.s.text("9,9");
  d.s.text("");
  CHECK(!d.s.busy());
  CHECK(d.all().back().p(1).x == 9);
  d("(progn (command \"_.ROTATE\" (entlast) \"\" '(5 5) 90) (command \"_.ERASE\" (entlast) \"\"))");
  const std::size_t n = d.all().size();
  d("(progn (command \"_.UNDO\" \"_Begin\") (command \"_.DIMLINEAR\" '(0 0) '(50 0) '(0 -10)) (command \"_.UNDO\" \"_End\"))");
  CHECK(d.all().size() == n + 1);
  CHECK(d("(cdr (assoc 42 (entget (entlast))))") == "50.0");
  d("(progn (command \"_.TEXT\" '(1 1) 2.5 0 \"Two words\") (princ))");
  INFO(d.log);
  CHECK(!d.s.busy());
  CHECK(d.all().back().text == "Two words");
  // The person selects, picks and chooses.
  d("(progn (setq ss (ssget '((0 . \"CIRCLE\")))) (sslength ss))");
  REQUIRE(d.s.ask());
  CHECK(d.s.ask()->selecting);
  d.s.text("all");
  d.log.clear();
  d.s.text("");
  CHECK(d.log.find("2") != std::string::npos);
  d("(progn (initget \"Yes No\") (getkword \"\\nGo on? [Yes/No] <Yes>: \"))");
  REQUIRE(d.s.ask());
  CHECK(d.s.prompt() == "Go on? or [Yes/No] <Yes>:");
  d.log.clear();
  d.s.text("n");
  CHECK(d.log == "\"No\"\n");
  d("(car (entsel))");
  d.s.pick(d.db.order()[0], {15, 20});
  CHECK(d.log.find("Entity name") != std::string::npos);
  d("(getstring T \"Name: \")");
  d.log.clear();
  d.s.text("Acme Works");
  CHECK(d.log == "\"Acme Works\"\n");
  // Settings.
  d("(setvar \"CLAYER\" \"Beams\")");
  CHECK(d.db.tables().current.layer == "Beams");
  CHECK(d("(getvar \"CLAYER\")") == "\"Beams\"");
  d("(setvar \"FILLETRAD\" 12.0)");
  CHECK(d("(getvar \"filletrad\")") == "12.0");
  CHECK(d("(setvar \"NOSUCH\" 1)").find("rejected") != std::string::npos);
  CHECK(!d.s.busy());
}

TEST_CASE("draft lisp: files it cannot run say why") {
  Desk d;
  Scripts::instance().files.clear();
  CHECK(Scripts::instance().load(d.s, "/x/a.fas", "").trouble.find("compiled") != std::string::npos);
  CHECK(Scripts::instance().load(d.s, "/x/a.arx", "").trouble.find("another CAD") != std::string::npos);
  CHECK(Scripts::instance().load(d.s, "/x/line.scr", "").trouble.find("already") != std::string::npos);
  auto& f = Scripts::instance().load(d.s, "/x/door tag.scr", "");
  CHECK(f.commands == std::vector<std::string>{"DOOR-TAG"});
  f.atStart = true;
  const auto kept = Scripts::read(Scripts::instance().write());
  REQUIRE(kept.size() == 4);
  CHECK(kept[3] == std::pair<std::string, bool>{"/x/door tag.scr", true});
  CHECK(Scripts::instance().load(d.s, "/x/bad.lsp", "(defun c:q () (princ)").trouble.find("closing bracket") != std::string::npos);
  while (!Scripts::instance().files.empty()) Scripts::instance().forget(0);
  CHECK(!Commands::instance().find("DOOR-TAG"));
}
