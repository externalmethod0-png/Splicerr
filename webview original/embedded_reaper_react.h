#pragma once

#include <cstddef>
#include <string>

struct EmbeddedReaSoundsAsset {
  const char* path;
  const char* mime_type;
  const unsigned char* data;
  std::size_t size;
};

const char* GetEmbeddedReaperReactUrl();
bool IsEmbeddedReaperReactUrl(const std::string& url);
const std::string& GetEmbeddedReaperReactHtml();
const EmbeddedReaSoundsAsset* GetEmbeddedReaSoundsAsset(const char* path);
const EmbeddedReaSoundsAsset* GetEmbeddedReaSoundsAsset(const std::string& path);
const EmbeddedReaSoundsAsset* GetEmbeddedReaSoundsIndexAsset();
std::size_t GetEmbeddedReaSoundsAssetCount();
