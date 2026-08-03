#pragma once

#include <Arduino.h>
#include <vector>

#include "network/backend_models.h"

class FaultManager {
public:
    static constexpr size_t MAX_FAULTS = 64;

    bool begin();
    bool report(const String& level,
                const String& module,
                const String& code,
                const String& message = "",
                const String& navigation_session_id = "");
    bool peek(FaultRecord& fault) const;
    bool remove(const String& event_id);
    size_t size() const;

private:
    bool load();
    bool persist() const;
    std::vector<FaultRecord> faults_;
};

extern FaultManager fault_manager;
