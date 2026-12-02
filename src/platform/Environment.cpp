#include "Environment.h"

#include <cstdlib>

namespace anyps1 {

std::string environment_value(const char* name)
{
    const char* value = std::getenv(name);
    return value == nullptr ? std::string{} : std::string(value);
}

}
