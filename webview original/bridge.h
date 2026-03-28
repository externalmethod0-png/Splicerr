#pragma once

#include "predef.h"

#include <string>

std::string GetReaSoundsBridgeBootstrapScript();
bool HandleReaSoundsBridgeRequestJson(
  const std::string& requestJson,
  std::string& responseJson,
  bool allowPrivilegedCalls);
