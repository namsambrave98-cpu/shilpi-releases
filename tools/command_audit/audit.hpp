// The command audit. Each case builds a small model with typed commands, runs one command the
// way a person would type or click it, and measures what came out against what it should be.
//
//   C("Box", "", "Box 0,0 10,20 30", "n=1 kind=solid v=6000 box=0,0,0,10,20,30");
//
// In a line, $1 $2 ... are the objects of the setup in the order they were made, $* is all of
// them followed by "enter", $L is the newest one.
// The checks look at what the command made or changed:
//   n=K        K new objects          N=K   K objects in the model afterwards
//   v= a= l=   volume, area, length of the result (sum), to 0.1 %
//   box=x0,y0,z0,x1,y1,z1             box of the result, to 0.01 mm plus 0.1 % of its size
//   kind=K     every result is of that kind (solid, surface, polysurface, curve, point, mesh ...)
//   faces=K edges=K                   counted over the results
//   sel=$1,$3  exactly these are selected (sel=none for nothing)
//   gone=$1    that object is no longer there
//   same=$1    that object is unchanged
//   out~text   something printed holds the text (underscores for spaces)
//   err        the command must refuse
// Every result is also checked to be valid geometry, and its picture to stay inside its box.
#pragma once
#include <string>

void C(const char* command, const std::string& setup, const std::string& line, const std::string& expect);
// For checks that are not one command line: counted and printed like the others.
void report(const char* command, const std::string& what, const std::string& wrong);
