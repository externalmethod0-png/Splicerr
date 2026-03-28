#pragma once

#include "predef.h"

#include <string>

std::string GetSplicerrBridgeBootstrapScript();
bool HandleSplicerrBridgeRequestJson(
  const std::string& requestJson,
  std::string& responseJson,
  bool allowPrivilegedCalls);
