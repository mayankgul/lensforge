#pragma once

#include <string>

namespace lensforge::core {

struct DeviceIdentity {
  std::string device_id;
  std::string manufacturer;
  std::string model;
  std::string firmware_version;
  std::string serial_number;
  std::string hardware_id;
};

} // namespace lensforge::core
