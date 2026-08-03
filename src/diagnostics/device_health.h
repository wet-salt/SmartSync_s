#pragma once

#include "network/backend_models.h"

class DeviceHealthCollector {
public:
    void set_microphone_ready(bool ready);
    DeviceHealthSnapshot collect() const;

private:
    bool microphone_ready_ = false;
};

extern DeviceHealthCollector device_health_collector;
