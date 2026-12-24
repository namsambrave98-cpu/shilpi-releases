#include <akriti/version.hpp>

namespace ak {
std::string version() { return AKRITI_VERSION; }
std::string buildInfo() {
  return std::string(AK_APP_NAME " ") + AKRITI_VERSION + " (" + AKRITI_PLATFORM + " " + AKRITI_ARCH_NAME + ", OpenCASCADE " +
         AKRITI_OCCT_VERSION + ")";
}
}  // namespace ak
