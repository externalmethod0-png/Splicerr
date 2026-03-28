#pragma once

#include <cstddef>
#include <string>

struct EmbeddedSplicerrAsset {
  const char* path;
  const char* mime_type;
  const unsigned char* data;
  std::size_t size;
};

const char* GetEmbeddedSplicerrUrl();
bool IsEmbeddedSplicerrUrl(const std::string& url);
const std::string& GetEmbeddedSplicerrHtml();
const EmbeddedSplicerrAsset* GetEmbeddedSplicerrAsset(const char* path);
const EmbeddedSplicerrAsset* GetEmbeddedSplicerrAsset(const std::string& path);
const EmbeddedSplicerrAsset* GetEmbeddedSplicerrIndexAsset();
std::size_t GetEmbeddedSplicerrAssetCount();
