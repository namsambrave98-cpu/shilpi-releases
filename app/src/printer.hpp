// Pages to a printer or plotter at their true size. Windows only for now; elsewhere
// available() is false and PDF is the way.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ak::layouts {
struct Page;
}

namespace ak::app::printer {

bool available();

struct Paper {
  std::string name;                      // as the printer's driver calls it
  double width = 0, height = 0;          // mm, standing up
  int id = 0;                            // the driver's number for it
  bool rotated = false;                  // the driver keeps it lying down
};
std::vector<std::string> printers();     // the default one first
std::vector<Paper> papers(const std::string& printer);

struct Settings {
  std::string printer;                   // "" = the default printer
  std::string paper;                     // "" = the size of each page
  int copies = 1;
  bool color = true;
  double scaleX = 1, scaleY = 1;         // calibration: what 100 mm really measured, turned round
  std::vector<std::uint8_t> driver;      // the driver's own settings (tray, quality, borderless ...)
};

// The driver's own settings window; what is chosen there goes into s. False when cancelled.
bool driverSettings(Settings& s);
// Prints without asking anything more. Says what happened. Throws when the printer refuses.
std::string print(const std::vector<layouts::Page>& pages, const std::string& name, const Settings& s);

}  // namespace ak::app::printer
