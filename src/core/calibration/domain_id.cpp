#include "core/calibration.hpp"

#include <string>

namespace clubmoss {

auto CalibrationDomainId::to_hex() const -> std::string {
    return value.to_hex();
}

}
