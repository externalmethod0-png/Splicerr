#pragma once

#include "predef.h"

#include <string>
#include <vector>

struct ReaGitProjectCoverResult {
  std::string coverDataUrl;
  std::string query;
  std::string sourceDomain;
  std::string sourcePageUrl;
};

enum class ReaGitProjectTimerKind {
  Open,
  Active,
};

enum class ReaGitPreviewCacheToggleKind {
  Autorender,
};

void InitializeReaGitBackend();
void ShutdownReaGitBackend();
void TickReaGitBackend();
void NotifyPostCommand(int commandId);

std::vector<std::string> NormalizeAndResolveProjectRoots(const std::vector<std::string>& projectRoots);
std::string BuildWorkspaceSnapshotJson(const std::vector<std::string>& projectRoots);
std::string BuildProjectTextDiffReport(const std::string& currentProjectPath, const std::string& comparedProjectPath);

std::string GetProjectCoverDataUrl(const std::string& projectId);
bool PersistProjectCoverFromDataUrl(
  const std::string& projectId,
  const std::string& coverDataUrl,
  std::string& persistedCoverDataUrl,
  std::string& errorMessage);
bool AutoAssignProjectCover(
  const std::string& projectId,
  const std::string& query,
  bool reroll,
  ReaGitProjectCoverResult& result,
  std::string& errorMessage);

bool PersistProjectRating(const std::string& projectId, int rating, std::string& errorMessage);
bool IsProjectTimerEnabled(ReaGitProjectTimerKind kind);
bool SetProjectTimerEnabled(ReaGitProjectTimerKind kind, bool enabled, std::string& errorMessage);
bool ToggleProjectTimerEnabled(ReaGitProjectTimerKind kind, std::string& errorMessage);
std::string GetProjectTimeExportPath();
bool IsPreviewCacheToggleEnabled(ReaGitPreviewCacheToggleKind kind);
bool SetPreviewCacheToggleEnabled(ReaGitPreviewCacheToggleKind kind, bool enabled, std::string& errorMessage);
bool TogglePreviewCacheToggleEnabled(ReaGitPreviewCacheToggleKind kind, std::string& errorMessage);
