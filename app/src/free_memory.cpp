#include "free_memory.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#else
#include <fstream>
#include <string>
#endif

namespace ak::app {

double freeMemory() {
#if defined(_WIN32)
  MEMORYSTATUSEX m{};
  m.dwLength = sizeof m;
  return GlobalMemoryStatusEx(&m) ? double(m.ullAvailPhys) : 0;
#elif defined(__APPLE__)
  vm_statistics64_data_t v{};
  mach_msg_type_number_t n = HOST_VM_INFO64_COUNT;
  vm_size_t page = 0;
  if (host_page_size(mach_host_self(), &page) != KERN_SUCCESS) return 0;
  if (host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&v), &n) != KERN_SUCCESS) return 0;
  return double(v.free_count + v.inactive_count) * double(page);
#else
  std::ifstream in("/proc/meminfo");
  std::string word;
  double kb = 0;
  while (in >> word)
    if (word == "MemAvailable:") return in >> kb ? kb * 1024 : 0;
  return 0;
#endif
}

}  // namespace ak::app
