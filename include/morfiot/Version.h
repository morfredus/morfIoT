/*
 * morfIoT
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once
#include <QString>

namespace morfiot {

// Version, injectee par CMake depuis le fichier VERSION.
#ifndef MORFIOT_VERSION
#  define MORFIOT_VERSION "dev"
#endif

inline QString version() { return QStringLiteral(MORFIOT_VERSION); }

// Version du protocole HTTP/JSON expose. >>> A ADAPTER si l'API change. <<<
inline constexpr const char* kProtocol = "morfiot/1";

} // namespace morfiot
