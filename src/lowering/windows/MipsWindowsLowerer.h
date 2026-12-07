#pragma once

#include "lowering/MipsLowerer.h"

namespace anyps1 {

class MipsWindowsLowerer final : public MipsLowerer {
public:
    void lower(
        const RelinkOptions& options,
        const std::vector<unsigned char>& data) override;
};

}
