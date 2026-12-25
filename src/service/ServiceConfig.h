#pragma once

#include "core/Protocol.h"
#include "core/SecureChannel.h"

#include <QString>

#include <optional>

// What the service and its helper need to know, kept in the registry below the service's own key
// where only SYSTEM and administrators can read it.
struct ServiceConfig
{
    quint16 port = 0;
    floofy::SecretKey key{};

    static std::optional<ServiceConfig> load();
    // From Floofy's settings.ini, which holds the key as typed.
    static std::optional<ServiceConfig> fromSettings(const QString &path);
    // A Windows error code, 0 when it worked. The service must exist already.
    unsigned long save() const;
    static void remove();
};
