#include "netUtil.h"

#include <filesystem>

namespace netUtil {
    bool interfaceExists(const std::string& interfaceName) {
        return std::filesystem::exists("/sys/class/net/" + interfaceName);
    }
}
